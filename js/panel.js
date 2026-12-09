/**
 * A list of what a viewer holds, for the side of a page: every structure
 * with its chains, then the named selections. Each row hides or shows,
 * colors, zooms to and deletes its atoms with one click; resting the
 * pointer on a row marks its atoms in the image, and a click on its name
 * selects them.
 *
 * @example
 *   import { createViewer } from "rna-structure-renderer";
 *   import { createPanel } from "rna-structure-renderer/panel.js";
 *   const viewer = await createViewer(document.querySelector("canvas"));
 *   createPanel(viewer, document.querySelector("#objects"));
 *
 * The panel styles itself; set the CSS variable --rsr-accent on the
 * container to change its one color.
 */

const COLORS = ["#d62728", "#ff7f0e", "#e6c229", "#2ca02c", "#17becf", "#1f77b4", "#9467bd", "#7f7f7f"];
const SCHEMES = ["element", "nucleotide", "chain", "position"];

const STYLE = `
.rsr-panel { --rsr-accent: #2a6fdb; display: flex; flex-direction: column; font-size: 13px; }
.rsr-row { display: flex; align-items: center; gap: 2px; padding: 1px 2px; border-radius: 4px; }
.rsr-row:hover { background: color-mix(in srgb, var(--rsr-accent) 12%, transparent); }
.rsr-child { padding-left: 20px; }
.rsr-name { flex: 1; min-width: 0; padding: 2px 4px; overflow: hidden; text-overflow: ellipsis;
  white-space: nowrap; cursor: pointer; }
.rsr-name small { opacity: 0.6; margin-left: 6px; }
.rsr-row button { flex: none; width: 22px; height: 22px; padding: 0; border: 0; border-radius: 4px;
  background: none; color: inherit; font: inherit; line-height: 1; cursor: pointer; opacity: 0.55; }
.rsr-row button:hover { opacity: 1; background: color-mix(in srgb, var(--rsr-accent) 22%, transparent); }
.rsr-row button.rsr-eye { opacity: 1; color: var(--rsr-accent); }
.rsr-heading { margin: 8px 4px 2px; font-size: 11px; letter-spacing: 0.04em; text-transform: uppercase; opacity: 0.6; }
.rsr-empty { padding: 4px; opacity: 0.6; }
.rsr-colors { display: flex; flex-wrap: wrap; align-items: center; gap: 4px; padding: 3px 4px 5px 26px; }
.rsr-colors[hidden] { display: none; }
.rsr-colors button { width: auto; height: 18px; min-width: 18px; padding: 0 5px; border: 1px solid #0003;
  border-radius: 9px; font-size: 11px; cursor: pointer; }
.rsr-colors input { width: 26px; height: 20px; padding: 0; border: 0; background: none; cursor: pointer; }
`;

const KINDS = {
  nucleic: (row) => `${row.residues} nt`,
  protein: (row) => `${row.residues} aa`,
  water: (row) => `${row.residues} waters`,
  other: (row) => row.residue_names.join(", "),
};

function element(tag, className, text = "") {
  const made = document.createElement(tag);
  made.className = className;
  made.textContent = text;
  return made;
}

function button(text, title, onClick, className = "") {
  const made = element("button", className, text);
  made.type = "button";
  made.title = title;
  made.addEventListener("click", onClick);
  return made;
}

/** The strip of colors and schemes that opens under a row. */
function colorStrip(viewer, select) {
  const strip = element("div", "rsr-colors");
  for (const color of COLORS) {
    const swatch = button("", color, () => viewer.color(color, select));
    swatch.style.background = color;
    strip.append(swatch);
  }
  for (const scheme of SCHEMES) {
    strip.append(button(scheme, `Color by ${scheme}`, () => viewer.color(scheme, select)));
  }
  const custom = element("input", "");
  custom.type = "color";
  custom.title = "Any color";
  custom.addEventListener("change", () => viewer.color(custom.value, select));
  strip.append(custom);
  return strip;
}

/**
 * One row and, after it, its color strip (hidden until asked for).
 *
 * @param {object} viewer
 * @param {object} row
 * @param {string} row.name Shown first.
 * @param {string} row.detail Shown after it, fainter.
 * @param {string} row.select The selection the row stands for.
 * @param {number} row.atoms How many atoms that is.
 * @param {number} row.hiddenAtoms How many of them are hidden.
 * @param {string} row.deleteTitle What the delete button says it does.
 * @param {() => void} row.onDelete
 * @param {boolean} [row.isChild] Indent under the row above.
 * @returns {HTMLElement[]}
 */
function rowElements(viewer, row) {
  const line = element("div", row.isChild ? "rsr-row rsr-child" : "rsr-row");
  const isAllHidden = row.atoms > 0 && row.hiddenAtoms === row.atoms;
  const eye = isAllHidden ? "○" : row.hiddenAtoms > 0 ? "◐" : "●";
  const name = element("span", "rsr-name", row.name);
  name.title = `Select ${row.select}`;
  name.append(element("small", "", row.detail));
  name.addEventListener("click", () => viewer.select(row.select));
  const strip = colorStrip(viewer, row.select);
  strip.hidden = true;
  line.append(
    button(eye, isAllHidden ? "Show" : "Hide", () => viewer.setVisible(row.select, isAllHidden), "rsr-eye"),
    name,
    button("◑", "Color", () => { strip.hidden = !strip.hidden; }),
    button("⌖", "Zoom to", () => viewer.zoomTo(row.select)),
    button("✕", row.deleteTitle, row.onDelete),
  );
  line.addEventListener("pointerenter", () => viewer.hoverAtoms(row.select));
  line.addEventListener("pointerleave", () => viewer.clearHover());
  return [line, strip];
}

function objectRows(viewer, object) {
  const frames = object.frames > 1 ? `, ${object.frames} frames` : "";
  const rows = rowElements(viewer, {
    name: object.name,
    detail: `${object.atoms} atoms${frames}`,
    select: object.select,
    atoms: object.atoms,
    hiddenAtoms: object.hidden_atoms,
    deleteTitle: "Remove this structure",
    onDelete: () => viewer.deleteNamed(object.name),
  });
  // One row would only repeat the object's own.
  if (object.chains.length < 2) return rows;
  for (const chain of object.chains) {
    rows.push(...rowElements(viewer, {
      name: chain.chain === "" ? chain.kind : `${chain.chain} · ${chain.kind}`,
      detail: KINDS[chain.kind](chain),
      select: chain.select,
      atoms: chain.atoms,
      hiddenAtoms: chain.hidden_atoms,
      deleteTitle: "Delete these atoms",
      onDelete: () => viewer.remove(chain.select),
      isChild: true,
    }));
  }
  return rows;
}

function selectionRows(viewer, name, atoms) {
  return rowElements(viewer, {
    name,
    detail: `${atoms} atoms`,
    select: name,
    atoms,
    hiddenAtoms: 0,
    deleteTitle: "Forget this selection (its atoms stay)",
    onDelete: () => viewer.deleteNamed(name),
  });
}

/**
 * Fills a container with the list and keeps it current.
 *
 * @param {object} viewer A CanvasViewer.
 * @param {HTMLElement} container Emptied and filled by the panel.
 * @returns {{refresh: () => void, remove: () => void}} `remove` empties the
 *   container and stops following the viewer.
 */
export function createPanel(viewer, container) {
  const page = container.ownerDocument;
  // Inside a shadow root the page's style sheets do not reach the panel.
  const root = container.getRootNode();
  const styleHome = root === page ? page.head : root;
  if (styleHome.querySelector("#rsr-panel-style") === null) {
    const style = page.createElement("style");
    style.id = "rsr-panel-style";
    style.textContent = STYLE;
    styleHome.append(style);
  }
  container.classList.add("rsr-panel");
  const refresh = () => {
    const summary = viewer.summary();
    const rows = summary.objects.flatMap((object) => objectRows(viewer, object));
    if (rows.length === 0) rows.push(element("div", "rsr-empty", "Nothing loaded"));
    const selections = Object.entries(summary.selections);
    if (selections.length > 0) rows.push(element("div", "rsr-heading", "Selections"));
    for (const [name, atoms] of selections) rows.push(...selectionRows(viewer, name, atoms));
    container.replaceChildren(...rows);
  };
  const stopFollowing = viewer.on("change", refresh);
  refresh();
  return {
    refresh,
    remove() {
      stopFollowing();
      container.replaceChildren();
    },
  };
}
