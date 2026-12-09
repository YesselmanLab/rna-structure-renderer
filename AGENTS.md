# AGENTS.md

Guide for coding agents (and people) who **use** rna-structure-renderer from another project or
**change** it. Read this file first; it points to everything else.

| you want to | read |
|---|---|
| see what it is and what it draws | [README.md](README.md) |
| put it in another project (web page, Python, C++, command line) | [docs/using-in-another-project.md](docs/using-in-another-project.md) |
| look up a method, command, selection word, setting or JSON shape | [docs/reference.md](docs/reference.md) |
| see every feature working in one page | [examples/viewer.html](examples/viewer.html) |
| see the smallest possible use | [examples/element.html](examples/element.html) |

## What it is, in five lines

- A viewer for RNA (and protein, ligand) 3D structures from PDB or mmCIF text.
- One C++17 core with no dependencies draws on the **CPU**: no GPU, no WebGL, no display needed.
- The same core is used from JavaScript (WebAssembly, one self-contained file), Python (numpy
  images) and a command-line tool, so all three give the same pixels from the same settings.
- Behaviour copies **PyMOL**: its selection language, its commands (`show`, `color`, `set` ...),
  click to select, shift-drag box.
- Public, MIT: https://github.com/YesselmanLab/rna-structure-renderer (branch `main`).

## Paste this into another project's AGENTS.md

```markdown
## 3D structure views: rna-structure-renderer

3D structure views in this project use rna-structure-renderer
(https://github.com/YesselmanLab/rna-structure-renderer; local checkout
`~/local/code/cpp/rna-structure-renderer`). Do not add another molecular viewer (JSmol, 3Dmol.js,
NGL, Mol*) or write WebGL for this.

- Before using it, read its `AGENTS.md`, then `docs/using-in-another-project.md` and
  `docs/reference.md`. Do not guess method names: they are all listed there.
- Web: vendor the five files `js/{index,controls,panel,element,rna_structure_renderer}.js` (copy
  them, note the source commit). Simplest use is the tag
  `<rna-structure-viewer src="model.pdb" panel style="height: 480px">` after
  `<script type="module" src=".../element.js">`; for full control
  `import { createViewer } from "./index.js"`. No network and no build step at run time.
- Python: `pip install <path or git URL>`; `from rna_structure_renderer import Viewer`.
- It loads PDB or mmCIF **text** only. Anything else must be written as PDB text first.
- Drive it with PyMOL-style commands (`viewer.run("as sticks, resi 5-9; color red, chain A")`)
  and one JSON settings document; every structure is a named object whose name is a selection.
- If something is missing, say so and propose the change in the renderer's repository (with
  tests) rather than working around it in this project.
```

## The model, which every interface shares

1. **Objects.** Each loaded file is an object with a unique name. Names keep letters, digits,
   `_`, `.`, `-`; other characters become `_`; a taken name or a selection keyword gets a number
   (`first` becomes `first_2`). Always use the name the load call **returns**.
2. **Selections** are strings in PyMOL's language. An object's name is a selection
   (`1y26 and chain A`). Named selections are made with `select`; `sele` is the one clicks and
   boxes fill.
3. **Display** is per atom: which representations are shown, colors, sizes, hidden or not.
   `styles` in the settings give the starting look; commands edit it afterwards.
   **Setting the settings rebuilds the display from `styles` and discards command edits**, so set
   settings first and run commands after (or change one setting with `set KEY, VALUE`).
4. **Settings** are one JSON document; any subset may be given; an unknown key is an error that
   lists the valid keys.
5. **View** (camera) is separate from edits: undo covers edits, not the view.
6. **Pixels:** every coordinate passed in or out (`pick`, `click`, `project`, `select_box`, grid
   cells) is in image pixels, column from the left and row from the top. In a page with a dense
   screen these are canvas pixels, not CSS pixels; `viewer.project()` in JavaScript also returns
   CSS `x`, `y`.
7. **Errors:** bad input throws with a message that names the problem and the valid choices
   (`std::invalid_argument` in C++, `ValueError` in Python, `Error` in JavaScript). Nothing is
   changed by a call that throws.

## Gotchas that cost time

- In JavaScript, `setSettings` and `run` redraw by themselves; call nothing afterwards. Off a
  canvas (Node, tests) pass `null` as the canvas and use `render()`.
- With `autoResize: true` the canvas must be sized by CSS, not by `width`/`height` attributes.
- Frames are counted from 0 in the APIs and from 1 in the `frame` command.
- `remove` deletes atoms; `disable` only hides them; `delete NAME` removes an object or forgets a
  named selection.
- `deselect` removes the highlight but keeps `sele`; `delete sele` forgets it.
- Moving an object from code is not an undo step unless `save_undo_point()` is called first.
- In the grid layout, application shapes (`set_shapes`) are not drawn and sliding the view does
  nothing.
- The browser build is single-threaded: about 30 ms per full 800 x 600 frame. Native is 5 to 40 ms
  for anything up to a ribosome. Measure before promising smooth motion on a very large canvas.
- Bad input is always an error with a message (`ValueError`, `Error`, `std::invalid_argument`),
  never a crash: out-of-range settings, `nan`, damaged files, absurd sizes. The ranges are in
  `docs/reference.md` under Limits. `core/tests/stress_test.cpp` makes random calls and damaged
  files to keep it so; add an input there when one breaks.
- A viewer holds about 170 MB while it draws at the default size. The browser frees it after 3
  idle seconds; elsewhere call `release_buffers()` on viewers that are kept but not drawn.
- Loading by PDB ID needs the network and exists only in Python and JavaScript.
- An application with its own mouse handling: `createViewer(canvas, {controls: false})`, move
  things with `rotate`/`pan`/`zoom`/`setObjectPlacement`, turn a pointer position into a scene
  point with `unproject`, call `drawMoving()` during a drag and `settle()` at its end. Gizmos and
  markers go in with `setShapes` (spheres, cylinders, cones, rings); ghosts are
  `set transparency, 0.6, NAME` or a shape color with alpha.
- Recoloring many residues: `colorResidues(colors, selection)`, not one `color` command each.
- Not built: surfaces, text labels in the image, base-pair or hydrogen-bond annotation, writing a
  structure back to a file, mutating or building residues.

## Changing this repository

Layout:

| path | holds |
|---|---|
| `core/include/rna_render/` | the public C++ headers; every function is documented there |
| `core/src/` | `structure` (read files, objects, frames), `selection`, `display` (per-atom look), `scene` and `shapes` (geometry), `renderer` (ray-casting, shading, rings), `viewer*.cpp` (state, view, grid, reports), `commands`, `settings`, `png` |
| `core/app/main.cpp` | the command-line tool |
| `core/tests/` | one test program per module; `check.hpp` has `CHECK`, `CHECK_EQUAL`, `testing::rejects` |
| `bindings/python/module.cpp`, `bindings/wasm/module.cpp` | thin: they only convert types |
| `python/rna_structure_renderer/__init__.py` | the Python layer (files, numpy, movies, fetch) |
| `js/index.js` | the JavaScript API: `CanvasViewer` (structures, editing, drawing, events) |
| `js/controls.js` | the mouse and keys of a `CanvasViewer`; the bindings are listed at its top |
| `js/panel.js` | the list of objects and chains |
| `js/element.js` | the `<rna-structure-viewer>` tag: attributes to viewer calls |
| `js/rna_structure_renderer.js` | **built** WebAssembly module, committed so users need no Emscripten |
| `examples/viewer.html` | the demo page |

Build and test (all four must pass before a commit):

```bash
cmake -S . -B build -G Ninja -DRNA_RENDER_BUILD_PYTHON=ON -Dpybind11_DIR=$(python -m pybind11 --cmakedir)
cmake --build build
ctest --test-dir build --output-on-failure
python -m pytest -q
./js/build.sh && (cd js && node --test)
```

`./js/build.sh` needs the Emscripten SDK on `PATH` and rewrites `js/rna_structure_renderer.js`;
rebuild and commit it whenever `core/` or `bindings/wasm/` changes. `pip install .` installs the
Python package; the tests use the in-tree build.

Rules:

- New behaviour goes in the **core** and is reached through `rna_render::Viewer`; the bindings
  stay thin and the three interfaces stay in step (add the method to both `module.cpp` files, the
  Python layer, `js/index.js`, and a test in each language).
- The core has no dependencies and must compile for native, pybind11 and Emscripten.
- A new setting is added in one place: the `visit_fields` list in `core/src/settings.cpp` (it
  serves reading and writing), plus `enum_names` for an enum.
- A new command is a function and a row in `command_table` in `core/src/commands.cpp`, and a line
  in `commands.hpp`.
- An edit that changes what is drawn calls `save_undo_point()` after its arguments are checked
  and before it changes anything.
- When viewer behaviour is undecided, do what PyMOL does.
- Style: C++ `clang-format`, snake_case, trailing return types, Doxygen comments, functions of at
  most four parameters; Python `ruff format` and `ruff check`; update `README.md` and
  `docs/reference.md` in the same change as the API.
- For a memory or crash bug, build with `-fsanitize=address,undefined` and run `ctest`. For a long
  hunt, `RNA_RENDER_STRESS_STEPS=14000 build/core/tests/stress_test core/tests/data` makes 84,000
  random calls; `RNA_RENDER_STRESS_TRACE=1` prints each call, so the last line before a crash is
  the cause. For the browser, `node js/browser-stress.mjs SEED STEPS` drives the demo page
  in headless Chrome with random mouse, key and API input (serve the repository root on port
  8795 first); it deletes its Chrome profile when it ends.
