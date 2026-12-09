cmake_minimum_required(VERSION 3.20)

project(
  rna_structure_renderer
  VERSION 0.1.0
  DESCRIPTION "Fast, configurable software renderer for RNA 3D structures"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(RNA_RENDER_BUILD_TESTS "Build the core's ctest suite" ON)
option(RNA_RENDER_BUILD_PYTHON "Build the Python extension" OFF)

# The Python extension links the static core into a shared object.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_subdirectory(core)

if(RNA_RENDER_BUILD_PYTHON OR SKBUILD)
  add_subdirectory(bindings/python)
endif()

if(EMSCRIPTEN)
  add_subdirectory(bindings/wasm)
endif()

if(RNA_RENDER_BUILD_TESTS AND NOT SKBUILD AND NOT EMSCRIPTEN)
  enable_testing()
  add_subdirectory(core/tests)
endif()
