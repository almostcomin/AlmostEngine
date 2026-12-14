#!/usr/bin/env python3
"""
Remove installed 3rd-party libraries and headers.

Complement to Clean3rdParties.py (which only removes the CMake build
trees in 3rdParty/_build). This script deletes what the build scripts
INSTALLED: 3rdParty/<lib>/<target>/<config>, the stb headers and the
Tracy profiler server under Tools/_tracy_server.

Never touched: 3rdParty/Sources (submodules), vendored binaries
(3rdParty/dxc, 3rdParty/WinPixEventRuntime), LICENSES, and 3rdParty/_build.

Usage:
    python Uninstall3rdParties.py                                    # everything
    python Uninstall3rdParties.py --target win-dx12-clang            # one target
    python Uninstall3rdParties.py --target win-dx12-clang --config Debug
    python Uninstall3rdParties.py -y                                 # no confirmation
    python Uninstall3rdParties.py --dry-run

After uninstalling, run Build3rdParties.py for the affected targets
before building the engine.
"""

import argparse
import os

from buildcommon import rmtree_force
from setupenv import add_target_argument
from thirdparties import THIRD_PARTIES

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))


def collect_dirs(target, config):
    """Return the sorted list of existing directories to remove."""
    dirs = []
    for entry in THIRD_PARTIES:
        # Header-only libraries (e.g. stb) have a target/config-independent
        # install: only remove them on a full uninstall.
        if entry.kind == "headers" and (target or config):
            continue
        path = entry.install_path(target, config)
        if os.path.isdir(path):
            dirs.append(os.path.normpath(path))
    return sorted(dirs)


def main():
    parser = argparse.ArgumentParser(
        description="Remove installed 3rd-party libraries and headers"
    )
    add_target_argument(parser, required=False)
    parser.add_argument("--config", choices=["Debug", "Release", "RelWithDebInfo"], default=None,
                        help="Only remove this configuration (default: all)")
    parser.add_argument("-y", "--yes", action="store_true",
                        help="Do not ask for confirmation")
    parser.add_argument("-n", "--dry-run", action="store_true",
                        help="List what would be removed and exit")
    args = parser.parse_args()

    dirs = collect_dirs(args.target, args.config)
    if not dirs:
        print("Nothing to uninstall: no installed 3rd-party files found")
        return

    print(f"{'='*60}")
    print("UNINSTALLING 3RD-PARTY LIBS (installed files only)")
    print(f"{'='*60}")
    print(f"Target: {args.target or 'all'}  |  Configuration: {args.config or 'all'}\n")
    for d in dirs:
        print(f"   - {d}")

    if args.dry_run:
        print("\nDry run: nothing was removed")
        return

    if not args.yes:
        answer = input(f"\nRemove {len(dirs)} director{'y' if len(dirs) == 1 else 'ies'}? [y/N] ")
        if answer.strip().lower() not in ("y", "yes"):
            print("Aborted")
            return

    for d in dirs:
        print(f"Removing {d}")
        rmtree_force(d)

    print("\n✅ Uninstalled. Run Build3rdParties.py for the affected targets "
          "before building the engine")


if __name__ == "__main__":
    main()
