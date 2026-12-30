#!/usr/bin/env python

"""
Copyright (c) 2016-2019 ARM Limited, 2026 Jamie Smith. All rights reserved.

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
import typing
import warnings
from typing import Literal

import linkoscope
import pydantic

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
import json
import sys
from argparse import ArgumentParser
from collections import defaultdict
from copy import deepcopy
from sys import argv
from typing import TextIO

from jinja2 import FileSystemLoader, StrictUndefined
from jinja2.environment import Environment

# prettytable moved this constant into an enum in the Python 3.9 release.
from prettytable import HRuleStyle, PrettyTable

from .utils import argparse_filestring_type, argparse_lowercase_hyphen_type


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

    RAM_NO_INIT = "RAM_NO_INIT"  # Lives in RAM, no initializer
    RAM_INIT = "RAM_INIT"  # Lives in RAM, initializer in flash
    FLASH = "FLASH"  # Flash only
    UNKNOWN = "UNKNOWN"  # Unknown (or explicitly ignored), not considered part of the memory map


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

        usage_by_type: dict[OutputSectionType, int]
        """ Usage by output section type """

        delta_usage_by_type: dict[OutputSectionType, int] | None = None
        """ Change in usage by output section type, if old map file provided """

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

        delta_percent_used: float | None
        """ Delta percent space used in the bank, from 0 to 1, or None if old map file provided """

    summary: Summary

    usage_subtotals: dict[OutputSectionType, int]
    """ Total usage by output section type """

    delta_usage_subtotals: dict[OutputSectionType, int] | None
    """ Total delta usage by output section type, if old map present """

    usage_breakdown: list[BreakdownElement]
    bank_usage: list[BankUsage]

    output_section_types: dict[str, OutputSectionType]
    """ Type of each output section in the application, based on mem bank analysis. """


class MemapParser:
    """
    An object that parses and analyzes memory map files and writes out different file types of memory results.
    """

    map_file_path: pathlib.Path
    """ Path of the passed map file """

    map_file: linkoscope.MapFile
    """ The parsed map file. """

    old_map_file: linkoscope.MapFile | None
    """ The parsed old map file, if present. """

    memory_bank_usage: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]]
    """Memory bank usage, by type (RAM/ROM)"""

    old_memory_bank_usage: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]] | None = None
    """Memory bank usage for the old map file, by type (RAM/ROM)"""

    output_section_types: dict[str, OutputSectionType]
    """ Classification of each output section as RAM/ROM/unknown"""

    obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]]
    """ Map from object path to size of each output section declared in the object """

    short_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]]
    """ Same as above but "reduced" in depth by merging files in the same "subdirectories". """

    # Same as above but for the old map file, if present.
    old_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] | None = None
    old_short_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] | None = None

    def __init__(
        self,
        mapfile: pathlib.Path,
        memory_banks_json_path: pathlib.Path,
        depth: int,
        old_mapfile: pathlib.Path | None = None,
    ):
        """
        Parse and decode map file depending on the toolchain

        Positional arguments:
        mapfile - the file name of the memory map file
        memory_banks_json_path - Path to the memory banks JSON file, if it exists
        depth - Object/archive files below this file tree depth in the report will be combined.
        old_mapfile - Previous version of the map file to compare against, if available.
        """
        # Load memory banks
        self.memory_bank_usage = defaultdict(list)
        with memory_banks_json_path.open("r", encoding="utf-8") as memory_banks_json_file:
            memory_banks_json = json.load(memory_banks_json_file)
            for bank_type, banks in memory_banks_json["configured_memory_banks"].items():
                for bank_name, bank_data in banks.items():
                    self.memory_bank_usage[bank_type].append(
                        MemoryBankInfo(name=bank_name, start_addr=bank_data["start"], total_size=bank_data["size"])
                    )
        self.old_memory_bank_usage = copy.deepcopy(self.memory_bank_usage)

        # Load current map file
        self.map_file_path = mapfile
        self.map_file = linkoscope.parse_map(mapfile)
        self.output_section_types = MemapParser._add_map_file_contents_to_memory_banks(
            self.memory_bank_usage, self.map_file
        )
        self.obj_size_map = MemapParser._build_object_size_map(self.map_file)

        # Load old map file, if possible
        self.old_obj_size_map = None
        if old_mapfile is not None:
            try:
                self.old_map_file = linkoscope.parse_map(old_mapfile)
                _ = MemapParser._add_map_file_contents_to_memory_banks(self.old_memory_bank_usage, self.old_map_file)
                self.old_obj_size_map = MemapParser._build_object_size_map(self.old_map_file)
            except Exception as ex:
                warnings.warn("Failed to parse old map file: " + str(ex), stacklevel=1)
        if self.old_obj_size_map is None:
            self.old_map_file = None
            self.old_memory_bank_usage = None

        # Reduce depth and generate short maps
        self.short_obj_size_map = self._reduce_depth(depth, self.obj_size_map)
        if self.old_obj_size_map is not None:
            self.old_short_obj_size_map = self._reduce_depth(depth, self.old_obj_size_map)

    @staticmethod
    def _add_input_section_to_memory_banks(
        memory_banks: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]], name: str, addr: int, size: int
    ) -> Literal["RAM", "ROM"] | None:
        """
        Update the memory banks structure to add the space used by an input section.

        :return: Whether the section appears in a RAM or ROM memory bank, or neither
        """
        next_addr_after_end = addr + size

        for section_type, banks in memory_banks.items():
            for bank_info in banks:
                if bank_info.contains_addr(addr):
                    if bank_info.contains_addr(next_addr_after_end - 1):
                        # Symbol fully inside this memory bank
                        bank_info.used_size += size

                        # Uncomment to show debug info about each symbol
                        # print(f"Input section {name} uses {size} bytes in {bank_info.name}")
                    else:
                        warnings.warn(
                            f"Warning: Linker input section {name} is only partially contained by memory bank {bank_info.name}",
                            stacklevel=1,
                        )
                        first_addr_after_bank = bank_info.start_addr + bank_info.total_size
                        bank_info.used_size += first_addr_after_bank - addr

                    return section_type

        warnings.warn(
            f"Warning: Symbol {name} (at address 0x{addr:x}, size {size}) is not inside a "
            f"defined memory bank for this target.",
            stacklevel=1,
        )
        return None

    @staticmethod
    def _add_map_file_contents_to_memory_banks(
        memory_banks: dict[Literal["RAM", "ROM"], list[MemoryBankInfo]], map_file: linkoscope.MapFile
    ) -> dict[str, OutputSectionType]:
        """
        Update a memory banks dict to add the contents of a map file.

        :returns: Output section types map, indicating which output sections are associated with RAM and which with ROM
        """
        output_section_types = defaultdict(lambda: OutputSectionType.UNKNOWN)

        for input_sec in map_file.input_sections:
            if ".heap" in input_sec.output_section or ".stack" in input_sec.output_section:
                # Ignore Mbed OS heap and stack sections, do not include in the totals as they often cover all remaining
                # free space in a target and do not indicate actual used, statically allocated memory.
                continue

            mem_bank_type = MemapParser._add_input_section_to_memory_banks(
                memory_banks, input_sec.name, input_sec.vma, input_sec.size
            )

            output_sec = map_file.output_sections[input_sec.output_section]
            initializer_mem_bank_type = None
            # Note: For some reason, the linker sometimes generates VMA to LMA offsets for sections such as .bss and .stack.
            # Maybe this is due to missing NOLOAD on the linker script? Currently not sure offhand.
            # So, manually suppress output sections which are known to not be loaded.
            if (
                output_sec.vma_to_lma_offset is not None
                and ".bss" not in output_sec.name
                and ".stack" not in output_sec.name
                and ".heap" not in output_sec.name
            ):
                initializer_mem_bank_type = MemapParser._add_input_section_to_memory_banks(
                    memory_banks,
                    f"<initializer for {input_sec.name}>",
                    input_sec.vma + output_sec.vma_to_lma_offset,
                    input_sec.size,
                )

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
                if (
                    output_section_types[output_sec.name] != output_sec_type
                    and output_section_types[output_sec.name] != OutputSectionType.UNKNOWN
                ):
                    warnings.warn(
                        f"Linker output section {output_sec} used as {output_sec_type}, but it was previously classified as {output_section_types[output_sec]}",
                        stacklevel=1,
                    )
                    output_section_types[output_sec.name] = OutputSectionType.UNKNOWN
            else:
                output_section_types[output_sec.name] = output_sec_type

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
        * ``[toolchain]/[misc]/crt.o```: Toolchain object file
        * ``[toolchain]/libc.a/printf.o``: Object file from toolchain archive file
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
                    object_path = pathlib.PurePosixPath("[toolchain]") / "[misc]" / input_sec.object_file_path.name
                else:
                    # Relative path -> from this project
                    object_path = pathlib.PurePosixPath(input_sec.object_file_path)
            elif input_sec.archive_file_path is not None and input_sec.object_file_name is not None:
                if input_sec.archive_file_path.is_absolute():
                    # Absolute path -> toolchain archive
                    object_path = (
                        pathlib.PurePosixPath("[toolchain]")
                        / input_sec.archive_file_path.name
                        / input_sec.object_file_name
                    )
                else:
                    # Relative path -> from this project
                    object_path = pathlib.PurePosixPath(input_sec.archive_file_path) / input_sec.object_file_name
            elif input_sec.archive_file_name is not None and input_sec.object_file_name is not None:
                # Archive, absolute path not known
                object_path = pathlib.PurePosixPath("[lib]") / input_sec.archive_file_name / input_sec.object_file_name
            elif input_sec.object_file_name is not None:
                # Object, absolute path not known
                object_path = pathlib.PurePosixPath("[obj]") / input_sec.object_file_name
            else:
                object_path = pathlib.PurePosixPath("[misc]")

            if object_path in object_sizes:
                # Object known already
                object_sizes[object_path][input_sec.output_section] = (
                    object_sizes[object_path].get(input_sec.output_section, 0) + input_sec.size
                )
            else:
                # New object
                new_symbol = {input_sec.output_section: input_sec.size}
                object_sizes[object_path] = new_symbol

        return object_sizes

    @staticmethod
    def _reduce_depth(
        depth: int | None, obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]]
    ) -> dict[pathlib.PurePosixPath, dict[str, int]]:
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

        short_obj_size_map: dict[pathlib.PurePosixPath, dict[str, int]] = {}
        for obj_path, v in obj_size_map.items():
            path_parts = obj_path.parts
            new_path = pathlib.PurePosixPath(*path_parts[:depth])
            _ = short_obj_size_map.setdefault(new_path, defaultdict(int))
            for section_idx, value in v.items():
                short_obj_size_map[new_path][section_idx] += value

        return short_obj_size_map

    def generate_output(
        self, export_format: Literal["json", "html", "table"], file_output: pathlib.Path | None = None
    ) -> str | None:
        """
        Generates summary of memory map data

        Positional arguments:
        export_format - the format to dump

        Keyword arguments:
        file_desc - descriptor (either stdout or file)
        depth - directory depth on report

        Returns: generated string for the 'table' format, otherwise None
        """
        result = self.compute_result()

        if export_format == "table":
            return self.generate_table(result)
        else:
            with typing.cast(pathlib.Path, file_output).open("w", encoding="utf-8") as file_desc:
                if export_format == "html":
                    self.generate_html(file_desc, result)
                else:
                    self.generate_json(file_desc, result)
                return None

    def generate_html(self, file_desc: TextIO, result: MemapResult) -> None:
        """
        Generate a json file from a memory map for D3

        Positional arguments:
        file_desc - the file to write out the final report to
        """

        def _move_up_tree(tree: dict[str, str | int | list], next_module: str) -> dict[str, str | int | list]:
            _ = tree.setdefault("children", [])
            for child in typing.cast(list, tree["children"]):
                if child["name"] == next_module:
                    return child
            new_module: dict[str, str | int | list] = {"name": next_module, "value": 0, "delta": 0}
            typing.cast(list, tree["children"]).append(new_module)
            return new_module

        tree_text: dict[str, str | int | list] = {"name": "Flash", "value": 0, "delta": 0}
        tree_bss: dict[str, str | int | list] = {"name": "Zeroed RAM", "value": 0, "delta": 0}
        tree_data: dict[str, str | int | list] = {"name": "Initialized RAM", "value": 0, "delta": 0}
        for breakdown_ele in result.usage_breakdown:
            cur_text = tree_text
            cur_bss = tree_bss
            cur_data = tree_data
            modules = list(pathlib.PurePosixPath(breakdown_ele.source).parts)
            while True:
                for output_section, usage in breakdown_ele.usage.items():
                    delta_usage = (
                        0 if breakdown_ele.delta_usage is None else breakdown_ele.delta_usage.get(output_section, usage)
                    )
                    if result.output_section_types[output_section] == OutputSectionType.FLASH:
                        cur_text["value"] += usage  # pyright: ignore[reportOperatorIssue]
                        cur_text["delta"] += delta_usage  # pyright: ignore[reportOperatorIssue]
                    elif result.output_section_types[output_section] == OutputSectionType.RAM_NO_INIT:
                        cur_bss["value"] += usage  # pyright: ignore[reportOperatorIssue]
                        cur_bss["delta"] += delta_usage  # pyright: ignore[reportOperatorIssue]
                    elif result.output_section_types[output_section] == OutputSectionType.RAM_INIT:
                        cur_data["value"] += usage  # pyright: ignore[reportOperatorIssue]
                        cur_data["delta"] += delta_usage  # pyright: ignore[reportOperatorIssue]

                if not modules:
                    break
                next_module = modules.pop(0)
                cur_text = _move_up_tree(cur_text, next_module)
                cur_data = _move_up_tree(cur_data, next_module)
                cur_bss = _move_up_tree(cur_bss, next_module)

        tree_rom = {
            "name": "ROM",
            "value": tree_text["value"] + tree_data["value"],  # pyright: ignore[reportOperatorIssue]
            "delta": tree_text["delta"] + tree_data["delta"],  # pyright: ignore[reportOperatorIssue]
            "children": [tree_text, tree_data],
        }
        tree_ram = {
            "name": "RAM",
            "value": tree_bss["value"] + tree_data["value"],  # pyright: ignore[reportOperatorIssue]
            "delta": tree_bss["delta"] + tree_data["delta"],  # pyright: ignore[reportOperatorIssue]
            "children": [tree_bss, tree_data],
        }

        jinja_loader = FileSystemLoader(pathlib.Path(__file__).resolve().parent)
        jinja_environment = Environment(loader=jinja_loader, undefined=StrictUndefined)

        template = jinja_environment.get_template("memap_flamegraph.html")
        data = {"name": self.map_file_path.stem, "rom": json.dumps(tree_rom), "ram": json.dumps(tree_ram)}
        _ = file_desc.write(template.render(data))

    @staticmethod
    def generate_json(file_desc: TextIO, result: MemapResult) -> None:
        """
        Generate a json file from a memory map
        """
        _ = file_desc.write(result.model_dump_json(indent=4))

    @staticmethod
    def generate_table(result: MemapResult) -> str:
        """
        Generate a table from a memory map

        Returns: string of the generated table
        """
        # Create table
        columns = ["Source", "Zeroed RAM", "Initialized RAM", "Flash"]
        column_types = [OutputSectionType.RAM_NO_INIT, OutputSectionType.RAM_INIT, OutputSectionType.FLASH]

        table = PrettyTable(columns, junction_char="|", hrules=HRuleStyle.HEADER)
        table.align["Source"] = "l"
        for col in columns[1:]:
            table.align[col] = "r"

        def _format_usage_string(usage: int, delta_usage: int | None) -> str:
            if delta_usage is None:
                return f"{usage}"
            else:
                return f"{usage}({delta_usage:+})"

        for breakdown_ele in result.usage_breakdown:
            row = [str(breakdown_ele.source)]
            for sect_type in column_types:
                row.append(
                    _format_usage_string(
                        breakdown_ele.usage_by_type.get(sect_type, 0),
                        None
                        if breakdown_ele.delta_usage_by_type is None
                        else breakdown_ele.delta_usage_by_type.get(sect_type, 0),
                    )
                )

            table.add_row(row)

        subtotal_row = ["Subtotals"]
        for sect_type in column_types:
            subtotal_row.append(
                _format_usage_string(
                    result.usage_subtotals.get(sect_type, 0),
                    None if result.delta_usage_subtotals is None else result.delta_usage_subtotals.get(sect_type, 0),
                )
            )

        table.add_row(subtotal_row)

        output = table.get_string()
        output += "\n"

        output += f"Total Static RAM memory (zeroed + initialized): {result.summary.static_ram}({0 if result.summary.static_ram_delta is None else result.summary.static_ram_delta:+}) bytes\n"
        output += f"Total Flash memory (code + RAM initializers): {result.summary.total_flash}({0 if result.summary.total_flash_delta is None else result.summary.total_flash_delta:+}) bytes\n"

        output += "\n"
        for bank in result.bank_usage:
            output += (
                f"{bank.bank_type} Bank {bank.bank_name}: {bank.bytes_used}({0 if bank.delta_bytes_used is None else bank.delta_bytes_used:+})/"
                f"{bank.bank_size} bytes used, "
                f"{bank.percent_used * 100:.01f}% ({100 * (0 if bank.delta_percent_used is None else bank.delta_percent_used):+.01f}%) used\n"
            )

        return output

    def compute_result(self) -> MemapResult:
        """
        Generates summary of memory usage for main areas.
        """
        # Compute subtotals
        usage_subtotals: dict[str, int] = defaultdict(int)
        usage_delta_subtotals: dict[str, int] = defaultdict(int)

        sections_to_report: list[str] = [
            section
            for section, sect_type in self.output_section_types.items()
            if sect_type != OutputSectionType.UNKNOWN
        ]

        for mod in self.obj_size_map.values():
            for k in sections_to_report:
                usage_subtotals[k] += mod.get(k, 0)
                usage_delta_subtotals[k] += mod.get(k, 0)
        if self.old_obj_size_map:
            for mod in self.old_obj_size_map.values():
                for k in sections_to_report:
                    usage_delta_subtotals[k] -= mod.get(k, 0)

        usage_subtotals_by_type: dict[OutputSectionType, int] = defaultdict(int)
        delta_usage_subtotals_by_type: dict[OutputSectionType, int] | None = (
            None if self.old_map_file is None else defaultdict(int)
        )

        for output_section, usage in usage_subtotals.items():
            usage_subtotals_by_type[self.output_section_types[output_section]] += usage
        if delta_usage_subtotals_by_type is not None:
            for output_section, delta in usage_delta_subtotals.items():
                delta_usage_subtotals_by_type[self.output_section_types[output_section]] += delta

        # Compute totals
        sections_consuming_ram = [
            output_sec
            for output_sec, sec_type in self.output_section_types.items()
            if sec_type in {OutputSectionType.RAM_INIT, OutputSectionType.RAM_NO_INIT}
        ]
        sections_consuming_flash = [
            output_sec
            for output_sec, sec_type in self.output_section_types.items()
            if sec_type in {OutputSectionType.RAM_INIT, OutputSectionType.FLASH}
        ]

        summary = MemapResult.Summary(
            static_ram=sum(usage_subtotals[output_sec] for output_sec in sections_consuming_ram),
            static_ram_delta=None
            if self.old_map_file is None
            else sum(usage_delta_subtotals[output_sec] for output_sec in sections_consuming_ram),
            total_flash=sum(usage_subtotals[output_sec] for output_sec in sections_consuming_flash),
            total_flash_delta=None
            if self.old_map_file is None
            else sum(usage_delta_subtotals[output_sec] for output_sec in sections_consuming_flash),
        )

        # Compute breakdown
        breakdown_elements = []
        for obj_path, usage_map in sorted(self.short_obj_size_map.items()):
            # Build usage by section
            delta_usage_map = (
                None
                if self.old_short_obj_size_map is None
                else {
                    output_sec: size - self.old_short_obj_size_map.get(obj_path, {}).get(output_sec, 0)
                    for output_sec, size in usage_map.items()
                }
            )

            # Build usage map by section type
            usage_map_by_type = defaultdict(int)
            delta_usage_map_by_type = None if delta_usage_map is None else defaultdict(int)
            for output_sec, size in usage_map.items():
                usage_map_by_type[self.output_section_types[output_sec]] += size
            if delta_usage_map_by_type is not None and delta_usage_map is not None:
                for output_sec, delta in delta_usage_map.items():
                    delta_usage_map_by_type[self.output_section_types[output_sec]] += delta

            breakdown_elements.append(
                MemapResult.BreakdownElement(
                    source=str(obj_path),
                    usage=usage_map,
                    delta_usage=delta_usage_map,
                    usage_by_type=usage_map_by_type,
                    delta_usage_by_type=delta_usage_map_by_type,
                )
            )

        # Compute memory bank usage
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
                        delta_bytes_used=None
                        if old_bank_info is None
                        else bank_info.used_size - old_bank_info.used_size,
                        percent_used=bank_info.used_size / bank_info.total_size,
                        delta_percent_used=None
                        if old_bank_info is None
                        else (bank_info.used_size - old_bank_info.used_size) / bank_info.total_size,
                    )
                )

        return MemapResult(
            summary=summary,
            usage_subtotals=usage_subtotals_by_type,
            delta_usage_subtotals=delta_usage_subtotals_by_type,
            usage_breakdown=breakdown_elements,
            bank_usage=memory_bank_usage,
            output_section_types=self.output_section_types,
        )


def main() -> None:
    """Entry Point"""
    # Parser handling
    parser = ArgumentParser(description="Memory Map File Analyser for Mbed CE")

    _ = parser.add_argument(
        "file",
        type=argparse_filestring_type,
        help="Memory map file to operate on. Old map file to compare against is searched at <this path>.old",
    )

    _ = parser.add_argument(
        "-d", "--depth", dest="depth", type=int, help="specify directory depth level to display report", required=False
    )

    _ = parser.add_argument("-o", "--output", help="output file name", required=False)

    valid_export_formats = ["json", "html", "table"]
    _ = parser.add_argument(
        "-e",
        "--export",
        dest="export",
        required=False,
        default="table",
        type=argparse_lowercase_hyphen_type(valid_export_formats, "export format"),
        help=f"export format (examples: {', '.join(valid_export_formats)}: default)",
    )
    _ = parser.add_argument(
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

    mapfile = pathlib.Path(args.file)
    old_mapfile = mapfile.parent / (mapfile.name + ".old")
    # Note: Limitation of the Mbed build system is that if there is no old map file, it creates an empty file
    # as the old map file. So we need to check that it both exists and has real content in it.
    if not old_mapfile.exists() or old_mapfile.stat().st_size < 10:
        old_mapfile = None

    # Create memap object
    memap = MemapParser(
        mapfile, pathlib.Path(args.memory_banks_json), 2 if args.depth is None else args.depth, old_mapfile
    )

    returned_string = None
    # Write output in file
    if args.output is not None:
        returned_string = memap.generate_output(args.export, pathlib.Path(args.output))
    else:  # Write output in screen
        returned_string = memap.generate_output(args.export)

    if args.export == "table" and returned_string:
        print(returned_string)

    sys.exit(0)


if __name__ == "__main__":
    main()
