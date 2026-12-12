#!/usr/bin/env python3
"""
Generate a Visual Studio solution for the engine using a CMake preset.

All configuration (generator, toolset, build dir, cache variables) lives in
CMakePresets.json — this script only picks the preset and runs CMake.

--preset takes a CONFIGURE preset. On Windows the presets are multi-config:
one preset per target (e.g. `win-dx12-clang`) generates a single .sln
containing Debug, Release and RelWithDebInfo. That's why the preset name
matches the target name; the per-config `<target>-<config>` strings are
build presets (used by BuildEngine.py), not configure presets.

Usage:
    python GenerateVSProjects.py --preset win-dx12-clang
    python GenerateVSProjects.py --list-presets
"""

import argparse
import os
import subprocess
import sys

sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))
from cmakepresets import configure_presets, resolve_binary_dir

ENGINE_ROOT = os.path.dirname(os.path.abspath(__file__))


def main():
    parser = argparse.ArgumentParser(
        description="Generate the Visual Studio solution from a CMake configure preset")
    parser.add_argument("--preset", choices=configure_presets(),
                        help="Configure preset from CMakePresets.json "
                             "(multi-config on Windows: one per target, "
                             "generates a .sln with all build configs)")
    parser.add_argument("--list-presets", action="store_true",
                        help="List available configure presets and exit")
    args = parser.parse_args()

    if args.list_presets or not args.preset:
        print("Available configure presets:")
        for name in configure_presets():
            print(f"  - {name}")
        if not args.preset:
            parser.print_usage()
        return

    print(f"Generating Visual Studio solution (preset: {args.preset})...")
    subprocess.run(["cmake", "--preset", args.preset],
                   cwd=ENGINE_ROOT, check=True)

    build_dir = resolve_binary_dir(args.preset)
    if build_dir:
        sln = os.path.join(build_dir, "AlmostEngine.sln")
        print(f"\n✅ Solution generated at: {os.path.normpath(sln)}")


if __name__ == "__main__":
    main()
