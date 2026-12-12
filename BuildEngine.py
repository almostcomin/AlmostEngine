#!/usr/bin/env python3
"""
Build the engine using CMake presets (CMakePresets.json).

All configuration (build dir, generator, cache variables) lives in the
presets — this script only picks presets and runs CMake.

Usage:
    python BuildEngine.py --preset linux-vk-clang-debug
    python BuildEngine.py --target linux-vk-clang --config All   # deprecated alias
    python BuildEngine.py --list-presets
"""

import argparse
import os
import shutil
import subprocess
import sys

sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))
from setupenv import add_target_argument
from cmakepresets import build_presets, build_presets_for_target, get_build_preset

ENGINE_ROOT = os.path.dirname(os.path.abspath(__file__))
ALL_CONFIGS = ["Debug", "Release", "RelWithDebInfo"]


def build_preset(preset_name):
    """Configure (idempotent) and build using the given build preset."""
    preset = get_build_preset(preset_name)
    if preset is None:
        print(f"ERROR: build preset '{preset_name}' not found in CMakePresets.json")
        sys.exit(1)

    configure_preset = preset.get("configurePreset")
    if configure_preset:
        print(f"\n⚙️  Configuring (preset: {configure_preset})")
        subprocess.run(["cmake", "--preset", configure_preset],
                       cwd=ENGINE_ROOT, check=True)

    print(f"\n🔨 Building (preset: {preset_name})")
    subprocess.run(["cmake", "--build", "--preset", preset_name],
                   cwd=ENGINE_ROOT, check=True)
    print(f"\n✅ Build finished: {preset_name}")


def preset_names_for_target(target, config_name):
    """Map the deprecated --target/--config alias to build preset names."""
    configs = ALL_CONFIGS if config_name == "All" else [config_name or "Release"]
    available = build_presets_for_target(target)
    names = []
    for config in configs:
        name = f"{target}-{config.lower()}"
        if name not in available:
            print(f"ERROR: no build preset '{name}' in CMakePresets.json")
            sys.exit(1)
        names.append(name)
    return names


def main():
    parser = argparse.ArgumentParser(
        description="Build the engine using CMake presets")
    parser.add_argument("--preset", choices=build_presets(),
                        help="Build preset from CMakePresets.json")
    parser.add_argument("--config", choices=ALL_CONFIGS + ["All"],
                        help="Build configuration (only with the deprecated --target)")
    parser.add_argument("--list-presets", action="store_true",
                        help="List available build presets and exit")
    add_target_argument(parser, required=False)
    args = parser.parse_args()

    if args.list_presets:
        print("Available build presets:")
        for name in build_presets():
            print(f"  - {name}")
        return

    if args.target and args.preset:
        parser.error("--preset and --target are mutually exclusive")

    if not shutil.which("cmake"):
        print("ERROR: cmake not found in PATH. Please install CMake (3.21+).")
        sys.exit(1)

    if args.target:
        print("⚠️  --target/--config is deprecated; prefer --preset <name>")
        names = preset_names_for_target(args.target, args.config)
    elif args.preset:
        if args.config:
            parser.error("--config can only be used with --target (deprecated)")
        names = [args.preset]
    else:
        parser.print_usage()
        sys.exit(1)

    for name in names:
        build_preset(name)

    if len(names) > 1:
        print("\n✅ All configurations built")


if __name__ == "__main__":
    main()
