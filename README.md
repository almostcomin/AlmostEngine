# AlmostEngine

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)
[![Platform](https://img.shields.io/badge/platform-Windows-blue)]()
[![C++](https://img.shields.io/badge/C++-23-blue.svg)](https://isocpp.org/)

**AlmostEngine** is a personal graphics and game engine project — built to learn, experiment, and showcase modern rendering techniques.

---

## Features

- DirectX 12 Backend
- glTF file loader
- Physically Based Rendering (PBR)
- Fully bindless pipeline
- GPU-driven rendering: GPU frustum culling + indirect draws (SM 6.8 required)
- WBOIT
- Directional, point and spot lights
- Shadow mapping
- Physically Based Bloom

---

## Dependencies

Third-party libraries are included as Git submodules:

| Library | Purpose |
|---------|---------|
| [SDL3](https://github.com/libsdl-org/SDL) | Window management and input |
| [ImGui](https://github.com/ocornut/imgui) | UI (docking branch) |
| [DirectXTex](https://github.com/microsoft/DirectXTex) | Texture loading and processing |
| [stb_image](https://github.com/nothings/stb) | Image loading |
| [WinPixEventRuntime](https://github.com/microsoft/Pix) | GPU profiling |

Build toolchain: **CMake 3.20+**, **Python 3.13+**, **LLVM/Clang** (or **Clang-cl** on Windows).

---

## Build Instructions (Windows)

> Linux support is experimental (Vulkan backend in progress).

```bash
# 1. Clone with all submodules (IMPORTANT!)
git clone --recursive https://github.com/almostcomin/AlmostEngine.git
cd AlmostEngine

# 2. Build third-party dependencies (first time only)
python BuildScripts/Build3rdParties.py --target {win-dx12-clang,win-dx12-msvc,linux-vk-clang} [--config {Debug,Release,RelWithDebInfo,All}]

# 3. Generate Visual Studio solution (optional, for IDE development)
python GenerateVSProjects.py --preset win-dx12-clang

# 4. Alternatively, build directly from the command line:
python BuildEngine.py --preset win-dx12-clang-release
#    (run `python BuildEngine.py --list-presets` to see all presets)
```

### Build system vocabulary

- **Target** (triplet): platform + graphics API + compiler, e.g. `win-dx12-clang`, `win-dx12-msvc`, `linux-vk-clang`. Used to build dependencies (`Build3rdParties.py --target ...`) and names the `3rdParty/<lib>/<target>/<config>` install layout. Defined in `BuildScripts/configs/`.
- **Configure preset**: how a build tree is generated. On Linux (Ninja, single-config) there is one per build config (`linux-vk-clang-debug`); on Windows (Visual Studio, multi-config) there is one per target (`win-dx12-clang`), because a single `.sln` contains Debug + Release + RelWithDebInfo. Defined in `CMakePresets.json`.
- **Build preset**: `<target>-<config>` — compiles one config inside an already-configured tree. Used by `BuildEngine.py --preset ...`.

Rule of thumb:

- `python BuildEngine.py --preset <target>-<config>`
- `python GenerateVSProjects.py --preset <target>` (Windows only)

---
## Future Work
- MBOIT
- Bloom in compute
- DXR / Raytracing
- Image Based Lighting
- Cascaded Shadow Maps
- Depth of Field
