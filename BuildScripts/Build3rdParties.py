#!/usr/bin/env python3
"""
Build all 3rd-party dependencies for AlmostEngine.

Usage:
    python Build3rdParties.py --target <target> [--config <config>]

Targets:
    win-dx12-clang   - Windows 64-bit with DirectX 12 (Clang)
    linux-vk-clang   - Linux 64-bit with Vulkan (Clang)

Configurations:
    Debug, Release, RelWithDebInfo, or All (compiles all three)
"""

import subprocess
import os
import sys
import argparse

# Add BuildScripts to path (if needed)
sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))

from setupenv import add_target_argument
from thirdparties import BuildTable

# Directory containing all build scripts (same as this script's directory)
BUILD_SCRIPTS_DIR = os.path.dirname(__file__)

def main():
    parser = argparse.ArgumentParser(description="Build all 3rd-party dependencies")
    add_target_argument(parser)
    parser.add_argument("--config", choices=["Debug", "Release", "RelWithDebInfo", "All"], default="Release",
                        help="Build configuration (Debug, Release, RelWithDebInfo, or All)")
    args = parser.parse_args()

    print(f"\n{'='*60}")
    print(f"Building all dependencies for target: {args.target}")
    print(f"Configuration(s): {args.config}")
    print(f"{'='*60}\n")

    succeeded = []
    failed = []
    skipped = []

    for entry in BuildTable():
        # Check compatibility
        if not entry.supports(args.target):
            print(f"⏭️  Skipping {entry.script}: incompatible with {args.target}")
            skipped.append(entry.script)
            continue

        script_path = os.path.join(BUILD_SCRIPTS_DIR, entry.script)
        if not os.path.isfile(script_path):
            print(f"⚠️  Skipping {entry.script}: file not found at {script_path}")
            skipped.append(entry.script)
            continue

        print(f"\n{'─'*60}")
        print(f"Running {entry.script}")
        print(f"{'─'*60}")

        try:
            subprocess.run([
                sys.executable, script_path,
                "--target", args.target,
                "--config", args.config
            ], check=True)
            print(f"✅ {entry.script} completed successfully")
            succeeded.append(entry.script)
        except subprocess.CalledProcessError as e:
            print(f"❌ {entry.script} failed with error: {e}")
            failed.append(entry.script)
            # Stop on first failure (dependencies not met)
            break

    # Summary
    print(f"\n{'='*60}")
    print("BUILD SUMMARY")
    print(f"{'='*60}")
    print(f"Target: {args.target}")
    print(f"Configuration(s): {args.config}")
    print(f"\n✅ Succeeded: {len(succeeded)}")
    for s in succeeded:
        print(f"   - {s}")
    print(f"\n⏭️  Skipped: {len(skipped)}")
    for s in skipped:
        print(f"   - {s}")
    if failed:
        print(f"\n❌ Failed: {len(failed)}")
        for f in failed:
            print(f"   - {f}")
        sys.exit(1)
    else:
        print("\n✅ All compatible dependencies built successfully!")

if __name__ == "__main__":
    main()