# rna-structure-renderer

A small, fast, configurable renderer for RNA 3D structures: one C++17 core with no dependencies,
used from the command line, Python and JavaScript (WebAssembly). It draws on the CPU, so the same
settings give the same pixels in a browser, a notebook and a batch job on a cluster with no display.

![adenine riboswitch, default settings](docs/adenine-riboswitch-1y26.png)

| 800 x 600 frame, M2 Ultra | full quality | while moving (`fast`) |
|---|---|---|
| adenine riboswitch (1,608 atoms), native | 6 ms | 2.4 ms |
| 17-nucleotide junction in a browser (WebAssembly, one thread) | 28 ms | 7.5 ms |
| 70S ribosome (293,113 atoms), native | 26 ms | 14 ms |

Reading the ribosome's mmCIF file and finding its bonds takes 0.2 s. Measure your own with
`rna-structure-renderer FILE --benchmark 50`.

To use it in another project, start with [AGENTS.md](AGENTS.md), then
[docs/using-in-another-project.md](docs/using-in-another-project.md) (copy-paste set-up and
recipes for web pages, Python, C++ and the command line) and [docs/reference.md](docs/reference.md)
(every method, command, selection word, setting and JSON shape).

## Use

Command line:

```bash
rna-structure-renderer riboswitch.cif -o riboswitch.png --rotate 0,90,0 --settings my-style.json
rna-structure-renderer riboswitch.cif -c "as sticks; color red, resi 20-30"
```

Python (`pip install .`; needs numpy):

```python
from rna_structure_renderer import Viewer

viewer = Viewer("riboswitch.cif", settings={"width": 1200, "height": 900})
viewer.rotate(y=90)
viewer.save("riboswitch.png")
pixels = viewer.render()            # numpy uint8, height x width x 4
viewer                              # shows the image in a notebook

viewer = Viewer.fetch("1y26")       # by PDB ID, from RCSB (cached in ~/.cache)
viewer.run("select pocket, byres polymer within 5 of organic; show sticks, pocket")
viewer.save_movie("spin.gif", image_count=36, turn=10)   # .gif/.apng/.webp need Pillow

name = viewer.add("docked.pdb")     # a second structure; its name selects it
viewer.shift_object(name, right=12.0)
viewer.color("orange", f"{name} and not backbone")
viewer.disable("1y26 and solvent")  # hidden until enable()
```

In a web page, one tag (`examples/element.html`):

```html
<script type="module" src="js/element.js"></script>
<rna-structure-viewer pdb-id="1y26" panel style="height: 480px"></rna-structure-viewer>
```

JavaScript, for full control (`./js/build.sh` rebuilds `js/rna_structure_renderer.js`):

```js
import { createViewer } from "./js/index.js";
import { createPanel } from "./js/panel.js";
const viewer = await createViewer(document.querySelector("canvas"), { autoResize: true });
createPanel(viewer, document.querySelector("#objects"));   // list with hide, color, zoom, delete
viewer.loadStructure(await (await fetch("riboswitch.cif")).text(), "riboswitch");
viewer.setSettings({ styles: [{ select: "nucleic", representation: "cartoon" }] });
await viewer.fetch("2koc", { add: true });     // a second structure, by PDB ID from RCSB
viewer.run("as sticks, 2koc and not hydro; set stick_radius, 0.35, 2koc");
viewer.setVisible("riboswitch and solvent", false);
viewer.on("hover", (info) => console.log(info?.label));
viewer.play(12);                               // 20 NMR models = 20 frames
```

Drag turns the view, right-drag or ctrl-drag slides it, shift-drag selects a box, the wheel
zooms, a double click resets. Resting the
pointer on something rings it and names it; a click selects it. With Alt held (or
`viewer.mouseMode = "move"`) the same drags turn and slide the structure under the pointer instead
of the view. `examples/viewer.html` is a working page with the object list, a PDB ID box, a
command line, movie controls and the settings editable beside the canvas.

## Selecting and editing

![binding pocket of the adenine riboswitch, edited with commands](docs/adenine-riboswitch-binding-pocket.png)

Selections are written in PyMOL's language, with its short forms, operator order and macros:

```text
chain A and resi 10-20+35        name C1'+N9        resn G+A        elem MG        A/12/P
polymer  nucleic  protein  solvent  organic  inorganic  metals  hydro
backbone (phosphate + sugar)   sidechain (the base)   phosphate   sugar   base
not X    X and Y    X or Y    byres X    bychain X    neighbor X    bound_to X
X around 5    X expand 5    X within 5 of Y    X beyond 5 of Y
```

`viewer.run(text)` takes PyMOL-style commands, one per line or separated by `;`. The image above
is `orient; select pocket, byres polymer within 5 of organic; show sticks, pocket or organic;
color orange, organic; set stick_radius, 0.5, organic; deselect; zoom pocket`.

| command | does |
|---|---|
| `select NAME, SEL` · `deselect` · `delete NAME` · `count_atoms SEL` | named selections (default name `sele`), usable in later selections |
| `show REP, SEL` · `hide REP, SEL` · `as REP, SEL` | representations per atom: `cartoon`, `sticks`, `spheres`, `ball_and_stick` |
| `color COLOR, SEL` | a color (`red`, `#3050f8`) or a scheme (`element`, `nucleotide`, `chain`, `position`, `value`) |
| `set OPTION, VALUE, SEL` | every size, for just those atoms: `stick_radius`, `sphere_scale`, `ball_scale`, `tube_radius`, `tube_smoothness`, `base_radius`, `base_style`, `nucleic_trace_atom`. Without a selection, any setting: `set outline.width_pixels, 3` |
| `bg_color COLOR` · `remove SEL` | background; delete atoms from the structure |
| `disable SEL` · `enable SEL` | stop drawing atoms, and draw them again exactly as they looked |
| `delete OBJECT` · `translate [X, Y, Z], OBJECT` · `rotate AXIS, DEGREES, OBJECT` | remove a structure; move one along the screen's axes; turn one about its own center |
| `undo` · `redo` | take back the last edit, up to 30 steps (edits, not view changes) |
| `set layout, grid` · `set layout, overlay` | a cell per structure, or all in one view |
| `zoom SEL` · `center SEL` · `orient SEL` · `turn AXIS, DEGREES` · `reset` | the view |
| `frame NUMBER` | show a movie frame (from 1) |

## Several structures, and the pointer

![two structures, one selection ringed in magenta, the residues under the pointer in blue](docs/two-structures-selection-and-hover.png)

Every file loaded is an **object** with a name, and the name is a selection of its atoms:
`color red, 1y26 and chain A`, `object 1y26+junction`, `/1y26//A/20-30`. Add one with
`viewer.add(file)` / `viewer.addStructure(text, name)`; each can be hidden, colored, deleted and
moved as a rigid body on its own (`shift_object`, `turn_object`, `object_placement` as a 3 x 4
`[rotation | shift]` in Python; `moveObject`, `turnObject`, `objectPlacement` in JavaScript).
`viewer.summary` lists objects, their chains with sequences, and the named selections, each row
with a `select` string for exactly its atoms. `js/panel.js` draws that list with one-click hide,
color, zoom and delete; resting the pointer on a row rings its atoms in the image.

What is selected gets a ring and a tint (`selection_highlight` in the settings: `color`,
`strength`, `halo_pixels`); what the pointer rests on gets a second one (`hover_highlight`). A
click works as in PyMOL: it toggles what is under the cursor in `sele`, and a click on the
background clears the highlight. The `pick_level` setting says what the pointer takes hold of:
`atom`, `residue` (the default), `chain` or `object`. From code: `viewer.click(column, row)`,
`viewer.hover(column, row)`, and `pick_info` / `pickAt` for the object, chain, residue, atom and
position under a pixel.

**Box selection:** a shift-drag draws a box and adds everything drawn inside it to `sele`
(`select_box` / `selectBox` from code), widened by `pick_level` like a click.

**Undo:** every edit (adding or deleting a structure, removing atoms, show, hide, color, sizes,
settings, moving a structure) is a step `undo` takes back and `redo` restores: Cmd/Ctrl+Z and
Shift+Cmd/Ctrl+Z in a page, `viewer.undo()` from code. Moving the view is not an edit.

**Grid:** `set layout, grid` (the G key in a page, `viewer.setLayout("grid")`) draws every
structure in its own cell, fitted to it, with its name; all cells turn and zoom together, and
hovering, clicking and box selection work in each. `grid_cells` / `gridCells()` gives the cells'
rectangles. Shapes an application added are not drawn in the grid.

An application can add its own **shapes** to the scene, in named groups it replaces as a whole:

```js
viewer.setShapes("frames", {
  spheres: [{ center: [0, 0, 0], radius: 1.2, color: "#f5a623", tag: 7 }],
  cylinders: [{ start: [0, 0, 0], end: [8, 0, 0], radius: 0.3, color: "red" }],
  cones: [{ base: [8, 0, 0], tip: [10, 0, 0], radius: 0.7, color: "red" }],
});
viewer.on("click", (label, info) => info.kind === "shape" && console.log(info.group, info.tag));
const { x, y } = viewer.project([10, 0, 0]);   // CSS pixels, for a label laid over the canvas
```

Shapes are lit, outlined and depth-sorted with the atoms, and a `tag` makes one pickable.

In a page the viewer draws at most once per painted frame however many calls are made and follows
the canvas's size with `autoResize`. Turning and hovering keep full quality whenever a full frame
takes under 34 ms; only above that are moving frames drawn with less antialiasing, and smaller
only if that is still too slow. The full-quality frame returns 120 ms after movement stops.
Events: `change`, `click`, `hover`, `move`, `frame` through `viewer.on(type, handler)`.

## Movies

Every model of a file is a frame (an NMR ensemble, a trajectory written as models);
`add_frames` appends the models of further files with the same atoms. Python: `viewer.frame = 3`,
`viewer.frame_count`, `viewer.save_movie(path, image_count, turn)` for an animated file or a
folder of numbered PNGs. JavaScript: `viewer.setFrame(n)`, `viewer.play(framesPerSecond)`,
`viewer.stop()`, `viewer.on("frame", handler)`. Frames belong to an object; one with fewer frames
holds its last. The view, selections and edits stay as they are between frames.

## Settings

One JSON document configures all three interfaces. Leave a key out to keep its default; an unknown
key is an error that lists the valid ones. Print every option with its default:

```bash
rna-structure-renderer --print-default-settings
```

The part that matters most is `styles`: an ordered list of rules, each choosing atoms and how to
draw and color them. Every rule adds to the picture.

```json
{
  "background": "#ffffff00",
  "outline": {"width_pixels": 2},
  "styles": [
    {"select": "nucleic", "representation": "cartoon", "color_scheme": "value", "base_style": "ladder"},
    {"select": "residue 20-24 and not element H", "representation": "ball_and_stick", "color_scheme": "element"},
    {"select": "element MG", "representation": "spheres", "color_scheme": "uniform", "color": "#2e8b57"}
  ]
}
```

| key | choices |
|---|---|
| `select` | a selection, see [Selecting and editing](#selecting-and-editing) |
| `representation` | `cartoon`, `spheres`, `sticks`, `ball_and_stick` |
| `color_scheme` | `nucleotide`, `element`, `chain`, `position` (5' to 3' gradient), `value`, `uniform` |
| `base_style` (cartoon) | `slab`, `ladder`, `none` |

`value` colors each residue by a number you supply, for example a DMS reactivity:
`viewer.set_residue_values(reactivities)` (one per residue, NaN for no data), mapped through
`palette.value_gradient` between `palette.value_min` and `palette.value_max`.

The rest of the document sets image size, `supersample` (antialiasing), `projection`, `lighting`,
`outline`, `ambient_occlusion`, `fog` and the `palette` each color scheme draws from.

## How it works

`core/` is the whole renderer; the bindings only convert types.

1. `structure` reads PDB or mmCIF (every model a frame, first alternate location), finds bonds by
   distance, and holds each file as an object with its own placement.
2. `display` keeps, per atom, what is drawn and how; `scene` turns that into spheres, cylinders
   and triangles, each remembering its atom.
3. `renderer` ray-casts each shape exactly per pixel into a depth buffer (no meshes), then computes
   lighting, ambient occlusion, fog, outlines and the rings around marked atoms once per pixel from
   that buffer. Native builds split every pass across up to 8 threads.
4. `viewer` holds the structures, settings, selections and camera, and rebuilds the scene only when
   it must: selecting and hovering change marks, not shapes.

## Build and test

```bash
cmake -S . -B build -G Ninja -DRNA_RENDER_BUILD_PYTHON=ON -Dpybind11_DIR=$(python -m pybind11 --cmakedir)
cmake --build build
ctest --test-dir build --output-on-failure   # C++ core
python -m pytest                             # Python layer
./js/build.sh && (cd js && node --test)      # WebAssembly + JavaScript layer
```

## Limits

- PNG files are written uncompressed (about 4 bytes per pixel) so the core needs no zlib.
- Perspective is applied per shape, which is exact enough for narrow fields of view but not for a
  wide-angle camera inside a structure.
- Editing changes what is drawn, moves objects and deletes atoms; it cannot yet write the result
  back to a file, mutate residues or build new ones.
- The browser build runs on one thread: a frame costs about 30 ms at 800 x 600. On canvases too
  large for that, moving frames lose antialiasing or size until movement stops.
- Loading by PDB ID is done by Python and JavaScript (the C++ core and the command line have no
  networking); bonds between frames are those of the first frame.
- No surfaces, labels, or hydrogen-bond or base-pair annotations yet. Protein helices and
  strands are found from the backbone's shape, not read from the file's records.
