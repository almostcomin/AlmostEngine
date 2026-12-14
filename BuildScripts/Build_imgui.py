#!/usr/bin/env python3
import sys
import os
sys.path.append(os.path.join(os.path.dirname(__file__), "BuildScripts"))
from buildcommon import BuildProject
from thirdparties import Get3rdPartyConf

_sdl = Get3rdPartyConf("SDL")

def imgui_extra_args(target, config):
    sdl_include = os.path.join(_sdl.install_path(target, config), "include")
    sdl_include = os.path.normpath(sdl_include).replace('\\', '/')
    return [f"-DSDL3_INCLUDE_DIR={sdl_include}"]

BuildProject(
    name                = "imgui",
    default_args        = [
        "-DIMGUI_ENABLE_SDL3=ON",
        "-DIMGUI_ENABLE_WIN32=OFF",
        "-DIMGUI_ENABLE_DX12=OFF",
        "-DIMGUI_BUILD_EXAMPLES=OFF",
        "-DIMGUI_BUILD_DEMO=OFF",
        "-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS=ON", ],
    extra_args_func     = imgui_extra_args        
)