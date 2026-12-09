/**
 * The mouse and keys of a CanvasViewer. index.js attaches them to a canvas;
 * nothing else needs this file.
 *
 *   drag              turn the view
 *   right/ctrl-drag   slide the view
 *   wheel             zoom
 *   double click      reset the view
 *   pointer at rest   ring and tooltip on what is under it
 *   click             toggle it in "sele"; on the background, clear
 *   shift-drag        box: add everything inside to "sele"
 *   Alt-drag          turn the object under the pointer (shift: slide it);
 *                     also without Alt when viewer.mouseMode is "move"
 *   Cmd/Ctrl+Z        undo; with Shift, or Cmd/Ctrl+Y, redo
 *   G                 grid layout on and off
 */

const DEGREES_PER_PIXEL = 0.5;
const ZOOM_PER_WHEEL_PIXEL = 0.0015;
// A press that moves less than this many CSS pixels before release is a click.
const CLICK_SLOP_PIXELS = 4;
const BOX_STYLE = "position:fixed;z-index:999;pointer-events:none;border:1px solid #e0e;" +
  "background:#e0e2";
const TOOLTIP_STYLE = "position:fixed;z-index:1000;pointer-events:none;padding:2px 7px;" +
  "border-radius:4px;background:#222d;color:#fff;font:12px system-ui,sans-serif;white-space:nowrap";

/** @returns {string} What the tooltip says about the atom the pointer is on. */
function describeAtom(info) {
  const chain = info.chain === "" ? "" : ` · chain ${info.chain}`;
  return `${info.residue_name} ${info.residue_number}${chain} · ${info.object} · ${info.atom_name}`;
}

/** @returns {HTMLElement} A hidden element over the page, styled by `style`. */
function overlay(canvas, style) {
  const made = canvas.ownerDocument.createElement("div");
  made.style.cssText = style;
  made.hidden = true;
  canvas.ownerDocument.body.append(made);
  return made;
}

/** Stretches the selection box from where a press began to the pointer. */
function stretchBox(box, press, event) {
  box.style.left = `${Math.min(press.clientX, event.clientX)}px`;
  box.style.top = `${Math.min(press.clientY, event.clientY)}px`;
  box.style.width = `${Math.abs(event.clientX - press.clientX)}px`;
  box.style.height = `${Math.abs(event.clientY - press.clientY)}px`;
  box.hidden = false;
}

/** Acts on a key pressed while the canvas has the focus. */
function onKey(viewer, event) {
  const key = event.key.toLowerCase();
  const isCommand = event.metaKey || event.ctrlKey;
  const isUndo = isCommand && key === "z" && !event.shiftKey;
  const isRedo = isCommand && (key === "y" || (key === "z" && event.shiftKey));
  if (isUndo || isRedo) event.preventDefault();
  if (isUndo) viewer.undo();
  if (isRedo) viewer.redo();
  if (!isCommand && key === "g") viewer.setLayout(viewer.layout === "grid" ? "overlay" : "grid");
}

/**
 * Tells the viewer what the pointer rests on, at most once per painted
 * frame, and names it in the tooltip.
 */
function hoverWatcher(viewer, tooltip) {
  let pointer = null;
  let request = null;
  let shownJson = "";
  const look = () => {
    request = null;
    if (viewer.canvas === null) return;
    const pixel = viewer.pixelUnder(pointer);
    if (viewer.core.hover(...pixel)) viewer.drawMoving();
    const json = viewer.core.pickJson(...pixel);
    if (json === shownJson) return;
    shownJson = json;
    const info = JSON.parse(json);
    if (tooltip !== null) {
      tooltip.hidden = info.kind !== "atom";
      if (info.kind === "atom") tooltip.textContent = describeAtom(info);
    }
    viewer.emit("hover", info.kind === "none" ? null : info);
  };
  return {
    soon(event) {
      pointer = event;
      if (tooltip !== null) {
        tooltip.style.left = `${event.clientX + 14}px`;
        tooltip.style.top = `${event.clientY + 14}px`;
      }
      request ??= requestAnimationFrame(look);
    },
    forget() {
      shownJson = "";
      if (tooltip !== null) tooltip.hidden = true;
    },
  };
}

/** Moves the view, or the object a press took hold of, by a pointer movement. */
function drag(viewer, press, event) {
  // Image pixels per CSS pixel, so things move with the cursor.
  const scale = viewer.width / viewer.canvas.getBoundingClientRect().width;
  const right = event.movementX * scale;
  const down = event.movementY * scale;
  const turnX = event.movementY * DEGREES_PER_PIXEL;
  const turnY = event.movementX * DEGREES_PER_PIXEL;
  const isSlide = event.shiftKey || event.ctrlKey || event.buttons === 2;
  if (press.object === null) {
    if (isSlide) viewer.pan(right, down); else viewer.rotate(turnX, turnY);
    return;
  }
  if (!press.hasMoved) viewer.saveUndoPoint(); // a whole drag is one undo step
  press.hasMoved = true;
  if (isSlide) viewer.moveObject(press.object, right, down); else viewer.turnObject(press.object, turnX, turnY);
  viewer.emit("move", press.object);
}

/**
 * Makes a canvas answer the mouse and keys listed at the top of this file.
 *
 * @param {object} viewer A CanvasViewer drawing on `canvas`.
 * @param {HTMLCanvasElement} canvas
 * @param {object} options
 * @param {boolean} options.tooltip Name the atom under the pointer.
 * @returns {{forgetHover: () => void, detach: () => void}} `forgetHover`
 *   hides the tooltip; `detach` removes the listeners and overlays.
 */
export function attachControls(viewer, canvas, { tooltip }) {
  const listeners = new AbortController();
  const listen = (type, handler, options = {}) =>
    canvas.addEventListener(type, handler, { ...options, signal: listeners.signal });
  const tip = tooltip ? overlay(canvas, TOOLTIP_STYLE) : null;
  const box = overlay(canvas, BOX_STYLE);
  const hover = hoverWatcher(viewer, tip);
  let press = null;

  listen("pointerdown", (event) => {
    canvas.setPointerCapture(event.pointerId);
    canvas.focus({ preventScroll: true });
    hover.forget();
    const movesObject = viewer.mouseMode === "move" || event.altKey;
    const object = movesObject ? viewer.pickAt(...viewer.pixelUnder(event)).object ?? null : null;
    // Shift-drag on the view draws a selection box, as in PyMOL.
    const isBox = object === null && event.shiftKey && event.button === 0;
    // clientX and clientY as an event has them, so pixelUnder() takes a press too.
    press = { clientX: event.clientX, clientY: event.clientY, object, isBox, hasMoved: false };
  });
  listen("pointerup", (event) => {
    const released = press;
    press = null;
    box.hidden = true;
    if (released === null || event.button !== 0) return;
    const isClick = Math.hypot(event.clientX - released.clientX, event.clientY - released.clientY) <
      CLICK_SLOP_PIXELS;
    const pixel = viewer.pixelUnder(event);
    if (isClick) {
      const info = viewer.pickAt(...pixel);
      viewer.emit("click", viewer.click(...pixel), info);
    } else if (released.isBox) {
      viewer.selectBox(...viewer.pixelUnder(released), ...pixel);
    }
  });
  listen("pointermove", (event) => {
    if (event.buttons === 0 || press === null) hover.soon(event);
    else if (press.isBox) stretchBox(box, press, event);
    else drag(viewer, press, event);
  });
  listen("pointerleave", () => {
    if (press === null) viewer.clearHover();
  });
  listen("wheel", (event) => {
    event.preventDefault();
    // One event zooms tenfold at most, however far a device says it scrolled.
    const factor = Math.exp(-event.deltaY * ZOOM_PER_WHEEL_PIXEL);
    viewer.zoom(Math.min(Math.max(factor, 0.1), 10));
  }, { passive: false });
  listen("dblclick", () => viewer.resetView());
  listen("contextmenu", (event) => event.preventDefault());
  if (canvas.tabIndex < 0) canvas.tabIndex = 0; // so it can take keys
  canvas.style.outline = "none";
  listen("keydown", (event) => onKey(viewer, event));

  return {
    forgetHover: hover.forget,
    detach() {
      listeners.abort();
      tip?.remove();
      box.remove();
    },
  };
}
