#!/usr/bin/env python

"""
Copyright (c) 2016-2019 ARM Limited. All rights reserved.

SPDX-License-Identifier: Apache-2.0

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
"""

from __future__ import annotations

import copy
import enum
import pathlib
import warnings
import linkoscope
import pydantic
from typing_extensions import Literal

"""
 memap term glossary, for code reviewers and for developers working on this script
 --------------------------------------------------------------------------------------------

 - Module: In this script, a module refers to the code library (i.e. the .o file) where an object came from.
 - Symbol: Any entity declared in the program that has a global address.  Generally this means any global
     variables and all functions.  Note that symbol names have to be alphanumeric, so C++ implemented
     "mangling" to encode class and function names as valid symbol names.  This means that C++ symbols will look
     like "_ZN4mbed8AnalogIn6_mutexE" to the linker.  You can use the "c++filt" tool to convert those back
     into a human readable name like "mbed::AnalogIn::_mutex."
 - Section: A logical region of an elf of object file.  Each section has a specific name and occupies contiguous memory.
     It's a vague term.
 - Input section: The section in the object (.o/.obj) file that a symbol comes from.  It generally has a specific name,
     e.g. a function could be from the .text.my_function input section.
 - Output section: The section in the linked application file (.elf) that a symbol has been put into.  The output
     section *might* match the input section, but not always! A linker script can happily put stuff from
     any input section into any output section if so desired.
 - VMA (Virtual Memory Address): The address that an output section will have when the application runs.
     Note that this name is something of a misnomer as it is inherited from desktop Linux.  There is no virtual
     memory on microcontrollers!
 - LMA (Load Memory Address): The address that an output section is loaded from in flash when the program boots.
 - .bss: Output section for global variables which have zero values at boot.  This region of RAM is zeroed at boot.
 - .data: Output section for global variables with nonzero default values.  This region is copied, as a single block
    of data, from the LMA to the VMA at boot.
 - .text: Output section for code and constant data (e.g. the values of constant arrays).  This region
    is mapped directly into flash and does not need to be copied at runtime.
"""

import dataclasses
from typing import Optional, TextIO
from abc import abstractmethod, ABC
from sys import stdout, exit, argv
import sys
from os import sep, path
from os.path import basename, dirname, join, relpath, abspath, commonprefix, splitext
import re
import csv
import json
from argparse import ArgumentParser
from copy import deepcopy
from collections import defaultdict
from prettytable import PrettyTable

# prettytable moved this constant into an enum in the Python 3.9 release.
from prettytable import HRuleStyle
from jinja2 import FileSystemLoader, StrictUndefined
from jinja2.environment import Environment


# Be sure that the tools directory is in the search path
ROOT = abspath(join(dirname(__file__), ".."))
path.insert(0, ROOT)

from .utils import argparse_filestring_type, argparse_lowercase_hyphen_type, argparse_uppercase_type  # noqa: E402


@dataclasses.dataclass
class MemoryBankInfo:
    name: str
    """Name of the bank, from cmsis_mcu_descriptions.json"""

    start_addr: int
    """Start address of memory bank"""

    total_size: int
    """Total size of the memory bank in bytes"""

    used_size: int = 0
    """Size used in the memory bank in bytes (sum of the sizes of all symbols)"""

    def contains_addr(self, addr: int) -> bool:
        """
        :return: True if the given address is contained inside this memory bank
        """
        return addr >= self.start_addr and addr < self.start_addr + self.total_size

class OutputSectionType(enum.Enum):
    """
    Type of an output section. Determined based on memory bank info.
    """
    RAM_NO_INIT = "RAM_NO_INIT" # Lives in RAM, no initializer
    RAM_INIT = "RAM_INIT" # Lives in RAM, initializer in flash
    FLASH = "FLASH" # Flash only
    UNKNOWN = "UNKNOWN" # Unknown

class MemapResult(pydantic.BaseModel):
    class Summary(pydantic.BaseModel):
        static_ram: int
        """ Static RAM used in bytes. """

        static_ram_delta: int | None
        """ Static RAM delta since last build (negative or positive), if available """

        total_flash: int
        """ Total flash space used, in bytes. """

        total_flash_delta: int | None
        """ Total flash delta last build (negative or positive), if available """

    class BreakdownElement(pydantic.BaseModel):
        source: str
        """ String identifying the source of this usage. This is a path within the build environment,
            reduced to the configured depth value. """

        usage: dict[str, int]
        """ Usage by output section name """

        delta_usage: dict[str, int] | None = None
        """ Change in usage, if old map file provided. """

    class BankUsage(pydantic.BaseModel):
        bank_type: Literal["ROM", "RAM"]
        """ Type of the memory bank. """

        bank_name: str
        """ Name of the memory bank. """

        bank_size: int
        """ Total size of the memory bank. """

        bytes_used: int
        """ Bytes used within this bank. """

        delta_bytes_used: int | None
        """ Change in bytes used, if old map file provided. """

        percent_used: float
        """ Percent space used in the bank, from 0 to 1 """

        delta_percent_used: float
        """ Delta percent space used in the bank, from 0 to 1, if old map file provided """

    summary: Summary
    usage_breakdown: list[BreakdownElement]
    bank_usage: list[BankUsage]

class MemapParser(object):
    """An object that represents parsed results, parses the memory map files,
    and writes out different file types of memory results
    """

    map_file: linkoscope.MapFilep
    """ The parsed map file. """

    old_map_file: linkoscope.MapFile | None
    """ The parsed old map file, if present. """

    memory_bank_usage: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]] = defaultdict(list)
    """Memory bank usage, by type (RAM/ROM)"""

    old_memory_bank_usage: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]] = defaultdict(list)
    """Memory bank usage for the old map file, by type (RAM/ROM)"""

    output_section_types: dict[str, OutputSectionType] = defaultdict(OutputSectionType.UNKNOWN)
    """ Classification of each output section as RAM/ROM/unknown"""

    obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] = {}
    """ Map from object path to size of each output section declared in the object """

    short_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] = {}
    """ Same as above but "reduced" in depth by merging files in the same "subdirectories". """

    # Same as above but for the old map file, if present.
    old_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] | None = None
    old_short_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] | None = None

    def __init__(self, mapfile: pathlib.Path, toolchain: str, memory_banks_json_path: pathlib.Path):
        """
        Parse and decode map file depending on the toolchain

        Positional arguments:
        mapfile - the file name of the memory map file
        toolchain - the toolchain used to create the file
        memory_banks_json_path - Path to the memory banks JSON file, if it exists
        """

        # Memory report (sections + summary)
        self.mem_report = []

        # Memory summary
        self.mem_summary = dict()

        # Totals of ".text", ".data" and ".bss"
        self.subtotal: dict[str, int] = dict()

        # Flash no associated with a module
        self.misc_flash_mem = 0

        # Name of the toolchain, for better headings
        self.tc_name = toolchain.title()

        # Load memory banks
        with memory_banks_json_path.open("r", encoding="utf-8") as memory_banks_json_file:
            memory_banks_json = json.load(memory_banks_json_file)
            for bank_type, banks in memory_banks_json["configured_memory_banks"].items():
                for bank_name, bank_data in banks.items():
                    self.memory_bank_usage[bank_type].append(
                        MemoryBankInfo(name=bank_name, start_addr=bank_data["start"], total_size=bank_data["size"])
                    )
        self.old_memory_bank_usage = copy.deepcopy(self.memory_bank_usage)

        # Load current map file
        self.map_file = linkoscope.parse_map(mapfile)
        self.output_section_types = MemapParser._add_map_file_contents_to_memory_banks(self.memory_bank_usage, self.map_file)
        self.obj_size_map = MemapParser._build_object_size_map(self.map_file)

        # Load old map file, if possible
        self.old_map_file = None
        self.old_obj_size_map = None
        old_mapfile = mapfile.parent / (mapfile.name + ".old")
        if old_mapfile.exists():
            try:
                self.old_map_file = linkoscope.parse_map(old_mapfile)
                MemapParser._add_map_file_contents_to_memory_banks(self.old_memory_bank_usage, self.old_map_file)
                self.old_obj_size_map = MemapParser._build_object_size_map(self.old_map_file)
            except Exception as ex:
                warnings.warn("Failed to parse old map file: " + str(ex), stacklevel=1)


    @staticmethod
    def _add_input_section_to_memory_banks(memory_banks: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]], name: str, addr: int, size: int) -> Literal["RAM", "ROM"] | None:
        """
        Update the memory banks structure to add the space used by an input section.

        :return: Whether the section appears in a RAM or ROM memory bank, or neither
        """
        next_addr_after_end = addr + size

        for section_type, banks in memory_banks.values():
            for bank_info in banks:
                if bank_info.contains_addr(addr):
                    if bank_info.contains_addr(
                            next_addr_after_end - 1
                    ):
                        # Symbol fully inside this memory bank
                        bank_info.used_size += size

                        # Uncomment to show debug info about each symbol
                        print(f"Input section {name} uses {size} bytes in {bank_info.name}")
                    else:
                        warnings.warn(f"Warning: Linker input section {name} is only partially contained by memory bank {bank_info.name}", stacklevel=1)
                        first_addr_after_bank = bank_info.start_addr + bank_info.total_size
                        bank_info.used_size += first_addr_after_bank - addr

                    return section_type

        warnings.warn(
            f"Warning: Symbol {name} (at address 0x{addr:x}, size {size}) is not inside a "
            f"defined memory bank for this target."
        )
        return None


    @staticmethod
    def _add_map_file_contents_to_memory_banks(memory_banks: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]], map_file: linkoscope.MapFile) -> dict[str, OutputSectionType]:
        """
        Update a memory banks dict to add the contents of a map file.

        :returns: Output section types map, indicating which output sections are associated with RAM and which with ROM
        """

        output_section_types = defaultdict(OutputSectionType.UNKNOWN)

        for input_sec in map_file.input_sections:
            if input_sec in {".heap", ".heap_0"}:
                # Ignore Mbed OS heap sections, do not include in the totals as they often cover all remaining
                # free space in a target (and do not indicate actual used memory.
                continue

            mem_bank_type = MemapParser._add_input_section_to_memory_banks(memory_banks, input_sec.name, input_sec.vma, input_sec.size)

            output_sec = map_file.output_sections[input_sec.output_section]
            initializer_mem_bank_type = None
            if output_sec.vma_to_lma_offset != 0:
                initializer_mem_bank_type = MemapParser._add_input_section_to_memory_banks(memory_banks, f"<initializer for {input_sec.name}>", input_sec.vma + output_sec.vma_to_lma_offset, input_sec.size)

            # What type does this output section look like?
            if mem_bank_type is None:
                output_sec_type = OutputSectionType.UNKNOWN
            elif mem_bank_type == "ROM":
                output_sec_type = OutputSectionType.FLASH
            elif mem_bank_type == "RAM" and initializer_mem_bank_type == "ROM":
                output_sec_type = OutputSectionType.RAM_INIT
            else:
                output_sec_type = OutputSectionType.RAM_NO_INIT

            # Update output_section_types to indicate what type of bank this output section is in
            if output_sec in output_section_types:
                if output_section_types[output_sec] != output_sec_type and output_section_types[output_sec] != OutputSectionType.UNKNOWN:
                    warnings.warn(f"Linker output section {output_sec} used as {output_sec_type}, but it was previously classified as {output_section_types[output_sec]}", stacklevel=1)
                    output_section_types[output_sec] = OutputSectionType.UNKNOWN
            else:
                output_section_types[output_sec] = output_sec_type

        return output_section_types

    @staticmethod
    def _build_object_size_map(map_file: linkoscope.MapFile) -> dict[pathlib.PurePosixPath, dict[str, int]]:
        """
        Build a map of object sizes from map file data.

        This function maps object file paths to a map of {output section: size used} within that object.
        Object file paths as returned by this function are NOT actual disk paths. Instead they are
        a logical representation of where the object file is from, either within the source tree
        or from the toolchain.

        Possible path formats are:

        * ``[fill]``: Fill data
        * ``[toolchain obj]/crt.o```: Toolchain object file
        * ``[toolchain lib]/libc.a/printf.o``: Object file from toolchain archive file
        * ``foo/bar.o``: Object file from project
        * ``foo/bar.a/baz.o``: Object file from project archive file
        * ``[lib]/foo.a/bar.o``: Object from archive file at unknown path
        * ``[obj]/foo.o``: Object at unknown path
        * ``[misc]``: Unknown, none of the above

        :return: Object file to size map
        """

        object_sizes: dict[pathlib.PurePosixPath, dict[str, int]] = {}

        for input_sec in map_file.input_sections:

            # Build a single object path string based on the object file and archive path
            if input_sec.name == "*fill*":
                object_path = pathlib.PurePosixPath("[fill]")
            elif input_sec.object_file_path is not None:
                if input_sec.object_file_path.is_absolute():
                    # Absolute path -> toolchain object
                    object_path = pathlib.PurePosixPath("[toolchain obj]") / input_sec.object_file_path.name
                else:
                    # Relative path -> from this project
                    object_path = pathlib.PurePosixPath(input_sec.object_file_path)
            elif input_sec.archive_file_path is not None:
                if input_sec.archive_file_path.is_absolute():
                    # Absolute path -> toolchain archive
                    object_path = pathlib.PurePosixPath("[toolchain lib]") / input_sec.archive_file_path.name / input_sec.object_file_name
                else:
                    # Relative path -> from this project
                    object_path = pathlib.PurePosixPath(input_sec.archive_file_path) / input_sec.object_file_name
            elif input_sec.archive_file_name is not None:
                # Archive, absolute path not known
                object_path = pathlib.PurePosixPath("[lib]") / input_sec.archive_file_name / input_sec.object_file_name
            elif input_sec.object_file_name is not None:
                # Object, absolute path not known
                object_path = pathlib.PurePosixPath("[obj]") / input_sec.object_file_name
            else:
                object_path = pathlib.PurePosixPath("[misc]")

            if object_path in object_sizes:
                # Object known already
                object_sizes[object_path][input_sec.output_section] = object_sizes[object_path].get(input_sec.output_section, 0) + input_sec.size
            else:
                # New object
                new_symbol = {input_sec.output_section: input_sec.size}
                object_sizes[object_path] = new_symbol

        return object_sizes


    @staticmethod
    def reduce_depth(depth: int | None, obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]]) -> dict[pathlib.PurePosixPath, dict[str, int]]:
        """
        Reduces the 'depth' of an object size map, making it contain less granular paths for lower depth levels

        Examples:
        (1) depth = 1:
        main.o
        mbed-os

        (2) depth = 2:
        main.o
        mbed-os/test.o
        mbed-os/drivers

        """
        if depth == 0 or depth is None:
            return deepcopy(obj_size_map)

        short_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] = dict()
        for obj_path, v in obj_size_map.items():
            path_parts = obj_path.parts
            new_path = pathlib.PurePosixPath(*path_parts[:depth])
            short_obj_size_map.setdefault(new_path, defaultdict(int))
            for section_idx, value in v.items():
                short_obj_size_map[new_path][section_idx] += value
                delta_name = section_idx + "-delta"
                short_obj_size_map[new_path][delta_name] += value


        return short_obj_size_map

    export_formats = ["json", "csv-ci", "html", "table"]

    def generate_output(self, export_format, depth, file_output=None):
        """Generates summary of memory map data

        Positional arguments:
        export_format - the format to dump

        Keyword arguments:
        file_desc - descriptor (either stdout or file)
        depth - directory depth on report

        Returns: generated string for the 'table' format, otherwise None
        """
        if depth is None or depth > 0:
            self.short_obj_size_map = self.reduce_depth(depth, self.obj_size_map)
            if self.old_obj_size_map is not None:
                self.old_short_obj_size_map = self.reduce_depth(depth, self.old_obj_size_map)

        result = self.compute_result()
        try:
            if file_output:
                file_desc = open(file_output, "w")
            else:
                file_desc = stdout
        except IOError as error:
            print("I/O error({0}): {1}".format(error.errno, error.strerror))
            return False

        to_call = {
            "json": self.generate_json,
            "html": self.generate_html,
            "csv-ci": self.generate_csv,
            "table": self.generate_table,
        }[export_format]
        output = to_call(file_desc, result)

        if file_desc is not stdout:
            file_desc.close()

        return output

    @staticmethod
    def _move_up_tree(tree, next_module):
        tree.setdefault("children", [])
        for child in tree["children"]:
            if child["name"] == next_module:
                return child
        else:
            new_module = {"name": next_module, "value": 0, "delta": 0}
            tree["children"].append(new_module)
            return new_module

    def generate_html(self, file_desc):
        """Generate a json file from a memory map for D3

        Positional arguments:
        file_desc - the file to write out the final report to
        """
        tree_text = {"name": ".text", "value": 0, "delta": 0}
        tree_bss = {"name": ".bss", "value": 0, "delta": 0}
        tree_data = {"name": ".data", "value": 0, "delta": 0}
        for name, dct in self.modules.items():
            cur_text = tree_text
            cur_bss = tree_bss
            cur_data = tree_data
            modules = name.split(sep)
            while True:
                try:
                    cur_text["value"] += dct[".text"]
                    cur_text["delta"] += dct[".text"]
                except KeyError:
                    pass
                try:
                    cur_bss["value"] += dct[".bss"]
                    cur_bss["delta"] += dct[".bss"]
                except KeyError:
                    pass
                try:
                    cur_data["value"] += dct[".data"]
                    cur_data["delta"] += dct[".data"]
                except KeyError:
                    pass
                if not modules:
                    break
                next_module = modules.pop(0)
                cur_text = self._move_up_tree(cur_text, next_module)
                cur_data = self._move_up_tree(cur_data, next_module)
                cur_bss = self._move_up_tree(cur_bss, next_module)
        if self.old_modules:
            for name, dct in self.old_modules.items():
                cur_text = tree_text
                cur_bss = tree_bss
                cur_data = tree_data
                modules = name.split(sep)
                while True:
                    try:
                        cur_text["delta"] -= dct[".text"]
                    except KeyError:
                        pass
                    try:
                        cur_bss["delta"] -= dct[".bss"]
                    except KeyError:
                        pass
                    try:
                        cur_data["delta"] -= dct[".data"]
                    except KeyError:
                        pass
                    if not modules:
                        break
                    next_module = modules.pop(0)
                    if not any(cld["name"] == next_module for cld in cur_text["children"]):
                        break
                    cur_text = self._move_up_tree(cur_text, next_module)
                    cur_data = self._move_up_tree(cur_data, next_module)
                    cur_bss = self._move_up_tree(cur_bss, next_module)

        tree_rom = {
            "name": "ROM",
            "value": tree_text["value"] + tree_data["value"],
            "delta": tree_text["delta"] + tree_data["delta"],
            "children": [tree_text, tree_data],
        }
        tree_ram = {
            "name": "RAM",
            "value": tree_bss["value"] + tree_data["value"],
            "delta": tree_bss["delta"] + tree_data["delta"],
            "children": [tree_bss, tree_data],
        }

        jinja_loader = FileSystemLoader(dirname(abspath(__file__)))
        jinja_environment = Environment(loader=jinja_loader, undefined=StrictUndefined)

        template = jinja_environment.get_template("memap_flamegraph.html")
        name, _ = splitext(basename(file_desc.name))
        if name.endswith("_map"):
            name = name[:-4]
        if self.tc_name:
            name = "%s %s" % (name, self.tc_name)
        data = {"name": name, "rom": json.dumps(tree_rom), "ram": json.dumps(tree_ram)}
        file_desc.write(template.render(data))
        return None

    def generate_json(self, file_desc, result: MemapResult) -> None:
        """
        Generate a json file from a memory map
        """

        file_desc.write(result.model_dump_json(indent=4))

    RAM_FORMAT_STR = "Total Static RAM memory (data + bss): {}({:+}) bytes\n"

    ROM_FORMAT_STR = "Total Flash memory (text + data): {}({:+}) bytes\n"

    def generate_csv(self, file_desc: TextIO) -> None:
        """Generate a CSV file from a memoy map

        Positional arguments:
        file_desc - the file to write out the final report to
        """
        writer = csv.writer(file_desc, delimiter=",", quoting=csv.QUOTE_MINIMAL)

        module_section = []
        sizes = []
        for i in sorted(self.short_modules):
            for k in self.print_sections + self.delta_sections:
                module_section.append((i + k))
                sizes += [self.short_modules[i][k]]

        module_section.append("static_ram")
        sizes.append(self.mem_summary["static_ram"])

        module_section.append("total_flash")
        sizes.append(self.mem_summary["total_flash"])

        writer.writerow(module_section)
        writer.writerow(sizes)
        return None

    def generate_table(self, file_desc):
        """Generate a table from a memoy map

        Returns: string of the generated table
        """
        # Create table
        columns = ["Module"]
        columns.extend(self.print_sections)

        table = PrettyTable(columns, junction_char="|", hrules=HRuleStyle.HEADER)
        table.align["Module"] = "l"
        for col in self.print_sections:
            table.align[col] = "r"

        for i in list(self.print_sections):
            table.align[i] = "r"

        for i in sorted(self.short_modules):
            row = [i]

            for k in self.print_sections:
                row.append("{}({:+})".format(self.short_modules[i][k], self.short_modules[i][k + "-delta"]))

            table.add_row(row)

        subtotal_row = ["Subtotals"]
        for k in self.print_sections:
            subtotal_row.append("{}({:+})".format(self.subtotal[k], self.subtotal[k + "-delta"]))

        table.add_row(subtotal_row)

        output = table.get_string()
        output += "\n"

        output += self.RAM_FORMAT_STR.format(self.mem_summary["static_ram"], self.mem_summary["static_ram_delta"])
        output += self.ROM_FORMAT_STR.format(self.mem_summary["total_flash"], self.mem_summary["total_flash_delta"])

        output += "\n"
        for bank_type, banks in self.memory_banks.items():
            for bank_info in banks:
                this_bank_deltas = self.memory_bank_summary[bank_type][bank_info.name]
                output += (
                    f"{bank_type} Bank {bank_info.name}: {bank_info.used_size}({this_bank_deltas['delta_bytes_used']:+})/"
                    f"{bank_info.total_size} bytes used, "
                    f"{this_bank_deltas['percent_used']:.01f}% ({this_bank_deltas['delta_percent_used']:+.01f}%) used\n"
                )

        return output

    def compute_result(self) -> MemapResult:
        """
        Generates summary of memory usage for main areas.
        """
        self.subtotal = defaultdict(int)

        sections_to_report = [section for section, type in self.output_section_types.items() if type != OutputSectionType.UNKNOWN]

        for mod in self.obj_size_map.values():
            for k in sections_to_report:
                self.subtotal[k] += mod[k]
                self.subtotal[k + "-delta"] += mod[k]
        if self.old_obj_size_map:
            for mod in self.old_obj_size_map.values():
                for k in sections_to_report:
                    self.subtotal[k + "-delta"] -= mod[k]

        sections_consuming_ram = [output_sec for output_sec, sec_type in self.output_section_types if sec_type in {OutputSectionType.RAM_INIT, OutputSectionType.RAM_NO_INIT}]
        sections_consuming_flash = [output_sec for output_sec, sec_type in self.output_section_types if sec_type in {OutputSectionType.RAM_INIT, OutputSectionType.FLASH}]

        summary = MemapResult.Summary(
            static_ram=sum(self.subtotal[output_sec] for output_sec in sections_consuming_ram),
            static_ram_delta=None if self.old_map_file is None else sum(self.subtotal[output_sec + "-delta"] for output_sec in sections_consuming_ram),
            total_flash=sum(self.subtotal[output_sec] for output_sec in sections_consuming_flash),
            total_flash_delta=None if self.old_map_file is None else sum(self.subtotal[output_sec + "-delta"] for output_sec in sections_consuming_flash),
        )

        breakdown_elements = []
        for obj_path, sizes in sorted(self.short_obj_size_map.items()):
            breakdown_elements.append(
                MemapResult.BreakdownElement(
                    source=str(obj_path),
                    usage={output_sec: size for output_sec, size in sizes if not output_sec.endswith("-delta")},
                    delta_usage=None if self.old_map_file is None else {output_sec: size for output_sec, size in sizes if output_sec.endswith("-delta")},
                )
            )

        # Calculate the delta sizes for each memory bank in a couple different formats
        memory_bank_usage = []
        for bank_type, banks in self.memory_bank_usage.items():
            for bank_info in banks:

                # Find matching memory bank in old memory banks.  Compare by name as it would be possible
                # for the indices to change between builds if someone edited the memory bank definition
                old_bank_info = None
                if self.old_memory_bank_usage is not None and bank_type in self.old_memory_bank_usage:
                    for curr_old_bank_info in self.old_memory_bank_usage[bank_type]:
                        if curr_old_bank_info.name == bank_info.name:
                            old_bank_info = curr_old_bank_info
                            break

                memory_bank_usage.append(
                    MemapResult.BankUsage(
                        bank_type=bank_type,
                        bank_name=bank_info.name,
                        bank_size=bank_info.total_size,
                        bytes_used=bank_info.used_size,
                        delta_bytes_used=None if old_bank_info is None else bank_info.used_size - old_bank_info.used_size,
                        percent_used=bank_info.used_size / bank_info.total_size,
                        delta_percent_used=None if old_bank_info is None else (bank_info.used_size - old_bank_info.used_size) / bank_info.total_size,
                    )
                )

        return MemapResult(
            summary=summary,
            usage_breakdown=breakdown_elements,
            bank_usage=memory_bank_usage
        )

def main():
    """Entry Point"""
    version = "1.0.0"

    # Parser handling
    parser = ArgumentParser(description="Memory Map File Analyser for ARM mbed\nversion %s" % version)

    parser.add_argument("file", type=argparse_filestring_type, help="memory map file")

    parser.add_argument(
        "-t",
        "--toolchain",
        dest="toolchain",
        help="select a toolchain used to build the memory map file (%s)" % ", ".join(MemapParser.toolchains),
        required=True,
        type=argparse_uppercase_type(MemapParser.toolchains, "toolchain"),
    )

    parser.add_argument(
        "-d", "--depth", dest="depth", type=int, help="specify directory depth level to display report", required=False
    )

    parser.add_argument("-o", "--output", help="output file name", required=False)

    parser.add_argument(
        "-e",
        "--export",
        dest="export",
        required=False,
        default="table",
        type=argparse_lowercase_hyphen_type(MemapParser.export_formats, "export format"),
        help="export format (examples: %s: default)" % ", ".join(MemapParser.export_formats),
    )

    parser.add_argument("-v", "--version", action="version", version=version)

    parser.add_argument(
        "-m",
        "--memory-banks-json",
        required=True,
        type=argparse_filestring_type,
        help="Path to memory bank JSON file.",
    )

    # Parse/run command
    if len(argv) <= 1:
        parser.print_help()
        exit(1)

    args = parser.parse_args()

    # Create memap object
    memap = MemapParser(args.file, args.toolchain, args.memory_banks_json)

    if args.depth is None:
        depth = 2  # default depth level
    else:
        depth = args.depth

    returned_string = None
    # Write output in file
    if args.output is not None:
        returned_string = memap.generate_output(args.export, depth, args.output)
    else:  # Write output in screen
        returned_string = memap.generate_output(args.export, depth)

    if args.export == "table" and returned_string:
        print(returned_string)

    exit(0)


if __name__ == "__main__":
    main()
