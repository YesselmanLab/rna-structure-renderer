/**
 * Render RNA 3D structures: the same C++ core as the Python package,
 * compiled to WebAssembly.
 *
 * @example
 *   import { createViewer } from "rna-structure-renderer";
 *   const viewer = await createViewer(document.querySelector("canvas"));
 *   viewer.loadStructure(await (await fetch("riboswitch.cif")).text());
 *   viewer.setSettings({ styles: [{ select: "nucleic", representation: "cartoon" }] });
 *
 *   await viewer.fetch("1y26");                       // by PDB ID, from RCSB
 *   viewer.run("as sticks; color red, resi 20-30; set stick_radius, 0.5, resi 25");
 *   viewer.play(12);                                  // multi-model files are movies
 *
 * Drag turns the structure, shift-drag (or right-drag) slides it, the wheel
 * zooms, a double click resets the view. A click selects the residue under
 * it into the selection "sele" (click again to take it out; click the
 * background to clear the highlight), as in PyMOL.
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

// While the view is moving, frames are drawn at one sample per pixel; this
// long after the last movement, one full-quality frame replaces them.
const FULL_QUALITY_DELAY_MS = 120;
const DEGREES_PER_PIXEL = 0.5;
const ZOOM_PER_WHEEL_PIXEL = 0.0015;
// A press that moves less than this many CSS pixels before release is a click.
const CLICK_SLOP_PIXELS = 4;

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

/**
 * A structure drawn on a canvas, with mouse controls.
 *
 * The image is always the canvas's own size (canvas.width x canvas.height);
 * `width` and `height` in the settings are overwritten with it.
 */
export class CanvasViewer {
  /**
   * @param {object} module The module from load().
   * @param {HTMLCanvasElement | null} canvas Canvas to draw on; null renders
   *   off-screen (Node, workers) through render() alone.
   */
  constructor(module, canvas) {
    this.module = module;
    this.core = new module.Viewer();
    this.canvas = canvas;
    this.settings = {};
    this.hasStructure = false;
    this.fullQualityTimer = null;
    this.playTimer = null;
    /** Called with the clicked atom's label ("A/G`12/P"), or "" for background. */
    this.onClick = () => {};
    /** Called with the frame number (from 0) whenever the frame shown changes. */
    this.onFrame = () => {};
    if (canvas !== null) {
      this.context = canvas.getContext("2d");
      this.listenToMouse(canvas);
    }
  }

  /**
   * Replaces the structure and resets the view.
   *
   * @param {string} text PDB or mmCIF file content.
   * @throws {Error} If the text holds no atoms.
   */
  loadStructure(text) {
    this.stop();
    this.callCore(() => this.core.loadStructure(text));
    this.hasStructure = true;
    this.draw();
  }

  /**
   * Downloads a structure from the Protein Data Bank (RCSB) and loads it.
   *
   * @param {string} pdbId Such as "1y26".
   * @throws {Error} If the ID is malformed or RCSB has no such entry.
   */
  async fetch(pdbId) {
    const reply = await fetch(rcsbUrl(pdbId));
    if (!reply.ok) {
      throw new Error(`RCSB has no entry '${pdbId}' (HTTP ${reply.status})`);
    }
    this.loadStructure(await reply.text());
  }

  /**
   * Runs PyMOL-style commands, one per line or separated by ";":
   * select, deselect, delete, count_atoms, show, hide, as, color, set,
   * bg_color, remove, zoom, center, orient, turn, reset, frame.
   *
   * @param {string} commands Such as "as sticks; color red, chain A and resi 5-9".
   * @returns {string} What the commands reported, one line each.
   * @throws {Error} On an unknown command or a bad argument.
   */
  run(commands) {
    try {
      return this.callCore(() => this.core.run(commands));
    } finally {
      this.draw(); // commands before a failing one have still run
    }
  }

  /** @returns {number} How many atoms a selection matches. */
  countAtoms(selection) {
    return this.callCore(() => this.core.countAtoms(selection));
  }

  /**
   * Acts as a mouse click on a pixel of the image: toggles the residue
   * there in the selection "sele"; on the background, clears the highlight.
   *
   * @returns {string} The clicked atom's label, or "" for the background.
   */
  click(column, row) {
    const label = this.core.click(column, row);
    this.draw();
    return label;
  }

  /** @returns {number} Movie frames: the models of the files loaded. */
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
    this.onFrame(this.frame);
  }

  /**
   * Appends the models of another file with the same atoms as frames.
   *
   * @param {string} text PDB or mmCIF file content.
   */
  addFrames(text) {
    this.callCore(() => this.core.addFrames(text));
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
    this.settings = sized;
    this.draw();
  }

  /** @returns {object} Every setting in use. */
  getSettings() {
    return JSON.parse(this.core.settingsJson());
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

  /** Slides the structure by a number of pixels. */
  pan(right, down) {
    this.core.pan(right, down);
    this.drawMoving();
  }

  /** Returns to the view that shows the whole structure. */
  resetView() {
    this.core.resetView();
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

  /**
   * Renders the current view.
   *
   * @param {"full" | "fast"} quality "fast" draws one sample per pixel.
   * @returns {{width: number, height: number, rgba: Uint8ClampedArray}}
   *   A copy of the pixels, four bytes (R, G, B, A) each, top row first.
   */
  render(quality = "full") {
    const pixels = this.core.render(quality === "fast");
    const { width, height } = this.getSettings();
    return { width, height, rgba: new Uint8ClampedArray(pixels) };
  }

  /** Frees the C++ viewer; the object must not be used afterwards. */
  delete() {
    clearTimeout(this.fullQualityTimer);
    clearInterval(this.playTimer);
    this.core.delete();
  }

  /** Draws a full-quality frame on the canvas. */
  draw(quality = "full") {
    if (this.canvas === null || !this.hasStructure) return;
    const { width, height, rgba } = this.render(quality);
    this.context.putImageData(new ImageData(rgba, width, height), 0, 0);
  }

  /** Draws a fast frame now and a full-quality one once movement stops. */
  drawMoving() {
    this.draw("fast");
    clearTimeout(this.fullQualityTimer);
    this.fullQualityTimer = setTimeout(() => this.draw(), FULL_QUALITY_DELAY_MS);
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

  listenToMouse(canvas) {
    // Canvas pixels per CSS pixel, so a drag moves the structure with the cursor.
    const scale = () => canvas.width / canvas.getBoundingClientRect().width;
    let press = null;
    canvas.addEventListener("pointerdown", (event) => {
      canvas.setPointerCapture(event.pointerId);
      press = { x: event.clientX, y: event.clientY };
    });
    canvas.addEventListener("pointerup", (event) => {
      const isClick = press !== null && event.button === 0 && this.hasStructure &&
        Math.hypot(event.clientX - press.x, event.clientY - press.y) < CLICK_SLOP_PIXELS;
      press = null;
      if (!isClick) return;
      const box = canvas.getBoundingClientRect();
      const column = Math.floor((event.clientX - box.left) * scale());
      const row = Math.floor((event.clientY - box.top) * scale());
      this.onClick(this.click(column, row));
    });
    canvas.addEventListener("pointermove", (event) => {
      if (event.buttons === 0) return;
      const isPan = event.shiftKey || event.buttons === 2;
      if (isPan) {
        this.pan(event.movementX * scale(), event.movementY * scale());
      } else {
        this.rotate(event.movementY * DEGREES_PER_PIXEL, event.movementX * DEGREES_PER_PIXEL);
      }
    });
    canvas.addEventListener("wheel", (event) => {
      event.preventDefault();
      this.zoom(Math.exp(-event.deltaY * ZOOM_PER_WHEEL_PIXEL));
    }, { passive: false });
    canvas.addEventListener("dblclick", () => this.resetView());
    canvas.addEventListener("contextmenu", (event) => event.preventDefault());
  }
}

/**
 * Loads the module and makes a viewer.
 *
 * @param {HTMLCanvasElement | null} canvas Canvas to draw on, or null.
 * @returns {Promise<CanvasViewer>}
 */
export async function createViewer(canvas = null) {
  return new CanvasViewer(await load(), canvas);
}

export default { load, defaultSettings, rcsbUrl, createViewer, CanvasViewer };
