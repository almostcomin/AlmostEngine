#!/usr/bin/env python3
import sys
import os
sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))
from buildcommon import BuildProject

def _copy_pdb(target, config, source_dir, install_dir, build_dir):
    """
    DirectXTex's CMakeLists does not install the PDB for its static
    library, which makes link.exe emit LNK4099 for every object in
    DirectXTex.lib. Copy it next to the .lib so the linker finds it.
    """
    import glob
    import shutil

    candidates = glob.glob(os.path.join(build_dir, "**", "DirectXTex.pdb"), recursive=True)
    if not candidates:
        print(f"Warning: no DirectXTex.pdb produced for {config}, LNK4099 may appear")
        return
    lib_dir = os.path.join(install_dir, "lib")
    os.makedirs(lib_dir, exist_ok=True)
    for pdb in candidates:
        shutil.copy2(pdb, lib_dir)
        print(f"Copied {pdb} -> {lib_dir}")

BuildProject(
    name                = "DirectXTex",
    post_install_func   = _copy_pdb,
    default_args        = [
        "-DBUILD_TOOLS=OFF",
        "-DBUILD_SHARED_LIBS=OFF",
        "-DBUILD_SAMPLE=OFF",
        "-DBUILD_DX11=OFF",
        "-DBUILD_DX12=ON",
        "-DBC_USE_OPENMP=ON", ],
)