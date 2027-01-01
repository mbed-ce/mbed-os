"""
mbed SDK
Copyright (c) 2026 Jamie Smith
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

import pathlib
import sys
from io import StringIO
from os.path import isfile, join
import json
from typing import cast

import mock
import pytest
from memap import memap
from memap.memap import MemapParser, MemoryBankInfo, MemapResult, OutputSectionType
from copy import deepcopy

THIS_SCRIPT_DIR = pathlib.Path(__file__).parent


def test_memap_simple_map_depth_2():
    """
    Test parsing a simple map at depth 2.
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc.map",
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_memory_banks.json",
        2,
    )

    result = parser.compute_result()

    expected_result = MemapResult(
        summary=MemapResult.Summary(static_ram=432, static_ram_delta=None, total_flash=438, total_flash_delta=None),
        usage_subtotals={
            OutputSectionType.FLASH: 414,
            OutputSectionType.RAM_INIT: 24,
            OutputSectionType.RAM_NO_INIT: 408,
        },
        delta_usage_subtotals=None,
        usage_breakdown=[
            MemapResult.BreakdownElement(
                source="[toolchain]/[misc]",
                usage={".text": 8},
                delta_usage=None,
                usage_by_type={OutputSectionType.FLASH: 8},
                delta_usage_by_type=None,
            ),
            MemapResult.BreakdownElement(
                source="[toolchain]/libd16M_tlf.a",
                usage={".text": 8},
                delta_usage=None,
                usage_by_type={OutputSectionType.FLASH: 8},
                delta_usage_by_type=None,
            ),
            MemapResult.BreakdownElement(
                source="common/path",
                usage={".text": 398, ".data": 24, ".bss": 408},
                delta_usage=None,
                usage_by_type={
                    OutputSectionType.FLASH: 398,
                    OutputSectionType.RAM_INIT: 24,
                    OutputSectionType.RAM_NO_INIT: 408,
                },
                delta_usage_by_type=None,
            ),
        ],
        bank_usage=[
            MemapResult.BankUsage(
                bank_type="ROM",
                bank_name="IROM1",
                bank_size=524288,
                bytes_used=438,
                delta_bytes_used=None,
                percent_used=0.000835418701171875,
                delta_percent_used=None,
            ),
            MemapResult.BankUsage(
                bank_type="RAM",
                bank_name="IRAM1",
                bank_size=32768,
                bytes_used=432,
                delta_bytes_used=None,
                percent_used=0.01318359375,
                delta_percent_used=None,
            ),
        ],
        output_section_types={
            ".text": OutputSectionType.FLASH,
            ".data": OutputSectionType.RAM_INIT,
            ".bss": OutputSectionType.RAM_NO_INIT,
        },
    )

    assert result == expected_result


def test_memap_simple_map_with_old_map():
    """
    Test parsing a simple map and comparing it against an old version.
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc.map",
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_memory_banks.json",
        2,
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc_old.map",
    )

    result = parser.compute_result()

    expected_result = MemapResult(
        summary=MemapResult.Summary(static_ram=432, static_ram_delta=-256, total_flash=438, total_flash_delta=54),
        usage_subtotals={
            OutputSectionType.FLASH: 414,
            OutputSectionType.RAM_INIT: 24,
            OutputSectionType.RAM_NO_INIT: 408,
        },
        delta_usage_subtotals={
            OutputSectionType.FLASH: 0x36,
            OutputSectionType.RAM_INIT: 0,
            OutputSectionType.RAM_NO_INIT: -0x100,
        },
        usage_breakdown=[
            MemapResult.BreakdownElement(
                source="[toolchain]/[misc]",
                usage={".text": 8},
                delta_usage={".text": 0},
                usage_by_type={OutputSectionType.FLASH: 8},
                delta_usage_by_type={OutputSectionType.FLASH: 0},
            ),
            MemapResult.BreakdownElement(
                source="[toolchain]/libd16M_tlf.a",
                usage={".text": 8},
                delta_usage={".text": 0},
                usage_by_type={OutputSectionType.FLASH: 8},
                delta_usage_by_type={OutputSectionType.FLASH: 0},
            ),
            MemapResult.BreakdownElement(
                source="common/path",
                usage={".text": 398, ".data": 24, ".bss": 408},
                delta_usage={".text": 0x36, ".data": 0, ".bss": -0x100},
                usage_by_type={
                    OutputSectionType.FLASH: 398,
                    OutputSectionType.RAM_INIT: 24,
                    OutputSectionType.RAM_NO_INIT: 408,
                },
                delta_usage_by_type={
                    OutputSectionType.FLASH: 0x36,
                    OutputSectionType.RAM_INIT: 0,
                    OutputSectionType.RAM_NO_INIT: -0x100,
                },
            ),
        ],
        bank_usage=[
            MemapResult.BankUsage(
                bank_type="ROM",
                bank_name="IROM1",
                bank_size=524288,
                bytes_used=438,
                delta_bytes_used=0x36,
                percent_used=0.000835418701171875,
                delta_percent_used=0x36 / 524288,
            ),
            MemapResult.BankUsage(
                bank_type="RAM",
                bank_name="IRAM1",
                bank_size=32768,
                bytes_used=432,
                delta_bytes_used=-0x100,
                percent_used=0.01318359375,
                delta_percent_used=-0x100 / 32768,
            ),
        ],
        output_section_types={
            ".text": OutputSectionType.FLASH,
            ".data": OutputSectionType.RAM_INIT,
            ".bss": OutputSectionType.RAM_NO_INIT,
        },
    )

    assert result == expected_result


def test_memap_print_report():
    """
    Test printing a map report
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc.map",
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_memory_banks.json",
        2,
    )
    result = parser.generate_output("table", None)

    assert (
        result
        == """\
| Source                    | Zeroed RAM | Initialized RAM | Flash |
|---------------------------|------------|-----------------|-------|
| [toolchain]/[misc]        |          0 |               0 |     8 |
| [toolchain]/libd16M_tlf.a |          0 |               0 |     8 |
| common/path               |        408 |              24 |   398 |
| Subtotals                 |        408 |              24 |   414 |
Total Static RAM memory (zeroed + initialized): 432(+0) bytes
Total Flash memory (code + RAM initializers): 438(+0) bytes

ROM Bank IROM1: 438(+0)/524288 bytes used, 0.1% (+0.0%) used
RAM Bank IRAM1: 432(+0)/32768 bytes used, 1.3% (+0.0%) used
"""
    )


def test_memap_print_report_with_old_map():
    """
    Test printing a map report with an old map
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc.map",
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_memory_banks.json",
        2,
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc_old.map",
    )
    result = parser.generate_output("table", None)

    assert (
        result
        == """\
| Source                    | Zeroed RAM | Initialized RAM |    Flash |
|---------------------------|------------|-----------------|----------|
| [toolchain]/[misc]        |      0(+0) |           0(+0) |    8(+0) |
| [toolchain]/libd16M_tlf.a |      0(+0) |           0(+0) |    8(+0) |
| common/path               |  408(-256) |          24(+0) | 398(+54) |
| Subtotals                 |  408(-256) |          24(+0) | 414(+54) |
Total Static RAM memory (zeroed + initialized): 432(-256) bytes
Total Flash memory (code + RAM initializers): 438(+54) bytes

ROM Bank IROM1: 438(+54)/524288 bytes used, 0.1% (+0.0%) used
RAM Bank IRAM1: 432(-256)/32768 bytes used, 1.3% (-0.8%) used
"""
    )


def test_memap_print_report_depth_4():
    """
    Test printing a map report at dept 4, so we see more detail
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc.map",
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_memory_banks.json",
        4,
        THIS_SCRIPT_DIR / "simple_test" / "simple_test_gcc_old.map",
    )
    result = parser.generate_output("table", None)

    print(result)

    assert (
        result
        == """\
| Source                             | Zeroed RAM | Initialized RAM |    Flash |
|------------------------------------|------------|-----------------|----------|
| [toolchain]/[misc]/foo.o           |      0(+0) |           0(+0) |    8(+0) |
| [toolchain]/libd16M_tlf.a/__main.o |      0(+0) |           0(+0) |    8(+0) |
| common/path/data/data.o            |      0(+0) |          24(+0) |    0(+0) |
| common/path/data.o                 |  408(-256) |           0(+0) |    0(+0) |
| common/path/irqs/irqs.o            |      0(+0) |           0(+0) |  152(+0) |
| common/path/main.o                 |      0(+0) |           0(+0) |  54(+54) |
| common/path/startup/startup.o      |      0(+0) |           0(+0) |  192(+0) |
| Subtotals                          |  408(-256) |          24(+0) | 414(+54) |
Total Static RAM memory (zeroed + initialized): 432(-256) bytes
Total Flash memory (code + RAM initializers): 438(+54) bytes

ROM Bank IROM1: 438(+54)/524288 bytes used, 0.1% (+0.0%) used
RAM Bank IRAM1: 432(-256)/32768 bytes used, 1.3% (-0.8%) used
"""
    )


def test_memap_print_report_cli_network_example():
    """
    Test printing a memap report for a real Mbed application (CLI network example test built for LPC1768)
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "cli_network_example_test" / "mbed-cli-network-example.elf.map",
        THIS_SCRIPT_DIR / "cli_network_example_test" / "memory_banks.json",
        2,
        THIS_SCRIPT_DIR / "cli_network_example_test" / "mbed-cli-network-example.elf.map.old",
    )
    result = parser.generate_output("table", None)
    expected_result = """\
| Source                                  |  Zeroed RAM | Initialized RAM |        Flash |
|-----------------------------------------|-------------|-----------------|--------------|
| CMakeFiles/mbed-cli-network-example.dir |    3630(+0) |          10(+0) |    13087(+0) |
| [fill]                                  |      66(+4) |          23(+0) |      825(-4) |
| [toolchain]/[misc]                      |      25(+0) |          12(+0) |      300(+0) |
| [toolchain]/libc.a                      |     414(+0) |        2264(+0) |    93308(+0) |
| [toolchain]/libgcc.a                    |       0(+0) |           0(+0) |     8780(+0) |
| [toolchain]/libstdc++.a                 |      44(+0) |          24(+0) |    10981(+0) |
| mbed-ntp-client/libfreertos-coreSNTP.a  |       0(+0) |           0(+0) |     2887(+0) |
| mbed-ntp-client/libmbed-ntp-client.a    |     316(+0) |           0(+0) |     1302(+0) |
| mbed-os/CMakeFiles                      |   10489(+4) |         500(+0) |   42599(+28) |
| mbed-os/connectivity                    | 27152(-224) |         143(+0) |  66428(+142) |
| mbed-os/platform                        |      16(+0) |           0(+0) |      464(+0) |
| Subtotals                               | 42152(-216) |        2976(+0) | 240961(+166) |
Total Static RAM memory (zeroed + initialized): 45128(-216) bytes
Total Flash memory (code + RAM initializers): 243937(+166) bytes

ROM Bank IROM1: 243937(+166)/524288 bytes used, 46.5% (+0.0%) used
RAM Bank IRAM1: 20568(+8)/32768 bytes used, 62.8% (+0.0%) used
RAM Bank IRAM2: 24560(-224)/32768 bytes used, 75.0% (-0.7%) used
"""
    assert result == expected_result


def test_memap_html_report_cli_network_example():
    """
    Test generating a memap HTML report for a real Mbed application (CLI network example test built for LPC1768)
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "cli_network_example_test" / "mbed-cli-network-example.elf.map",
        THIS_SCRIPT_DIR / "cli_network_example_test" / "memory_banks.json",
        10,
        THIS_SCRIPT_DIR / "cli_network_example_test" / "mbed-cli-network-example.elf.map.old",
    )

    mock_output_file = mock.Mock()
    result_io = StringIO()
    result_io.close = lambda: None  # Prevent the code under test from closing the stringio
    mock_output_file.open.return_value = result_io
    parser.generate_output("html", cast(pathlib.Path, cast(object, mock_output_file)))

    expected_result_file = THIS_SCRIPT_DIR / "cli_network_example_test" / "expected_memap.html"
    assert expected_result_file.read_text(encoding="utf-8") == result_io.getvalue()


def test_memap_json_report_cli_network_example():
    """
    Test generating a memap JSON report for a real Mbed application (CLI network example test built for LPC1768)
    """

    parser = MemapParser(
        THIS_SCRIPT_DIR / "cli_network_example_test" / "mbed-cli-network-example.elf.map",
        THIS_SCRIPT_DIR / "cli_network_example_test" / "memory_banks.json",
        6,
        THIS_SCRIPT_DIR / "cli_network_example_test" / "mbed-cli-network-example.elf.map.old",
    )

    mock_output_file = mock.Mock()
    result_io = StringIO()
    result_io.close = lambda: None  # Prevent the code under test from closing the stringio
    mock_output_file.open.return_value = result_io
    parser.generate_output("json", cast(pathlib.Path, cast(object, mock_output_file)))

    expected_result_file = THIS_SCRIPT_DIR / "cli_network_example_test" / "expected_memap.json"
    assert expected_result_file.read_text(encoding="utf-8") == result_io.getvalue()
