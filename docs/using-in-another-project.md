# Using rna-structure-renderer in another project

Four ways in: a web page, Python, C++, the command line. All share one model (objects,
selections, commands, one JSON settings document), described in [AGENTS.md](../AGENTS.md); every
name used here is listed in [reference.md](reference.md).

## In a web page

### Get the files

Five small files, no build step, no network at run time (the WebAssembly is embedded in the last):

```bash
mkdir -p vendor/rna-structure-renderer
cp ~/local/code/cpp/rna-structure-renderer/js/{index,controls,panel,element,rna_structure_renderer}.js vendor/rna-structure-renderer/
git -C ~/local/code/cpp/rna-structure-renderer rev-parse --short HEAD > vendor/rna-structure-renderer/SOURCE_COMMIT
```

| file | holds | needed |
|---|---|---|
| `index.js` | `createViewer`, the `CanvasViewer` class: the whole API | always |
| `controls.js` | the mouse and keys | always (index.js imports it) |
| `rna_structure_renderer.js` | the C++ core as WebAssembly | always |
| `panel.js` | the list of objects and chains | for `createPanel` or the tag |
| `element.js` | the `<rna-structure-viewer>` tag | for the tag |

The files are ES modules: serve the page over http(s), not `file://`.

### The smallest page: one tag

```html
<script type="module" src="vendor/rna-structure-renderer/element.js"></script>
<rna-structure-viewer src="riboswitch.cif" style="height: 480px"></rna-structure-viewer>
```

Everything else is attributes, all optional:

```html
<rna-structure-viewer panel layout="grid"
  src="model-1.pdb model-2.pdb" pdb-id="1y26"
  settings='{"background": "#00000000"}'
  commands="disable solvent; as cartoon; color position"
  style="height: 480px"></rna-structure-viewer>
```

`src` and `pdb-id` take several, separated by spaces; each becomes an object named after its file
or ID. `panel` shows the object list; `layout="grid"` gives each structure a cell. Changing an
attribute later applies it. For anything the attributes do not cover, take the viewer and use the
full API:

```js
const viewer = await document.querySelector("rna-structure-viewer").ready;
viewer.on("click", (label, info) => console.log(info));
```

[examples/element.html](../examples/element.html) is this, working.

### From a script, on your own canvas

```html
<canvas id="view" style="width: 100%; height: 480px"></canvas>
<script type="module">
  import { createViewer } from "./vendor/rna-structure-renderer/index.js";

  const viewer = await createViewer(document.getElementById("view"), { autoResize: true });
  viewer.loadStructure(await (await fetch("riboswitch.cif")).text(), "riboswitch");
</script>
```

That gives turning (drag), sliding (right-drag or ctrl-drag), zooming (wheel), a tooltip and ring
on what the pointer rests on, click to select, shift-drag box selection, Cmd/Ctrl+Z undo, and G
for the grid. With `autoResize` the canvas **must** be sized by CSS as above.

### Recipes

Style it. `setSettings` replaces the whole document (keys left out go back to their defaults)
and resets command edits, so call it once, first; change one setting later with `set`:

```js
viewer.setSettings({ background: "#00000000", outline: { width_pixels: 2 } });
viewer.run("as cartoon, nucleic; show sticks, resi 20-24; color orange, organic");
```

Several structures, each an object:

```js
const name = viewer.addStructure(pdbText, "docked");     // use the returned name
await viewer.fetch("2koc", { add: true });               // from RCSB by ID
viewer.setVisible(`${name} and solvent`, false);         // hide, keeping the look
viewer.color("#f5a623", `${name} and chain B`);
viewer.deleteNamed("2koc");                              // remove the whole object
viewer.setLayout("grid");                                // a cell per object
```

The ready-made list of objects and chains (hide, color, zoom, delete per row):

```js
import { createPanel } from "./vendor/rna-structure-renderer/panel.js";
createPanel(viewer, document.getElementById("objects"));
```

React to the user:

```js
viewer.on("click", (label, info) => {                    // info: see pickAt in the reference
  if (info.kind === "atom") console.log(info.object, info.chain, info.residue_number);
  if (info.kind === "shape") console.log(info.group, info.tag);
});
viewer.on("hover", (info) => { /* null when off everything */ });
viewer.on("change", () => console.log(viewer.summary().selections));
viewer.on("move", (objectName) => save(viewer.objectPlacement(objectName)));
```

Color by data (one number per residue, in file order; `NaN` for no data):

```js
viewer.setResidueValues(reactivities);
viewer.run("color value");
viewer.run("set palette.value_min, 0; set palette.value_max, 1");
```

Move a structure as a rigid body; the 12 numbers are three rows of `[rotation | shift]`, so
`position = rotation * (position in the file) + shift`:

```js
viewer.saveUndoPoint();                                  // makes the move one undo step
viewer.setObjectPlacement("docked", [1,0,0,12.5,  0,1,0,0,  0,0,1,-3]);
```

Your own markers, axes and paths, drawn and depth-sorted with the atoms:

```js
viewer.setShapes("axes", {                               // replaces the group "axes" as a whole
  cylinders: [{ start: [0,0,0], end: [10,0,0], radius: 0.3, color: "red", tag: 1 }],
  cones: [{ base: [10,0,0], tip: [12,0,0], radius: 0.7, color: "red", tag: 1 }],
  spheres: [{ center: [0,0,0], radius: 0.8, color: "#888888" }],
});
viewer.setShapes("axes", {});                            // removes it
```

A label over a 3D point (HTML laid over the canvas):

```js
const at = viewer.project([10, 0, 0]);                   // {x, y} CSS pixels from the canvas corner
label.style.transform = `translate(${at.x}px, ${at.y}px)`;
viewer.on("change", reposition);                         // and after rotate/zoom calls you make
```

A movie (every model of a file is a frame):

```js
viewer.play(12);  viewer.stop();  viewer.setFrame(3);  viewer.on("frame", (n) => {});
```

Clean up: `viewer.delete()` frees the C++ memory and detaches the listeners.

### In Node, a worker or a test

```js
import { createViewer } from "./vendor/rna-structure-renderer/index.js";
const viewer = await createViewer(null);                 // no canvas
viewer.loadStructure(text);
viewer.setSettings({ width: 800, height: 600 });
const { width, height, rgba } = viewer.render();         // Uint8ClampedArray, 4 bytes per pixel
```

## In Python

```bash
pip install ~/local/code/cpp/rna-structure-renderer
# or: pip install git+https://github.com/YesselmanLab/rna-structure-renderer
```

It compiles the C++ core (needs a C++17 compiler and CMake; pip fetches the rest). numpy is the
only run-time dependency; animated movie files also need Pillow.

```python
from rna_structure_renderer import Viewer, default_settings

viewer = Viewer("riboswitch.cif", settings={"width": 1200, "height": 900})
viewer.run("orient; as cartoon; show sticks, organic")
viewer.save("riboswitch.png")                 # PNG file
pixels = viewer.render()                      # numpy uint8, height x width x 4 (RGBA)
viewer                                        # in a notebook, shows the image

viewer = Viewer.fetch("1y26")                 # from RCSB, cached in ~/.cache/rna_structure_renderer
name = viewer.add("docked.pdb")               # a second object; use the returned name
viewer.shift_object(name, right=12.0)         # angstroms along the screen's axes
viewer.set_residue_values(reactivities)       # one per residue, NaN for none
viewer.run("color value, nucleic")
viewer.save_movie("spin.gif", image_count=36, turn=10)

figure_axes.imshow(viewer.render())           # into a matplotlib figure
```

A batch of figures with one look:

```python
look = {"width": 900, "height": 700, "background": "#00000000", "outline": {"width_pixels": 2}}
for path in sorted(Path("models").glob("*.pdb")):
    viewer = Viewer(path, settings=look)
    viewer.run("orient")
    viewer.save(path.with_suffix(".png"))
```

Runs headless on a cluster node: there is no display or GPU to set up.

## In C++

```cmake
set(RNA_RENDER_BUILD_TESTS OFF)
add_subdirectory(third_party/rna-structure-renderer)      # or FetchContent
target_link_libraries(my_program PRIVATE rna_render_core) # C++17; only needs threads
```

```cpp
#include <fstream>
#include <iterator>
#include <string>

#include "rna_render/png.hpp"
#include "rna_render/viewer.hpp"

int main() {
    std::ifstream file("riboswitch.cif");
    const std::string text((std::istreambuf_iterator<char>(file)), {});

    rna_render::Viewer viewer;
    viewer.load_structure(text, "riboswitch");
    viewer.set_settings_json(R"({"width": 1200, "height": 900})");
    viewer.run("orient; as cartoon; show sticks, organic");
    const rna_render::Image& image = viewer.render();     // RGBA, row by row from the top

    const std::vector<std::uint8_t> png = rna_render::encode_png(image);
    std::ofstream("riboswitch.png", std::ios::binary)
        .write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
}
```

`viewer.hpp` documents every method. Errors are `std::invalid_argument` with a readable message.

## From the command line

```bash
rna-structure-renderer riboswitch.cif -o riboswitch.png --rotate 0,90,0 --settings look.json
rna-structure-renderer riboswitch.cif -c "as sticks; color red, resi 20-30"
rna-structure-renderer --print-default-settings > look.json   # every option, to edit
rna-structure-renderer riboswitch.cif --benchmark 50          # frame times on this machine
```

The binary is `build/core/rna-structure-renderer` after the CMake build.

## When something is missing

Check the "Not built" list in [AGENTS.md](../AGENTS.md). Then add it to the core (with a test in
C++, Python and JavaScript) rather than working around it in the consuming project: every project
that uses the viewer gets the feature, and the three interfaces stay the same.
