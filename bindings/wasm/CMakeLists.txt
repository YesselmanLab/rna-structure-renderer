# Built only under Emscripten: see js/build.sh.
add_executable(rna_render_wasm module.cpp)
target_link_libraries(rna_render_wasm PRIVATE rna_render_core)

set_target_properties(rna_render_wasm PROPERTIES
  OUTPUT_NAME rna_structure_renderer
  RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})

# Native WebAssembly exceptions, so a rejected setting reaches JavaScript as
# a thrown error and leaves the module usable; without this the C++ throw
# aborts the whole instance.
target_compile_options(rna_render_wasm PRIVATE -fwasm-exceptions)
target_compile_options(rna_render_core PRIVATE -fwasm-exceptions -msimd128)

# MODULARIZE gives one factory function that works in Node and in a browser;
# ALLOW_MEMORY_GROWTH lets large structures and images allocate their buffers;
# SINGLE_FILE embeds the .wasm so the package is one file to serve;
# getExceptionMessage lets js/index.js read a C++ exception's text.
# -msimd128 lets the compiler vectorize the per-row passes.
target_link_options(rna_render_wasm PRIVATE
  --bind
  -fwasm-exceptions
  -sMODULARIZE=1
  -sEXPORT_NAME=createRnaStructureRenderer
  -sEXPORT_ES6=1
  -sALLOW_MEMORY_GROWTH=1
  -sSTACK_SIZE=1048576
  -sSINGLE_FILE=1
  -sEXPORTED_RUNTIME_METHODS=getExceptionMessage,decrementExceptionRefcount
  -sENVIRONMENT=web,node
  -O3)
