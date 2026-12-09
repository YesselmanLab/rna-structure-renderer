add_library(rna_render_core
  src/structure.cpp
  src/selection.cpp
  src/settings.cpp
  src/display.cpp
  src/scene.cpp
  src/ribbon.cpp
  src/shapes.cpp
  src/renderer.cpp
  src/png.cpp
  src/viewer.cpp
  src/viewer_report.cpp
  src/viewer_grid.cpp
  src/viewer_view.cpp
  src/commands.cpp
)

target_include_directories(rna_render_core
  PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# The core deliberately has no dependencies: it must compile unchanged for
# native builds, pybind11 and Emscripten.
target_compile_options(rna_render_core PRIVATE
  -Wall -Wextra -Wpedantic -fvisibility=hidden)

# Native builds split each frame across threads; WebAssembly runs one.
if(NOT EMSCRIPTEN)
  find_package(Threads REQUIRED)
  target_link_libraries(rna_render_core PUBLIC Threads::Threads)
endif()

if(NOT SKBUILD AND NOT EMSCRIPTEN)
  add_executable(rna-structure-renderer app/main.cpp)
  target_link_libraries(rna-structure-renderer PRIVATE rna_render_core)
endif()
