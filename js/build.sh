#!/bin/sh
# Builds the WebAssembly module into js/. Needs the Emscripten SDK on PATH.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
emcmake cmake -S "$root" -B "$root/build-wasm" -DCMAKE_BUILD_TYPE=Release \
  -DRNA_RENDER_BUILD_TESTS=OFF
cmake --build "$root/build-wasm" -j 6
cp "$root/build-wasm/bindings/wasm/rna_structure_renderer.js" "$root/js/rna_structure_renderer.js"
echo "wrote js/rna_structure_renderer.js"
