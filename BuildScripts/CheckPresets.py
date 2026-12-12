#!/usr/bin/env python3
"""
Consistency guard between BuildScripts/configs/<target>.py and CMakePresets.json.

For every configure preset that resolves ALMOSTENGINE_TARGET=<target>, verifies
that the -D cache variables declared in the target's config file are present
with the same value. Exits non-zero on drift.

Compiler variables (CMAKE_C_COMPILER / CMAKE_CXX_COMPILER) are exempt: the
Visual Studio presets intentionally use toolsets (e.g. ClangCL) instead.
Non -D arguments (like "-G Ninja") never apply to presets.

Usage:
    python BuildScripts/CheckPresets.py
"""

import os
import sys

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
from cmakepresets import load_presets, resolved_cache_variables
from setupenv import list_targets, load_config

EXEMPT_VARS = {"CMAKE_C_COMPILER", "CMAKE_CXX_COMPILER"}


def parse_dashd(args_list):
    """Extract {VAR: VALUE} from a list of cmake arguments."""
    variables = {}
    for arg in args_list:
        if arg.startswith("-D") and "=" in arg:
            var, value = arg[2:].split("=", 1)
            variables[var] = value
    return variables


TRUE_VALUES = {"ON", "YES", "TRUE", "1"}
FALSE_VALUES = {"OFF", "NO", "FALSE", "0", ""}


def _norm_value(value):
    """Normalize CMake boolean-ish values (JSON booleans, ON/OFF...) to ON/OFF.

    Non-boolean values (paths, lists, generators...) are returned as strings.
    """
    if isinstance(value, bool):
        return "ON" if value else "OFF"
    upper = str(value).strip().upper()
    if upper in TRUE_VALUES:
        return "ON"
    if upper in FALSE_VALUES:
        return "OFF"
    return str(value)


def main():
    data = load_presets()
    presets_by_name = {
        p["name"]: p for p in data.get("configurePresets", [])
    }
    problems = []

    for target in list_targets():
        config = load_config(target)
        config_vars = parse_dashd(config.get("cmake_args", []))

        matching = [
            p for p in data.get("configurePresets", [])
            if resolved_cache_variables(p, presets_by_name).get("ALMOSTENGINE_TARGET") == target
        ]
        if not matching:
            problems.append(
                f"{target}: no configure preset resolves ALMOSTENGINE_TARGET={target}")
            continue

        for preset in matching:
            preset_vars = resolved_cache_variables(preset, presets_by_name)
            for var, value in config_vars.items():
                if var in EXEMPT_VARS:
                    continue
                if var not in preset_vars:
                    problems.append(
                        f"{target}: preset '{preset['name']}' is missing {var}={value}")
                elif _norm_value(preset_vars[var]) != _norm_value(value):
                    problems.append(
                        f"{target}: preset '{preset['name']}' has {var}={preset_vars[var]}"
                        f" but the config says {var}={value}")
        print(f"✓ {target}: {len(matching)} preset(s) checked")

    if problems:
        print("\n❌ Inconsistencies found between configs/ and CMakePresets.json:")
        for problem in problems:
            print(f"   - {problem}")
        sys.exit(1)
    print("\n✅ configs/ and CMakePresets.json are consistent")


if __name__ == "__main__":
    main()
