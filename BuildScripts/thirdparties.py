#!/usr/bin/env python3
"""
Single source of truth for the 3rd-party projects managed by BuildScripts.

Every script that needs to know WHICH 3rd parties exist, WHERE their
sources live, WHERE they get installed and WHICH targets support them
reads that information from here: Build3rdParties, Uninstall3rdParties
and the per-library Build_*.py scripts included.

Adding a new 3rd party:
    1. Add the sources under 3rdParty/Sources/<Name> (usually a submodule).
    2. Add an entry to THIRD_PARTIES (list order = build order).
    3. Create Build_<Name>.py taking its paths from the registry and
       keeping only the CMake flags specific to the library.

Clean3rdParties needs no per-library information (it removes the whole
3rdParty/_build tree). Uninstall3rdParties only ever removes directories
derived from this registry, so vendored binaries (3rdParty/dxc,
3rdParty/WinPixEventRuntime) are safe by construction.
"""

import os
from dataclasses import dataclass

# Repository root: the parent of the BuildScripts directory.
REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


@dataclass(frozen=True)
class ThirdParty:
    # Key and directory name under 3rdParty/ ("SDL", "KTX-Software", ...).
    name: str
    # Build script file name, relative to BuildScripts/.
    script: str
    # Paths relative to the repository root.
    source_dir: str
    build_dir: str | None   # None for header-only libraries
    install_dir: str
    # Supported targets: "all", or an explicit tuple of target names
    # (see BuildScripts/configs/).
    targets: str | tuple = "all"
    # "cmake": built and installed per target/config.
    # "headers": target/config-independent copy (e.g. stb).
    kind: str = "cmake"
    # Whether Build3rdParties.py builds it in the "build all" flow.
    in_build_all: bool = True

    def _rel(self, path):
        # BuildProject() expects paths relative to BuildScripts/.
        return os.path.join("..", path)

    @property
    def source_rel(self):
        return self._rel(self.source_dir)

    @property
    def build_base_rel(self):
        return self._rel(self.build_dir)

    @property
    def install_rel(self):
        return self._rel(self.install_dir)

    def supports(self, target):
        return self.targets == "all" or target in self.targets

    def install_path(self, target=None, config=None):
        """Absolute install path, optionally scoped to target/config.
        Header-only libraries ignore both."""
        path = self.install_dir
        if self.kind == "cmake":
            if target:
                path = os.path.join(path, target)
            if config:
                path = os.path.join(path, config)
        return os.path.join(REPO_ROOT, path)


# Build order: each entry's script may depend on the ones before it.
THIRD_PARTIES = [
    ThirdParty(
        name        = "SDL",
        script      = "Build_SDL.py",
        source_dir  = "3rdParty/Sources/SDL",
        build_dir   = "3rdParty/_build/SDL",
        install_dir = "3rdParty/SDL",
    ),
    ThirdParty(
        name        = "imgui",
        script      = "Build_imgui.py",
        source_dir  = "3rdParty/Sources/imgui",
        build_dir   = "3rdParty/_build/imgui",
        install_dir = "3rdParty/imgui",
    ),
    ThirdParty(
        name        = "stb",
        script      = "Build_stb.py",
        source_dir  = "3rdParty/Sources/stb",
        build_dir   = None,
        install_dir = "3rdParty/stb",
        kind        = "headers",
    ),
    ThirdParty(
        name        = "DirectX-Headers",
        script      = "Build_DirectX-Headers.py",
        source_dir  = "3rdParty/Sources/DirectX-Headers",
        build_dir   = "3rdParty/_build/DirectX-Headers",
        install_dir = "3rdParty/DirectX-Headers",
        targets     = ("win-dx12-clang", "win-dx12-msvc"),
    ),
    ThirdParty(
        name        = "DirectXTex",
        script      = "Build_DirectXTex.py",
        source_dir  = "3rdParty/Sources/DirectXTex",
        build_dir   = "3rdParty/_build/DirectXTex",
        install_dir = "3rdParty/DirectXTex",
        targets     = ("win-dx12-clang", "win-dx12-msvc"),
    ),
    ThirdParty(
        name        = "tracy",
        script      = "Build_tracy.py",
        source_dir  = "3rdParty/Sources/tracy",
        build_dir   = "3rdParty/_build/tracy",
        install_dir = "3rdParty/tracy",
    ),
    ThirdParty(
        name        = "KTX-Software",
        script      = "Build_KTX-Software.py",
        source_dir  = "3rdParty/Sources/KTX-Software",
        build_dir   = "3rdParty/_build/KTX-Software",
        install_dir = "3rdParty/KTX-Software",
    ),
    # The Tracy profiler server (GUI tool): built separately, not part of
    # the Build3rdParties flow, but installed and therefore uninstallable.
    ThirdParty(
        name         = "tracy-server",
        script       = "BuildTracyServer.py",
        source_dir   = "3rdParty/Sources/tracy/profiler",
        build_dir    = "3rdParty/_build/tracy_profiler",
        install_dir  = "Tools/_tracy_server",
        in_build_all = False,
    ),
]


def Get3rdPartyConf(name):
    """Return the ThirdParty entry with the given name."""
    for entry in THIRD_PARTIES:
        if entry.name == name:
            return entry
    raise KeyError(f"Unknown 3rd-party project: '{name}'")


def BuildTable():
    """Entries built by the Build3rdParties.py flow, in build order."""
    return [entry for entry in THIRD_PARTIES if entry.in_build_all]
