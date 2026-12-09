/**
 * Render RNA 3D structures: the same C++ core as the Python package,
 * compiled to WebAssembly.
 *
 * @example
 *   import { createViewer } from "rna-structure-renderer";
 *   const viewer = await createViewer(document.querySelector("canvas"));
 *   viewer.loadStructure(await (await fetch("riboswitch.cif")).text(), "riboswitch");
 *   viewer.setSettings({ styles: [{ select: "nucleic", representation: "cartoon" }] });
 *
 *   await viewer.fetch("1y26", { add: true });        // a second structure, from RCSB
 *   viewer.run("as sticks, 1y26; color red, riboswitch and resi 20-30");
 *   viewer.setVisible("1y26 and chain A", false);     // hide; true shows it again
 *   viewer.on("hover", (info) => console.log(info?.label));
 *   viewer.play(12);                                  // multi-model files are movies
 *
 * Each structure is an object with a name, and that name selects its atoms.
 * Drag turns the view, right-drag (or ctrl-drag) slides it, the wheel
 * zooms, a double click resets it. The pointer marks what it rests on. A
 * click selects that into the selection "sele" (click again to take it out;
 * click the background to clear) and a shift-drag adds everything in the box
 * it draws, as in PyMOL; the `pick_level` setting says whether "that" is an
 * atom, a residue, a chain or an object. With Alt held, or with
 * `viewer.mouseMode = "move"`, drags turn and (with shift) slide the object
 * under the pointer instead of the view.
 *
 * Keys, once the canvas has been clicked: Cmd/Ctrl+Z undoes the last edit,
 * Shift+Cmd/Ctrl+Z redoes it, G switches between one view of everything and
 * a grid with a cell per structure.
 *
 * js/panel.js adds a list of the objects and chains with one-click hide,
 * color, zoom and delete.
 */

import createRnaStructureRenderer from "./rna_structure_renderer.js";

/** @type {Promise<object> | null} */
let pending = null;

/**
 * Loads the WebAssembly module, reusing it on later calls.
 *
 * @returns {Promise<object>} The embind module (Viewer, defaultSettingsJson).
 */
export function load() {
  if (pending === null) {
    pending = createRnaStructureRenderer();
  }
  return pending;
}

/** @returns {Promise<object>} Every setting with its default value. */
export async function defaultSettings() {
  return JSON.parse((await load()).defaultSettingsJson());
}

// A frame drawn while something moves may take this long. When a full-quality
// frame fits, moving costs no quality at all; when it does not, the frame is
// drawn at one sample per pixel, and only if that is too slow as well, smaller.
const MOVING_FRAME_BUDGET_MS = 34;
// This long after the last movement, a full-quality frame replaces a lesser one.
const FULL_QUALITY_DELAY_MS = 120;
const DEGREES_PER_PIXEL = 0.5;
const ZOOM_PER_WHEEL_PIXEL = 0.0015;
// A press that moves less than this many CSS pixels before release is a click.
const CLICK_SLOP_PIXELS = 4;
// A still frame takes at most this many samples (pixels times supersample
// squared); a canvas beyond that is drawn with one sample per pixel, which
// on the dense screens that have so many pixels is already sharp.
const STILL_SAMPLE_BUDGET = 6_000_000;
const BOX_STYLE = "position:fixed;z-index:999;pointer-events:none;border:1px solid #e0e;" +
  "background:#e0e2";
const CELL_NAME_STYLE = "position:fixed;z-index:998;pointer-events:none;padding:3px 8px;" +
  "font:12px system-ui,sans-serif;color:#555;white-space:nowrap;overflow:hidden;" +
  "text-overflow:ellipsis;box-sizing:border-box;border-left:1px solid #8883;border-top:1px solid #8883";
const TOOLTIP_STYLE = "position:fixed;z-index:1000;pointer-events:none;padding:2px 7px;" +
  "border-radius:4px;background:#222d;color:#fff;font:12px system-ui,sans-serif;white-space:nowrap";

/**
 * @param {string} pdbId Four characters ("1y26") or the long form "pdb_00001y26".
 * @returns {string} Where RCSB serves that entry's mmCIF file.
 * @throws {Error} If pdbId is not shaped like a PDB ID.
 */
export function rcsbUrl(pdbId) {
  const id = pdbId.trim().toLowerCase();
  if (!/^([0-9][a-z0-9]{3}|pdb_[0-9a-z]{8})$/.test(id)) {
    throw new Error(`'${pdbId}' is not a PDB ID: expected four characters such as '1y26'`);
  }
  return `https://files.rcsb.org/download/${id}.cif`;
}

/** @returns {string} An object name for a file: "models/1y26.cif" gives "1y26". */
export function objectNameOf(fileName) {
  return fileName.split(/[\\/]/).pop().replace(/\.(pdb|cif|mmcif|ent)$/i, "");
}

/** @returns {string} What a tooltip says about the atom the pointer is on. */
function describeAtom(info) {
  const chain = info.chain === "" ? "" : ` · chain ${info.chain}`;
  return `${info.residue_name} ${info.residue_number}${chain} · ${info.object} · ${info.atom_name}`;
}

/**
 * Structures drawn on a canvas, with mouse controls.
 *
 * The image is always the canvas's own size (canvas.width x canvas.height);
 * `width` and `height` in the settings are overwritten with it.
 *
 * Events, through on(): "change" (what is loaded, shown or selected changed),
 * "click" (label, info), "hover" (info, or null off everything), "move"
 * (the name of an object the mouse moved), "frame" (the frame number).
 * `info` is what pickAt() returns.
 */
export class CanvasViewer {
  /**
   * @param {object} module The module from load().
   * @param {HTMLCanvasElement | null} canvas Canvas to draw on; null renders
   *   off-screen (Node, workers) through render() alone.
   * @param {object} [options]
   * @param {boolean} [options.autoResize=false] Keep the image at the size
   *   the canvas is shown at, times the screen's pixel density. The canvas
   *   must then be sized by CSS (a width and height in a style sheet), not
   *   by its width and height attributes.
   * @param {number} [options.maxPixelRatio=2] Cap on that pixel density.
   * @param {boolean} [options.tooltip=true] Name the atom under the pointer.
   */
  constructor(module, canvas, { autoResize = false, maxPixelRatio = 2, tooltip = true } = {}) {
    this.module = module;
    this.core = new module.Viewer();
    this.canvas = canvas;
    /** "view": drags move the view. "move": they move the object under the pointer. */
    this.mouseMode = "view";
    this.handlers = { change: new Set(), click: new Set(), hover: new Set(), move: new Set(), frame: new Set() };
    this.wantedQuality = null; // of the frame waiting for the next animation frame
    this.fullQualityTimer = null;
    this.playTimer = null;
    this.hoverRequest = null;
    this.hoverJson = "";
    this.tooltip = null;
    this.selectionBox = null; // the rectangle of a shift-drag
    this.cellNames = []; // the names over the cells of the grid
    this.cellsJson = "[]";
    // How long the last frame of each kind took: what a moving frame can afford.
    this.frameMs = { full: 0, fast: 0 };
    this.mouseListeners = new AbortController(); // delete() detaches them
    this.readSize();
    if (canvas === null) return;
    this.context = canvas.getContext("2d");
    if (tooltip) {
      this.tooltip = canvas.ownerDocument.createElement("div");
      this.tooltip.style.cssText = TOOLTIP_STYLE;
      this.tooltip.hidden = true;
      canvas.ownerDocument.body.append(this.tooltip);
    }
    this.listenToMouse(canvas);
    if (autoResize) this.followCanvasSize(maxPixelRatio);
  }

  /**
   * Calls a function on an event (see the class description).
   *
   * @returns {() => void} Call it to stop.
   */
  on(type, handler) {
    const handlers = this.handlers[type];
    if (handlers === undefined) {
      throw new Error(`'${type}' is not an event: use ${Object.keys(this.handlers).join(", ")}`);
    }
    handlers.add(handler);
    return () => handlers.delete(handler);
  }

  emit(type, ...details) {
    for (const handler of this.handlers[type]) handler(...details);
  }

  /*---------------------------------------------------------------------
   *  Structures
   *--------------------------------------------------------------------*/

  /**
   * Replaces everything loaded with one structure and resets the view.
   *
   * @param {string} text PDB or mmCIF file content.
   * @param {string} [name] Name for the object.
   * @returns {string} The name it got (see addStructure).
   * @throws {Error} If the text holds no atoms.
   */
  loadStructure(text, name = "structure") {
    this.stop();
    this.callCore(() => this.core.loadStructure(text, name));
    this.changed();
    return this.summary().objects[0].name;
  }

  /**
   * Adds a structure beside those loaded, as a new object; the view stays.
   *
   * @param {string} text PDB or mmCIF file content.
   * @param {string} [name] Wanted name; characters a selection cannot hold
   *   become "_", and a number is added if the name is taken.
   * @returns {string} The name the object got.
   */
  addStructure(text, name = "structure") {
    const given = this.callCore(() => this.core.addStructure(text, name));
    this.changed();
    return given;
  }

  /**
   * Downloads a structure from the Protein Data Bank (RCSB).
   *
   * @param {string} pdbId Such as "1y26"; it becomes the object's name.
   * @param {object} [options]
   * @param {boolean} [options.add=false] Add it to what is loaded instead
   *   of replacing it.
   * @returns {Promise<string>} The name the object got.
   * @throws {Error} If the ID is malformed or RCSB has no such entry.
   */
  async fetch(pdbId, { add = false } = {}) {
    const reply = await fetch(rcsbUrl(pdbId));
    if (!reply.ok) {
      throw new Error(`RCSB has no entry '${pdbId}' (HTTP ${reply.status})`);
    }
    const text = await reply.text();
    const name = pdbId.trim().toLowerCase();
    return add ? this.addStructure(text, name) : this.loadStructure(text, name);
  }

  /**
   * @returns {object} What is loaded: `{atoms, frame, frame_count,
   *   selections: {name: atoms}, objects: [{name, atoms, hidden_atoms,
   *   frames, select, chains: [{chain, kind, residues, atoms, hidden_atoms,
   *   sequence, residue_names, select}]}]}`. Each `select` is a selection of
   *   exactly that row, for the other functions here.
   */
  summary() {
    return JSON.parse(this.core.summaryJson());
  }

  /**
   * Removes an object with its atoms, or forgets a named selection.
   *
   * @param {string} name
   * @throws {Error} If nothing has that name.
   */
  deleteNamed(name) {
    this.callCore(() => this.core.deleteNamed(name));
    this.changed();
  }

  /*---------------------------------------------------------------------
   *  Selecting and editing
   *--------------------------------------------------------------------*/

  /**
   * Runs PyMOL-style commands, one per line or separated by ";":
   * select, deselect, delete, count_atoms, show, hide, as, color, set,
   * bg_color, remove, disable, enable, translate, rotate, zoom, center,
   * orient, turn, reset, frame.
   *
   * @param {string} commands Such as "as sticks; color red, chain A and resi 5-9".
   * @returns {string} What the commands reported, one line each.
   * @throws {Error} On an unknown command or a bad argument.
   */
  run(commands) {
    try {
      return this.callCore(() => this.core.run(commands));
    } finally {
      this.changed(); // commands before a failing one have still run
    }
  }

  /** @returns {number} How many atoms a selection matches. */
  countAtoms(selection) {
    return this.callCore(() => this.core.countAtoms(selection));
  }

  /**
   * Saves a selection under a name and highlights it.
   *
   * @returns {number} How many atoms it holds.
   */
  select(selection, name = "sele") {
    const count = this.callCore(() => this.core.select(name, selection));
    this.changed();
    return count;
  }

  /** Removes the highlight; the named selections stay. */
  deselect() {
    this.core.deselect();
    this.changed();
  }

  /** Hides atoms, or shows them again exactly as they looked. */
  setVisible(selection, isVisible) {
    this.callCore(() => (isVisible ? this.core.enable(selection) : this.core.disable(selection)));
    this.changed();
  }

  /**
   * @param {string} color A color ("red", "#3050f8") or a scheme: element,
   *   nucleotide, chain, position, value.
   */
  color(color, selection = "all") {
    this.callCore(() => this.core.color(color, selection));
    this.changed();
  }

  /**
   * Deletes atoms from what is loaded.
   *
   * @returns {number} How many were deleted.
   */
  remove(selection) {
    const count = this.callCore(() => this.core.remove(selection));
    this.changed();
    return count;
  }

  /**
   * Replaces a named group of extra shapes: markers, axes, paths.
   *
   * @param {string} group Any name; each group is replaced as a whole.
   * @param {object} shapes `{spheres: [{center, radius}], cylinders:
   *   [{start, end, radius}], cones: [{base, tip, radius}], triangles:
   *   [{a, b, c}]}`; points are [x, y, z]. Every shape takes a `color` and
   *   a `tag`, a number pickAt() and the events report. `{}` removes the group.
   */
  setShapes(group, shapes) {
    this.callCore(() => this.core.setShapes(group, JSON.stringify(shapes)));
    this.draw();
  }

  /*---------------------------------------------------------------------
   *  Undo, box selection, grid
   *--------------------------------------------------------------------*/

  /**
   * Takes back the last edit: a structure added or deleted, atoms removed,
   * hidden, shown, recolored or resized, a setting, an object moved. The
   * view is not an edit. Up to 30 steps.
   *
   * @returns {boolean} Whether there was one.
   */
  undo() {
    const isUndone = this.core.undo();
    if (isUndone) this.changed();
    return isUndone;
  }

  /** Takes back the last undo(). @returns {boolean} Whether there was one. */
  redo() {
    const isRedone = this.core.redo();
    if (isRedone) this.changed();
    return isRedone;
  }

  /**
   * Makes the state as it is now a step undo() returns to. The editing
   * methods do this themselves; call it before moving an object from code
   * (moveObject, turnObject, setObjectPlacement), once per whole move.
   */
  saveUndoPoint() {
    this.core.saveUndoPoint();
  }

  /**
   * Adds everything drawn inside a rectangle of the image to "sele", widened
   * to residues, chains or objects by the `pick_level` setting.
   *
   * @returns {number} The number of atoms in "sele" afterwards.
   */
  selectBox(left, top, right, bottom) {
    const count = this.core.selectBox(left, top, right, bottom);
    this.changed();
    return count;
  }

  /** @returns {"overlay" | "grid"} */
  get layout() {
    return this.getSettings().layout;
  }

  /**
   * "grid" draws every structure in its own cell under its name, all turned
   * and zoomed together; "overlay" draws them in one view, where they are.
   */
  setLayout(layout) {
    this.run(`set layout, ${layout}`);
  }

  /** @returns {object[]} The cells of the grid: `{name, left, top, width, height}` in image pixels. */
  gridCells() {
    return JSON.parse(this.core.gridCellsJson());
  }

  /** Puts each structure's name over its cell of the grid. */
  placeCellNames() {
    const json = this.core.gridCellsJson();
    const box = this.canvas.getBoundingClientRect();
    const key = json + [box.left, box.top, box.width, box.height].join();
    if (key === this.cellsJson) return;
    this.cellsJson = key;
    for (const made of this.cellNames) made.remove();
    const scale = box.width / this.width;
    this.cellNames = JSON.parse(json).map((cell) => {
      const made = this.canvas.ownerDocument.createElement("div");
      made.style.cssText = CELL_NAME_STYLE;
      made.style.left = `${box.left + cell.left * scale}px`;
      made.style.top = `${box.top + cell.top * scale}px`;
      made.style.width = `${cell.width * scale}px`;
      made.style.height = `${cell.height * scale}px`;
      made.textContent = cell.name;
      this.canvas.ownerDocument.body.append(made);
      return made;
    });
  }

  /*---------------------------------------------------------------------
   *  Moving objects
   *--------------------------------------------------------------------*/

  /**
   * @returns {number[]} Where an object sits, as 12 numbers: three rows,
   *   each three numbers of a rotation matrix and one of the shift, so that
   *   a position is rotation * (position in the file) + shift.
   */
  objectPlacement(name) {
    return this.callCore(() => this.core.objectPlacement(name));
  }

  /** @param {number[]} placement As objectPlacement() returns it. */
  setObjectPlacement(name, placement) {
    this.callCore(() => this.core.setObjectPlacement(name, placement));
    this.drawMoving();
  }

  /** Slides an object across the screen by a number of image pixels. */
  moveObject(name, right, down) {
    this.callCore(() => this.core.moveObject(name, right, down));
    this.drawMoving();
  }

  /** Turns an object about its own center, in degrees about the screen's x and y axes. */
  turnObject(name, x, y) {
    this.callCore(() => this.core.turnObject(name, x, y));
    this.drawMoving();
  }

  /*---------------------------------------------------------------------
   *  Pointer
   *--------------------------------------------------------------------*/

  /**
   * @returns {object} What is drawn at a pixel of the image: `{kind:
   *   "none"}`, `{kind: "shape", group, tag}` or `{kind: "atom", atom,
   *   label, object, chain, residue_name, residue_number, residue_index,
   *   atom_name, element, position}`.
   */
  pickAt(column, row) {
    return JSON.parse(this.core.pickJson(column, row));
  }

  /**
   * Acts as a mouse click on a pixel of the image: toggles what is there
   * in the selection "sele"; on the background, clears the highlight.
   *
   * @returns {string} The clicked atom's label, or "" for anything else.
   */
  click(column, row) {
    const label = this.core.click(column, row);
    this.changed();
    return label;
  }

  /** Marks a selection as if the pointer were on it; for lists beside the image. */
  hoverAtoms(selection) {
    this.callCore(() => this.core.hoverAtoms(selection));
    this.drawMoving();
  }

  /** Removes the pointer's mark. */
  clearHover() {
    this.core.clearHover();
    this.hoverJson = "";
    if (this.tooltip !== null) this.tooltip.hidden = true;
    this.drawMoving();
  }

  /**
   * @param {number[]} point [x, y, z] in the scene.
   * @returns {{column: number, row: number, depth: number, x: number, y: number}}
   *   Where it is drawn: `column`, `row` in image pixels, `x`, `y` in CSS
   *   pixels from the canvas's top left (for placing a label over it), and
   *   `depth` in angstroms toward the viewer.
   */
  project(point) {
    const [column, row, depth] = this.core.project(...point);
    const box = this.canvas?.getBoundingClientRect();
    const cssPerPixel = box === undefined ? 1 : box.width / this.width;
    return { column, row, depth, x: column * cssPerPixel, y: row * cssPerPixel };
  }

  /*---------------------------------------------------------------------
   *  Movie frames
   *--------------------------------------------------------------------*/

  /** @returns {number} Movie frames: the models of the object that has the most. */
  get frameCount() {
    return this.core.frameCount();
  }

  /** @returns {number} The frame shown, counted from 0. */
  get frame() {
    return this.core.frame();
  }

  /** Shows a frame (wrapping around), keeping the view and the display. */
  setFrame(frame) {
    const count = this.frameCount;
    this.core.setFrame(((frame % count) + count) % count);
    this.draw(this.playTimer === null ? "full" : "fast");
    this.emit("frame", this.frame);
  }

  /**
   * Appends the models of another file with the same atoms as frames.
   *
   * @param {string} text PDB or mmCIF file content.
   * @param {string} [objectName] The object; by default the one added last.
   */
  addFrames(text, objectName = "") {
    this.callCore(() => this.core.addFrames(text, objectName));
    this.emit("change");
  }

  /** Shows the frames one after another, looping, until stop(). */
  play(framesPerSecond = 12) {
    this.stop();
    this.playTimer = setInterval(() => this.setFrame(this.frame + 1), 1000 / framesPerSecond);
  }

  /** Stops play() and redraws the current frame at full quality. */
  stop() {
    if (this.playTimer === null) return;
    clearInterval(this.playTimer);
    this.playTimer = null;
    this.draw();
  }

  get isPlaying() {
    return this.playTimer !== null;
  }

  /*---------------------------------------------------------------------
   *  Settings and view
   *--------------------------------------------------------------------*/

  /**
   * Replaces the settings; keys left out return to their defaults. What is
   * shown starts over from the new style rules, discarding command edits.
   *
   * @param {object} settings Any subset of defaultSettings().
   * @throws {Error} Naming an unknown key or a bad value.
   */
  setSettings(settings) {
    const sized = { ...settings };
    if (this.canvas !== null) {
      sized.width = this.canvas.width;
      sized.height = this.canvas.height;
    }
    this.callCore(() => this.core.setSettingsJson(JSON.stringify(sized)));
    this.changed();
  }

  /** @returns {object} Every setting in use. */
  getSettings() {
    return JSON.parse(this.core.settingsJson());
  }

  /**
   * Sets the image size. With a canvas this also sizes the canvas; with
   * `autoResize` the next change of the canvas's shown size overrides it.
   */
  resize(width, height) {
    this.callCore(() => this.core.resize(width, height));
    if (this.canvas !== null) {
      this.canvas.width = width;
      this.canvas.height = height;
    }
    this.readSize();
    // Sizing a canvas blanks it: draw before the browser paints.
    this.drawNow("fast");
    this.drawMoving();
  }

  /**
   * Sets the number per residue drawn by the "value" color scheme.
   *
   * @param {number[]} values One per residue in file order; NaN = no data.
   */
  setResidueValues(values) {
    this.callCore(() => this.core.setResidueValues(values));
    this.draw();
  }

  /** Turns the view, in degrees, about the screen's x, y and z axes. */
  rotate(x, y, z = 0) {
    this.core.rotate(x, y, z);
    this.drawMoving();
  }

  /** Magnifies the view by a factor. */
  zoom(factor) {
    this.core.zoom(factor);
    this.drawMoving();
  }

  /** Slides everything by a number of image pixels. */
  pan(right, down) {
    this.core.pan(right, down);
    this.drawMoving();
  }

  /** Returns to the view that shows everything. */
  resetView() {
    this.core.resetView();
    this.draw();
  }

  /** Centers on a selection and sizes the view to just hold it. */
  zoomTo(selection = "all") {
    this.callCore(() => this.core.zoomTo(selection));
    this.draw();
  }

  /** @returns {number[]} The view as 13 numbers, for setView(). */
  getView() {
    return this.core.view();
  }

  /** @param {number[]} view A view that getView() returned. */
  setView(view) {
    this.core.setView(view);
    this.draw();
  }

  /*---------------------------------------------------------------------
   *  Drawing
   *--------------------------------------------------------------------*/

  /**
   * Renders the current view.
   *
   * @param {"full" | "fast"} quality "fast" draws one sample per pixel.
   * @returns {{width: number, height: number, rgba: Uint8ClampedArray}}
   *   A copy of the pixels, four bytes (R, G, B, A) each, top row first.
   */
  render(quality = "full") {
    const pixels = this.core.render(quality === "fast");
    return { width: this.width, height: this.height, rgba: new Uint8ClampedArray(pixels) };
  }

  /**
   * Asks for a frame on the canvas. Any number of calls before the browser
   * next paints cost one frame.
   *
   * @param {"full" | "fast"} quality
   */
  draw(quality = "full") {
    if (this.canvas === null) return;
    const isWaiting = this.wantedQuality !== null;
    // A full frame asked for by anyone is owed, whatever else asks for less.
    this.wantedQuality = quality === "full" || this.wantedQuality === "full" ? "full" : "fast";
    if (isWaiting) return;
    requestAnimationFrame(() => {
      const wanted = this.wantedQuality;
      this.wantedQuality = null;
      this.drawNow(wanted);
    });
  }

  /** Asks for a fast frame now and a full-quality one once movement stops. */
  drawMoving() {
    if (this.canvas === null) return;
    this.draw("fast");
    clearTimeout(this.fullQualityTimer);
    this.fullQualityTimer = setTimeout(() => this.draw(), FULL_QUALITY_DELAY_MS);
  }

  /** Draws on the canvas at once; draw() is the one to call. */
  drawNow(quality = "full") {
    if (this.canvas === null) return;
    const start = performance.now();
    const kind = quality === "fast" ? this.movingKind() : "full";
    if (kind === "small") {
      const scale = Math.sqrt(MOVING_FRAME_BUDGET_MS / this.frameMs.fast);
      this.drawStretched(scale);
      // What a whole frame would have taken, so the size follows the load.
      this.frameMs.fast = (performance.now() - start) / scale ** 2;
    } else {
      const isOverBudget = this.width * this.height * this.supersample ** 2 > STILL_SAMPLE_BUDGET;
      const pixels = this.core.render(kind === "fast" || isOverBudget);
      this.context.putImageData(this.imageOf(pixels, this.width, this.height), 0, 0);
      this.frameMs[kind] = performance.now() - start;
    }
    this.placeCellNames();
  }

  /**
   * @returns {"full" | "fast" | "small"} The best frame that fits the time a
   *   moving frame may take: full quality, one sample per pixel, or a
   *   smaller image stretched.
   */
  movingKind() {
    if (this.frameMs.full <= MOVING_FRAME_BUDGET_MS) return "full";
    return this.frameMs.fast <= MOVING_FRAME_BUDGET_MS ? "fast" : "small";
  }

  /** Draws a smaller image and stretches it over the canvas. */
  drawStretched(scale) {
    const width = Math.max(1, Math.round(this.width * scale));
    const height = Math.max(1, Math.round(this.height * scale));
    this.small ??= this.canvas.ownerDocument.createElement("canvas");
    if (this.small.width !== width || this.small.height !== height) {
      this.small.width = width;
      this.small.height = height;
    }
    this.core.resize(width, height);
    this.small.getContext("2d").putImageData(this.imageOf(this.core.render(true), width, height), 0, 0);
    this.core.resize(this.width, this.height); // pixels given to the core stay canvas pixels
    this.context.clearRect(0, 0, this.width, this.height);
    this.context.drawImage(this.small, 0, 0, this.width, this.height);
  }

  /** Wraps the core's pixels, which stay in its memory, for the canvas. */
  imageOf(pixels, width, height) {
    return new ImageData(new Uint8ClampedArray(pixels.buffer, pixels.byteOffset, pixels.length), width, height);
  }

  /** Redraws and tells the listeners after an edit. */
  changed() {
    this.readSize();
    this.draw();
    this.emit("change");
  }

  /** Reads the image size and sampling in use; a canvas keeps its own size. */
  readSize() {
    const settings = this.getSettings();
    const isCanvasSize = this.canvas === null ||
      (settings.width === this.canvas.width && settings.height === this.canvas.height);
    if (!isCanvasSize) this.core.resize(this.canvas.width, this.canvas.height);
    this.width = this.canvas?.width ?? settings.width;
    this.height = this.canvas?.height ?? settings.height;
    this.supersample = settings.supersample;
  }

  /** Keeps the image at the size the canvas is shown at. */
  followCanvasSize(maxPixelRatio) {
    const fit = () => {
      const box = this.canvas.getBoundingClientRect();
      const density = Math.min(globalThis.devicePixelRatio ?? 1, maxPixelRatio);
      const width = Math.max(1, Math.round(box.width * density));
      const height = Math.max(1, Math.round(box.height * density));
      if (width !== this.width || height !== this.height) this.resize(width, height);
    };
    this.sizeObserver = new ResizeObserver(fit);
    this.sizeObserver.observe(this.canvas);
    fit();
  }

  /** Frees the C++ viewer; the object must not be used afterwards. */
  delete() {
    clearTimeout(this.fullQualityTimer);
    clearInterval(this.playTimer);
    this.sizeObserver?.disconnect();
    this.mouseListeners.abort();
    this.tooltip?.remove();
    this.selectionBox?.remove();
    for (const made of this.cellNames) made.remove();
    this.canvas = null; // frames still waiting are dropped
    this.core.delete();
  }

  /** Runs a core call, turning a C++ exception into an Error with its text. */
  callCore(call) {
    try {
      return call();
    } catch (error) {
      const isCppException = error instanceof WebAssembly.Exception;
      if (!isCppException) throw error;
      const message = this.module.getExceptionMessage(error)[1];
      this.module.decrementExceptionRefcount(error);
      throw new Error(message);
    }
  }

  /*---------------------------------------------------------------------
   *  Mouse
   *--------------------------------------------------------------------*/

  /** @returns {number[]} The image pixel [column, row] under a pointer event. */
  pixelUnder(event) {
    const box = this.canvas.getBoundingClientRect();
    return [Math.floor((event.clientX - box.left) * this.width / box.width),
            Math.floor((event.clientY - box.top) * this.height / box.height)];
  }

  listenToMouse(canvas) {
    // Image pixels per CSS pixel, so a drag moves things with the cursor.
    const scale = () => this.width / canvas.getBoundingClientRect().width;
    let press = null;
    const listen = (type, handler, options = {}) =>
      canvas.addEventListener(type, handler, { ...options, signal: this.mouseListeners.signal });
    listen("pointerdown", (event) => {
      canvas.setPointerCapture(event.pointerId);
      if (this.tooltip !== null) this.tooltip.hidden = true;
      this.hoverJson = "";
      const movesObject = this.mouseMode === "move" || event.altKey;
      const object = movesObject ? this.pickAt(...this.pixelUnder(event)).object ?? null : null;
      // Shift-drag on the view draws a selection box, as in PyMOL.
      const isBox = object === null && event.shiftKey && event.button === 0;
      press = { x: event.clientX, y: event.clientY, object, isBox, hasMoved: false };
      canvas.focus({ preventScroll: true });
    });
    listen("pointerup", (event) => {
      const isClick = press !== null && event.button === 0 &&
        Math.hypot(event.clientX - press.x, event.clientY - press.y) < CLICK_SLOP_PIXELS;
      const released = press;
      press = null;
      if (this.selectionBox !== null) this.selectionBox.hidden = true;
      if (released?.isBox && !isClick) {
        this.selectBox(...this.pixelUnder({ clientX: released.x, clientY: released.y }), ...this.pixelUnder(event));
        return;
      }
      if (!isClick) return;
      const pixel = this.pixelUnder(event);
      const info = this.pickAt(...pixel);
      this.emit("click", this.click(...pixel), info);
    });
    listen("pointermove", (event) => {
      if (event.buttons === 0 || press === null) {
        this.hoverSoon(event);
        return;
      }
      const right = event.movementX * scale();
      const down = event.movementY * scale();
      const turnX = event.movementY * DEGREES_PER_PIXEL;
      const turnY = event.movementX * DEGREES_PER_PIXEL;
      if (press.isBox) {
        this.showSelectionBox(press, event);
        return;
      }
      const isSlide = event.shiftKey || event.ctrlKey || event.buttons === 2;
      if (press.object !== null && !press.hasMoved) this.saveUndoPoint(); // one step per drag
      press.hasMoved = true;
      if (press.object === null) {
        if (isSlide) this.pan(right, down); else this.rotate(turnX, turnY);
        return;
      }
      if (isSlide) this.moveObject(press.object, right, down); else this.turnObject(press.object, turnX, turnY);
      this.emit("move", press.object);
    });
    listen("pointerleave", () => {
      if (press === null) this.clearHover();
    });
    listen("wheel", (event) => {
      event.preventDefault();
      this.zoom(Math.exp(-event.deltaY * ZOOM_PER_WHEEL_PIXEL));
    }, { passive: false });
    listen("dblclick", () => this.resetView());
    if (canvas.tabIndex < 0) canvas.tabIndex = 0; // so it can take the keys below
    canvas.style.outline = "none";
    listen("keydown", (event) => {
      const key = event.key.toLowerCase();
      const isCommand = event.metaKey || event.ctrlKey;
      if (isCommand && key === "z") {
        event.preventDefault();
        if (event.shiftKey) this.redo(); else this.undo();
      } else if (isCommand && key === "y") {
        event.preventDefault();
        this.redo();
      } else if (!isCommand && key === "g") {
        this.setLayout(this.layout === "grid" ? "overlay" : "grid");
      }
    });
    listen("contextmenu", (event) => event.preventDefault());
  }

  /** Draws the rectangle of a shift-drag from where it began to the pointer. */
  showSelectionBox(press, event) {
    if (this.selectionBox === null) {
      this.selectionBox = this.canvas.ownerDocument.createElement("div");
      this.selectionBox.style.cssText = BOX_STYLE;
      this.canvas.ownerDocument.body.append(this.selectionBox);
    }
    const style = this.selectionBox.style;
    style.left = `${Math.min(press.x, event.clientX)}px`;
    style.top = `${Math.min(press.y, event.clientY)}px`;
    style.width = `${Math.abs(event.clientX - press.x)}px`;
    style.height = `${Math.abs(event.clientY - press.y)}px`;
    this.selectionBox.hidden = false;
  }

  /** Looks at what the pointer is on, at most once per painted frame. */
  hoverSoon(event) {
    this.pointer = event;
    if (this.tooltip !== null) {
      this.tooltip.style.left = `${event.clientX + 14}px`;
      this.tooltip.style.top = `${event.clientY + 14}px`;
    }
    if (this.hoverRequest !== null) return;
    this.hoverRequest = requestAnimationFrame(() => {
      this.hoverRequest = null;
      if (this.canvas !== null) this.hoverUnderPointer();
    });
  }

  hoverUnderPointer() {
    const pixel = this.pixelUnder(this.pointer);
    if (this.core.hover(...pixel)) this.drawMoving();
    const json = this.core.pickJson(...pixel);
    if (json === this.hoverJson) return;
    this.hoverJson = json;
    const info = JSON.parse(json);
    if (this.tooltip !== null) {
      this.tooltip.hidden = info.kind !== "atom";
      if (info.kind === "atom") this.tooltip.textContent = describeAtom(info);
    }
    this.emit("hover", info.kind === "none" ? null : info);
  }
}

/**
 * Loads the module and makes a viewer.
 *
 * @param {HTMLCanvasElement | null} canvas Canvas to draw on, or null.
 * @param {object} [options] See the CanvasViewer constructor.
 * @returns {Promise<CanvasViewer>}
 */
export async function createViewer(canvas = null, options = {}) {
  return new CanvasViewer(await load(), canvas, options);
}

export default { load, defaultSettings, rcsbUrl, objectNameOf, createViewer, CanvasViewer };
