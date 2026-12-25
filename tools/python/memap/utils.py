"""
Utilities module for memap.

mbed SDK
Copyright (c) 2011-2013 ARM Limited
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

import argparse
import math
import pathlib
from collections.abc import Callable, Sequence
from typing import Any


def columnate(strings: Sequence[str], separator: str = ", ", chars: int = 80) -> str:
    """
    render a list of strings as a in a bunch of columns

    Positional arguments:
    strings - the strings to columnate

    Keyword arguments;
    separator - the separation between the columns
    chars - the maximum with of a row
    """
    col_width = max(len(s) for s in strings)
    total_width = col_width + len(separator)
    columns = math.floor(chars / total_width)
    output = ""
    for i, string in enumerate(strings):
        append = string
        if i != len(strings) - 1:
            append += separator
        if i % columns == columns - 1:
            append += "\n"
        else:
            append = append.ljust(total_width)
        output += append
    return output


# Wowza, double closure
def argparse_type(
    case_conv_func: Callable[[str], str], prefer_hyphen: bool = False
) -> Callable[[list[str], str], Callable[[str], str]]:
    def middle(lst: list[str], type_name: str) -> Callable[[str], str]:
        def parse_type(string: str) -> str:
            """
            Validate that an argument passed in (as string) is a member of the list of possible arguments.

            Offer a suggestion if the case of
            the string, or the hyphens/underscores do not match the expected
            style of the argument.
            """
            if not isinstance(string, str):
                string = string.decode()
            if prefer_hyphen:
                newstring = case_conv_func(string).replace("_", "-")
            else:
                newstring = case_conv_func(string).replace("-", "_")
            if string in lst:
                return string
            elif string not in lst and newstring in lst:
                message = f"{string} is not a supported {type_name}. Did you mean {newstring}?"
                raise argparse.ArgumentTypeError(message)
            else:
                message = f"{string} is not a supported {type_name}. Supported {type_name}s are:\n{columnate(lst)}"
                raise argparse.ArgumentTypeError(message)

        return parse_type

    return middle


# short cuts for the argparse_type versions
argparse_uppercase_type = argparse_type(str.upper, False)
argparse_lowercase_type = argparse_type(str.lower, False)
argparse_uppercase_hyphen_type = argparse_type(str.upper, True)
argparse_lowercase_hyphen_type = argparse_type(str.lower, True)


def argparse_force_type(case_conv_func: Callable[[str], str]) -> Callable[[list[str], str], Callable[[str], str]]:
    """
    Validate that an argument passed in is a member of the list of possible arguments after converting its case.
    """

    def middle(lst: list[Any], type_name: str) -> Callable[[str], str]:
        """The parser type generator"""
        if not isinstance(lst[0], str):
            lst = [o.decode() for o in lst]

        def parse_type(string: Any) -> str:
            """The parser type"""
            if not isinstance(string, str):
                string = string.decode()
            for option in lst:
                if case_conv_func(string) == case_conv_func(option):
                    return option
            message = f"{string} is not a supported {type_name}. Supported {type_name}s are:\n{columnate(lst)}"
            raise argparse.ArgumentTypeError(message)

        return parse_type

    return middle


# these two types convert the case of their arguments _before_ validation
argparse_force_uppercase_type = argparse_force_type(str.upper)
argparse_force_lowercase_type = argparse_force_type(str.lower)


def argparse_filestring_type(string: str) -> str:
    """
    An argument parser that verifies that a string passed in corresponds to a file
    """
    if pathlib.Path(string).exists():
        return string
    else:
        message = f"{string} does not exist in the filesystem."
        raise argparse.ArgumentTypeError(message)
