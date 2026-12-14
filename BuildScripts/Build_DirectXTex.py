#!/usr/bin/env python3
import sys
import os
sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))
from buildcommon import BuildProject

BuildProject(
    name                = "DirectXTex",
    default_args        = [
        "-DBUILD_TOOLS=OFF",
        "-DBUILD_SHARED_LIBS=OFF",
        "-DBUILD_SAMPLE=OFF",
        "-DBUILD_DX11=OFF",
        "-DBUILD_DX12=ON",
        "-DBC_USE_OPENMP=ON", ],
)