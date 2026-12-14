#!/usr/bin/env python3
"""
Remove all 3rd-party build trees for a fresh build.

Deletes 3rdParty/_build entirely. Installed libraries and headers
(3rdParty/<Project> and Tools/_tracy_server) are not touched.

Usage:
    python Clean3rdParties.py
"""

import os

from buildcommon import rmtree_force

# Build trees live here (outside the submodule sources)
BUILD_DIR = os.path.abspath(
    os.path.join(os.path.dirname(__file__), "..", "3rdParty", "_build")
)

def main():
    if not os.path.isdir(BUILD_DIR):
        print(f"Nothing to clean: {BUILD_DIR} does not exist")
        return

    print(f"{'='*60}")
    print("CLEANING 3RD-PARTY BUILD TREES")
    print(f"{'='*60}")
    print(f"Removing {BUILD_DIR}")

    for entry in sorted(os.listdir(BUILD_DIR)):
        print(f"   - {entry}")

    rmtree_force(BUILD_DIR)
    print("\n✅ 3rd-party build trees removed (installed libs and headers kept)")

if __name__ == "__main__":
    main()
