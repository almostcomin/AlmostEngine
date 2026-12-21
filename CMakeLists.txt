cmake_minimum_required(VERSION 3.16)

project(AlmostEngine)

set(CMAKE_CONFIGURATION_TYPES "Debug;Release;RelWithDebInfo" CACHE STRING "" FORCE)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIGURATION>")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/$<CONFIGURATION>")

add_subdirectory(Core)
add_subdirectory(RHI)

# Third-party: miniz (zlib-subset required by tinyexr), kept out of the Gfx target
add_library(miniz STATIC "${CMAKE_SOURCE_DIR}/3rdParty/Sources/tinyexr/deps/miniz/miniz.c")
target_include_directories(miniz PUBLIC "${CMAKE_SOURCE_DIR}/3rdParty/Sources/tinyexr/deps/miniz")
set_target_properties(miniz PROPERTIES FOLDER "3rdParty")

add_subdirectory(Gfx)
add_subdirectory(Framework)
add_subdirectory(Apps/AlmostViewer)
add_subdirectory(Apps/Outdoors)

# --- clangd: keep compile_commands.json at the source root ---
# clangd only searches ancestor directories and their "build/" subdirectories,
# but our presets use custom build dirs (_build/<target>/<config>). Sync the
# database to the root on every build so any editor's clangd finds it.
# (The Visual Studio generator cannot export compile commands, so skip it.)
if(CMAKE_EXPORT_COMPILE_COMMANDS AND NOT CMAKE_GENERATOR MATCHES "Visual Studio")
  add_custom_target(publish_compile_commands ALL
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/compile_commands.json"
            "${CMAKE_SOURCE_DIR}/compile_commands.json"
    COMMENT "clangd: syncing compile_commands.json to source root")
endif()