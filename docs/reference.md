# Reference

Everything callable, in one place. Shared ideas (objects, selections, display, settings, pixels,
errors) are explained in [AGENTS.md](../AGENTS.md); worked examples are in
[using-in-another-project.md](using-in-another-project.md).

Contents: [Selections](#selections) · [Commands](#commands) · [Settings](#settings) ·
[JSON shapes](#json-shapes) · [JavaScript](#javascript) · [Python](#python) · [C++](#c) ·
[Command line](#command-line) · [Mouse and keys](#mouse-and-keys)

## Selections

PyMOL's selection language. Short forms in brackets.

| words | select |
|---|---|
| `all`, `none` | everything, nothing |
| `chain A+B` [`c.`] | chain ids; `chain ''` is the empty id |
| `resi 5+10-20` [`i.`] | residue numbers and inclusive ranges |
| `resn G+MG` [`r.`] | residue names |
| `name P+C4'+O*` [`n.`] | atom names; a trailing `*` matches any ending |
| `elem P+MG` [`e.`] | element symbols |
| `index 1-100` | atoms by position in the file, from 1 |
| `object 1y26` [`model`, `m.`], or just `1y26` | everything loaded under that object name |
| `A/10/P` | macro chain/resi/name; an empty field means any |
| `/1y26//A/10/P` | macro from the left: /object/segment/chain/resi/name |
| `polymer` [`pol.`], `nucleic`, `protein` | polymer classes |
| `solvent` [`sol.`], `organic` [`org.`], `inorganic` [`ino.`], `metals`, `hetatm` | water, ligands, ions; `hetatm` = everything that is not polymer |
| `hydro` [`h.`] | hydrogens |
| `backbone` [`bb.`], `sidechain` [`sc.`], `phosphate`, `sugar`, `base` | for a nucleotide, backbone = phosphate + sugar and sidechain = base |
| `NAME` | a named selection (made with `select`), else an object of that name |

Operators, tightest first (PyMOL's order):

| operator | meaning |
|---|---|
| `not X` [`!`] | |
| `X and Y` [`&`] | |
| `bound_to X` [`bto.`] | X plus the atoms bonded to it |
| `X or Y` [`\|`] | |
| `X around 5` [`a.`] | atoms within 5 Å of X, without X |
| `X expand 5` [`x.`] | X plus the atoms within 5 Å |
| `X within 5 of Y` [`w.`] | atoms of X within 5 Å of Y |
| `X beyond 5 of Y` [`be.`] | atoms of X farther than 5 Å from all of Y |
| `byres X` [`br.`], `bychain X` [`bc.`] | whole residues, whole chains |
| `neighbor X` [`nbr.`] | atoms bonded to X, without X |

Lists take `+`, a comma or a space; parentheses group. `byres name P and chain A around 5` means
`byres((name P and chain A) around 5)`. Useful ones: `byres polymer within 5 of organic` (a
binding pocket), `nucleic and not backbone` (bases), `1y26 and chain A and resi 20-30`.

## Commands

`viewer.run(text)`: one command per line or separated by `;`; arguments separated by commas; a
line starting with `#` is a comment; a selection left out means `all`. `run` returns what the
commands reported, one line each.

| command | does |
|---|---|
| `select NAME, SEL` · `select SEL` | save and highlight a selection (default name `sele`) |
| `deselect` | remove the highlight (the named selection stays) |
| `delete NAME` | forget a named selection, or remove the object of that name |
| `count_atoms [SEL]` | report the number of atoms |
| `show REP[, SEL]` · `hide [REP[, SEL]]` · `as REP[, SEL]` | REP is `cartoon`, `sticks`, `spheres` or `ball_and_stick`; `hide` also takes `everything`; `as` hides the others |
| `color COLOR[, SEL]` | a name, `#rrggbb` / `#rrggbbaa`, or a scheme: `element`, `nucleotide`, `chain`, `position` (5' to 3'), `value` |
| `set OPTION, VALUE, SEL` | a size for those atoms: `stick_radius`, `sphere_scale`, `ball_scale`, `tube_radius`, `tube_smoothness`, `base_radius`, `base_style` (`slab`, `ladder`, `none`), `nucleic_trace_atom` |
| `set KEY, VALUE` | any setting, nested with dots: `set outline.width_pixels, 3`, `set fog, 0`, `set pick_level, chain`, `set layout, grid` |
| `bg_color COLOR` | the background |
| `remove SEL` | delete atoms |
| `disable [SEL]` · `enable [SEL]` | stop drawing atoms; draw them again as they looked |
| `translate [X, Y, Z], OBJECT` | move an object, in Å to the right, up and toward the viewer |
| `rotate AXIS, DEGREES, OBJECT` | turn an object about its own center; AXIS is the screen's `x`, `y` or `z` |
| `undo` · `redo` | take back the last edit; restore it (30 steps; not view changes) |
| `zoom [SEL]` · `center [SEL]` · `orient [SEL]` | fit; center; longest dimension left to right, then fit |
| `turn AXIS, DEGREES` · `reset` | turn the view; the starting view |
| `frame NUMBER` | show a movie frame, counted from 1 |

Color names (PyMOL's values): red, green, blue, yellow, orange, cyan, magenta, white, black, gray,
grey, salmon, pink, purple, brown, teal, lime, wheat, slate, forest, firebrick, marine, hotpink,
violet, olive, skyblue, lightblue.

## Settings

One JSON document. Give any subset; an unknown key is an error listing the valid ones. Print all
defaults with `rna-structure-renderer --print-default-settings`, `default_settings()` (Python) or
`await defaultSettings()` (JavaScript).

| key | default | meaning |
|---|---|---|
| `width`, `height` | 1200, 900 | image size in pixels (1 to 16384); on a canvas, overwritten by the canvas's size |
| `background` | `"#ffffff"` | `"#00000000"` is transparent |
| `supersample` | 2 | samples per pixel side; antialiasing |
| `projection` | `"perspective"` | or `"orthographic"` |
| `field_of_view_degrees` | 20 | |
| `fog` | 0.25 | 0 = none; fades what is far away |
| `lighting` | `{direction: [-0.3, 0.4, 1], ambient: 0.45, diffuse: 0.6, specular: 0.15, shininess: 40}` | |
| `outline` | `{width_pixels: 1.5, color: "#000000", depth_step: 1.5}` | `width_pixels: 0` = none |
| `ambient_occlusion` | `{strength: 0.5, radius: 5}` | `strength: 0` = none |
| `selection_highlight` | `{color: "#ff00ff", strength: 0.3, halo_pixels: 3}` | ring and tint on what is selected |
| `hover_highlight` | `{color: "#00aaff", strength: 0.25, halo_pixels: 2.5}` | ring and tint under the pointer |
| `pick_level` | `"residue"` | what a click, hover or box takes: `atom`, `residue`, `chain`, `object` |
| `layout` | `"overlay"` | or `"grid"`: a cell per object |
| `palette` | | `element` (symbol to color), `element_default`, `nucleotide` (A, C, G, U), `nucleotide_default`, `chain` (list), `position_gradient`, `value_gradient`, `value_min`, `value_max`, `value_missing` |
| `styles` | cartoon for `nucleic` and `protein`, ball and stick for `other` | ordered list of rules; each adds what it draws |

A style rule:

| key | default | choices |
|---|---|---|
| `select` | | a selection |
| `representation` | `"cartoon"` | `cartoon`, `sticks`, `spheres`, `ball_and_stick` |
| `color_scheme` | | `nucleotide`, `element`, `chain`, `position`, `value`, `uniform` |
| `color` | `"#808080"` | used by `uniform` |
| `sphere_scale` | 1 | spheres: fraction of the van der Waals radius |
| `ball_scale` | 0.25 | ball and stick: the same, for the balls |
| `stick_radius` | 0.2 | Å |
| `tube_radius`, `tube_smoothness` | 0.7, 6 | cartoon backbone |
| `base_style`, `base_radius` | `"slab"`, 0.3 | cartoon bases: `slab`, `ladder`, `none` |
| `nucleic_trace_atom` | `"P"` | the atom the backbone tube follows |
| `ribbon_width` | 2.8 | Å; protein cartoon: width of helices and strands (strands end in an arrow, loops are a thin tube); 0 draws a plain tube |
| `transparency` | 0 | 0 solid to 1 invisible; `set transparency, 0.6, ghost` makes one object see-through |

Helices and strands are found from the shape of the alpha-carbon trace, so they need no HELIX or
SHEET records and work on backbone-only models. Of several see-through things in front of each
other only the nearest is drawn; they get no outline, and a click still picks them.

A flat figure style: `{"lighting": {"ambient": 1, "diffuse": 0, "specular": 0}, "fog": 0,
"ambient_occlusion": {"strength": 0}, "outline": {"width_pixels": 2}}`.

### Limits

Every number is checked when it is set, and a value outside its range is refused with a message
that names the setting; the viewer keeps what it had.

| what | range |
|---|---|
| `width`, `height` | 1 to 16384 |
| `supersample` | 1 to 4 |
| width x height x supersample² | at most 8192 x 8192 |
| `field_of_view_degrees` | 1 to 120 |
| `fog`, highlight `strength` | 0 to 1 |
| outline and halo widths | 0 to 16 pixels |
| sizes of a style (`stick_radius`, `ball_scale` ...) | 0 to 100 |
| `tube_smoothness` | 1 to 32 |
| coordinates, in files and in shapes | within 1e6 of the origin |
| angles, distances and pixels of a turn, slide or move | finite, within 1e6 |
| nesting of a selection (`(`, `not`, `byres` ...) | 200; a list joined by `or` or `and` may be any length |
| nesting of a JSON document | 32 |

`nan` and `inf` are never numbers. Text read from a file comes back in reports as ASCII: a byte
past ASCII is `?`. An object name keeps letters, digits, `_`, `.` and `-`; anything else is `_`.

### Memory

Drawing keeps about 40 bytes per sample between frames: 170 MB at 1200 x 900 with supersample 2.
In a browser the viewer frees it by itself after 3 seconds without a frame, so a page can hold
dozens of viewers as long as they are not all drawing at once. In Python and C++ call
`release_buffers()` on a viewer that is kept but not drawn; the next `render()` takes the memory
again.

## JSON shapes

**Summary** (`summary()` / `summary` / `summary_json()`):

```json
{"atoms": 539, "frame": 0, "frame_count": 1, "selections": {"sele": 31},
 "objects": [{"name": "junction", "atoms": 539, "hidden_atoms": 0, "frames": 1,
   "select": "object junction",
   "chains": [{"chain": "", "kind": "nucleic", "residues": 17, "atoms": 539, "hidden_atoms": 0,
     "sequence": "GGGAAAUCCGGACACCC", "residue_names": [],
     "select": "object junction and chain '' and nucleic"}]}]}
```

`kind` is `nucleic`, `protein`, `water` or `other`; `residue_names` lists the names for `other`
rows (`["MG", "ADE"]`); each `select` selects exactly that row.

**Pick info** (`pickAt` / `pick_info` / `pick_json`), one of:

```json
{"kind": "none"}
{"kind": "shape", "group": "axes", "tag": 7}
{"kind": "atom", "atom": 315, "label": "junction//G`11/P", "object": "junction", "chain": "",
 "residue_name": "G", "residue_number": 11, "residue_index": 10, "atom_name": "P",
 "element": "P", "position": [6.339, -6.932, 2.873]}
```

`atom` and `residue_index` count from 0; the label is `object/chain/resn` + backtick + `resi/name`.

**Shapes** (`setShapes` / `set_shapes`): points are `[x, y, z]` in Å; every entry takes a `color`
and an optional integer `tag` (which makes it pickable). A color with alpha, `"#rrggbbaa"`, makes
a shape see-through. A ring is a torus about `axis`; `degrees` below 360 with `from` (a direction
from the center) makes it an arc.

```json
{"spheres": [{"center": [0, 0, 0], "radius": 1.2, "color": "#f5a623", "tag": 7}],
 "cylinders": [{"start": [0, 0, 0], "end": [8, 0, 0], "radius": 0.3, "color": "red"}],
 "cones": [{"base": [8, 0, 0], "tip": [10, 0, 0], "radius": 0.7, "color": "red"}],
 "triangles": [{"a": [0, 0, 0], "b": [1, 0, 0], "c": [0, 1, 0], "color": "blue"}],
 "rings": [{"center": [0, 0, 0], "axis": [0, 0, 1], "radius": 12, "thickness": 0.3,
            "color": "#ff880080", "degrees": 90, "from": [1, 0, 0]}]}
```

**Placement**: 12 numbers, three rows of `[rotation | shift]`:
`position = rotation * (position in the file) + shift`. Identity is `[1,0,0,0, 0,1,0,0, 0,0,1,0]`.

**View**: 13 numbers: the 3 x 3 rotation (rows), the centered point, the view radius in Å.

**Grid cells**: `[{"name": "junction", "left": 0, "top": 0, "width": 600, "height": 900}, ...]` in
image pixels; `[]` in the overlay layout.

## JavaScript

`import { createViewer, CanvasViewer, load, defaultSettings, rcsbUrl, objectNameOf } from "./index.js"`

| function | |
|---|---|
| `await createViewer(canvas = null, options)` | a `CanvasViewer`; options `{autoResize = false, maxPixelRatio = 2, tooltip = true, controls = true}` (`controls: false` attaches no mouse or keys, for an application with its own); `null` canvas renders off-screen |
| `await defaultSettings()` | every setting with its default |
| `rcsbUrl(pdbId)` · `objectNameOf(fileName)` | the RCSB mmCIF URL; `"models/1y26.cif"` gives `"1y26"` |
| `createPanel(viewer, container)` from `./panel.js` | the object list; returns `{refresh, remove}`; CSS variable `--rsr-accent` sets its color |

The tag, after `<script type="module" src="element.js">`:
`<rna-structure-viewer src pdb-id settings commands layout panel>`.

| attribute | |
|---|---|
| `src` | URLs of PDB or mmCIF files, separated by spaces; each an object named after its file |
| `pdb-id` | PDB IDs fetched from RCSB, separated by spaces |
| `settings` | JSON settings |
| `commands` | commands run after loading |
| `layout` | `overlay` or `grid` |
| `panel` | present = show the object list |

`element.viewer` is the `CanvasViewer` (null until loaded); `await element.ready` gives it; the
element fires `ready` after each load and `error` (message in `event.detail`) when one fails. It
is a block 400 px high unless styled.

`CanvasViewer` methods. Those that change something redraw the canvas themselves.

| structures | |
|---|---|
| `loadStructure(text, name = "structure")` | replace everything; returns the name given |
| `addStructure(text, name = "structure")` | add an object; returns the name given |
| `await fetch(pdbId, {add = false})` | from RCSB; returns the name |
| `summary()` | see [JSON shapes](#json-shapes) |
| `deleteNamed(name)` | remove an object, or forget a named selection |
| `addFrames(text, objectName = "")` | more models of the same atoms, as frames |

| editing | |
|---|---|
| `run(commands)` | [commands](#commands); returns their report |
| `select(selection, name = "sele")` · `deselect()` · `countAtoms(selection)` | returns atom counts |
| `selectBox(left, top, right, bottom)` | add what is drawn in the rectangle to `sele`; returns its size |
| `setVisible(selection, isVisible)` | hide or show without changing the look |
| `color(color, selection = "all")` | a color or a scheme |
| `colorResidues(colors, selection = "all")` | one color per residue of the selection, in order; `""` skips one; one step, one redraw |
| `remove(selection)` | delete atoms; returns how many |
| `setResidueValues(values)` | numbers for the `value` scheme |
| `setShapes(group, shapes)` | replace a group of extra shapes; `{}` removes it |
| `undo()` · `redo()` · `saveUndoPoint()` | booleans from the first two |
| `setSettings(settings)` · `getSettings()` | replaces the whole document |
| `setLayout("grid" \| "overlay")` · `layout` · `gridCells()` | |

| objects in space | |
|---|---|
| `objectPlacement(name)` · `setObjectPlacement(name, numbers)` | 12 numbers |
| `moveObject(name, right, down)` | slide, in image pixels |
| `turnObject(name, x, y)` | degrees about the screen's axes, about its own center |

| pointer | |
|---|---|
| `pickAt(column, row)` | pick info |
| `click(column, row)` | act as a click; returns the atom's label or `""` |
| `hoverAtoms(selection)` · `clearHover()` | mark atoms as hovered |
| `project([x, y, z])` | `{column, row, depth, x, y}`; `x`, `y` are CSS pixels |
| `unproject(column, row, depth)` | `[x, y, z]`: the scene point at an image point; take `depth` from `project()` of what is dragged |
| `drawMoving()` · `settle()` | for your own drag handlers: a fast frame now and a full one shortly after; a full frame now |
| `mouseMode` | `"view"` or `"move"` (drags move the object under the pointer) |

| view and frames | |
|---|---|
| `rotate(x, y, z = 0)` · `zoom(factor)` · `pan(right, down)` · `resetView()` · `zoomTo(selection = "all")` | degrees; factor > 1 magnifies; pixels |
| `getView()` · `setView(view)` | 13 numbers |
| `frameCount` · `frame` · `setFrame(n)` · `play(framesPerSecond = 12)` · `stop()` · `isPlaying` | frames count from 0 |
| `resize(width, height)` | image (and canvas) size |
| `render(quality = "full")` | `{width, height, rgba}`, without a canvas |
| `draw(quality = "full")` | ask for a redraw (rarely needed) |
| `delete()` | free the viewer |

Events, `viewer.on(type, handler)` returns a function that stops it:

| type | handler receives |
|---|---|
| `change` | nothing: what is loaded, shown or selected changed |
| `click` | `(label, info)`: label is `""` off atoms; info is pick info |
| `hover` | `(info)`, or `null` off everything |
| `move` | `(objectName)`: the mouse moved an object |
| `frame` | `(frameNumber)` |

## Python

`from rna_structure_renderer import Viewer, default_settings`

| constructing | |
|---|---|
| `Viewer(structure, settings=None, name=None)` | a path or the file's text |
| `Viewer.fetch(pdb_id, settings=None)` | from RCSB, cached in `~/.cache/rna_structure_renderer` |
| `add(structure, name=None)` · `add_pdb_entry(pdb_id)` | add an object; return its name |
| `add_frames(structure, object_name="")` | more models as frames |
| `summary` · `residues` | the summary dict; `(chain, number, name)` per residue |

| editing | |
|---|---|
| `run(commands)` | [commands](#commands) |
| `select(expression, name="sele")` · `atoms(expression)` | lists of atom indices |
| `select_box(left, top, right, bottom)` | size of `sele` afterwards |
| `color(color, expression="all")` · `disable(expression="all")` · `enable(expression="all")` | |
| `remove(expression)` · `delete(name)` | atoms removed; an object or named selection |
| `set_residue_values(values)` | numbers for the `value` scheme, NaN for none |
| `set_shapes(group, shapes)` | extra shapes |
| `undo()` · `redo()` · `save_undo_point()` | |
| `settings` (get and set) | the whole document as a dict |
| `grid_cells` | cells of the grid layout |

| objects in space | |
|---|---|
| `object_placement(name)` · `set_object_placement(name, placement)` | 3 x 4 numpy array |
| `shift_object(name, right=0, up=0, toward=0)` | Å along the screen's axes |
| `turn_object(name, x=0, y=0, z=0)` | degrees, about its own center |

| pointer and information | |
|---|---|
| `pick(column, row)` · `pick_info(column, row)` | atom index or `None`; pick info |
| `atom_label(atom)` · `atom_info(atom)` | |
| `click(column, row)` · `hover(column, row)` · `hover_atoms(expression)` · `clear_hover()` | |
| `project(point)` · `unproject(column, row, depth)` | `(column, row, depth)` · `(x, y, z)` |
| `color_residues(colors, expression="all")` | one color per residue, `""` skips one |

| view, frames, output | |
|---|---|
| `rotate(x=0, y=0, z=0)` · `zoom(factor)` · `pan(right=0, down=0)` · `reset_view()` · `view` | |
| `frame_count` · `frame` (get and set) | from 0 |
| `resize(width, height)` | |
| `render(quality="full")` | numpy `uint8`, height x width x 4; `"fast"` = one sample per pixel |
| `release_buffers()` | frees the drawing memory, see Memory under Settings |
| `save(path)` | PNG |
| `save_movie(path, image_count=None, turn=0.0, frames_per_second=12.0)` | `.gif`/`.apng`/`.webp` (Pillow) or a folder of PNGs |

In a notebook a `Viewer` displays itself as its image.

## C++

Link `rna_render_core`; include `rna_render/viewer.hpp`. `rna_render::Viewer` has the methods
above in snake_case (`load_structure`, `add_structure`, `run`, `select`, `select_box`,
`set_shapes`, `summary_json`, `pick_json`, `set_object_placement`, `undo`, `render` ...), each
documented in the header. `render()` returns `const Image&` (`width`, `height`, `rgba`), valid
until the next render. `rna_render/png.hpp` has `encode_png(image)`. The lower layers
(`structure.hpp`, `selection.hpp`, `scene.hpp`, `renderer.hpp`) can be used on their own.

## Command line

```text
rna-structure-renderer STRUCTURE [options]
  -o, --output FILE        PNG to write (default: structure.png)
  -s, --settings FILE      JSON settings; any subset of the defaults
  -r, --rotate X,Y,Z       degrees about the screen x, y and z axes
  -z, --zoom FACTOR        magnification (default 1 = whole structure)
  -c, --command TEXT       commands, run after the settings
  --benchmark FRAMES       render FRAMES turning views; print the timings
rna-structure-renderer --print-default-settings
```

## Mouse and keys

| input | does |
|---|---|
| drag | turn the view |
| right-drag, ctrl-drag | slide the view |
| wheel | zoom |
| double click | reset the view |
| rest the pointer | ring and tooltip on what is under it |
| click | toggle it in `sele`; on the background, clear the highlight |
| shift-drag | box: add everything inside to `sele` |
| Alt-drag (or `mouseMode = "move"`) | turn the object under the pointer; with shift, slide it |
| Cmd/Ctrl+Z · Shift+Cmd/Ctrl+Z | undo · redo (after a click on the canvas) |
| G | grid layout on and off |
