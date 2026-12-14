#!/usr/bin/env python3
import sys
import os
sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))
from buildcommon import BuildProject

BuildProject(
    name                = "DirectX-Headers",
    default_args        = ["-DBUILD_TESTING=OFF"],
)