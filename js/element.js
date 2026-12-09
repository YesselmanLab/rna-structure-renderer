/**
 * <rna-structure-viewer>: the whole viewer as one HTML tag.
 *
 *   <script type="module" src="rna-structure-renderer/element.js"></script>
 *   <rna-structure-viewer pdb-id="1y26" style="height: 480px"></rna-structure-viewer>
 *
 * Attributes (all optional; changing one after loading applies it):
 *
 *   src        URLs of PDB or mmCIF files, separated by spaces; each becomes
 *              an object named after its file
 *   pdb-id     PDB IDs to download from RCSB, separated by spaces
 *   settings   JSON settings: any subset of the defaults
 *   commands   PyMOL-style commands run after loading: "as sticks; orient"
 *   layout     "overlay" (default) or "grid", a cell per structure
 *   panel      present = show the list of objects and chains beside the view
 *
 * The element is a block that fills its width; give it a height. Script
 * access: `element.viewer` is the CanvasViewer (null until loaded),
 * `await element.ready` resolves to it, and a "ready" event fires on the
 * element after each load. A failed load fires "error" with the message in
 * `event.detail` and shows it in the element.
 */

import { createViewer, objectNameOf } from "./index.js";
import { createPanel } from "./panel.js";

const STYLE = `
:host { display: block; position: relative; height: 400px; }
.frame { display: flex; width: 100%; height: 100%; }
nav { flex: none; width: 220px; overflow: auto; border-right: 1px solid #8884; }
nav[hidden] { display: none; }
.stage { position: relative; flex: 1; min-width: 0; }
canvas { position: absolute; inset: 0; width: 100%; height: 100%; }
.message { position: absolute; left: 8px; bottom: 6px; font: 12px system-ui, sans-serif; color: #b00020; }
`;

/** @returns {string[]} The words of an attribute holding a list. */
function wordsOf(text) {
  return (text ?? "").split(/[\s,]+/).filter((word) => word !== "");
}

class RnaStructureViewer extends HTMLElement {
  static observedAttributes = ["src", "pdb-id", "settings", "commands", "layout", "panel"];

  constructor() {
    super();
    this.viewer = null;
    const root = this.attachShadow({ mode: "open" });
    root.innerHTML = `<style>${STYLE}</style><div class="frame"><nav hidden></nav>` +
      `<div class="stage"><canvas></canvas><div class="message"></div></div></div>`;
    this.parts = {
      canvas: root.querySelector("canvas"),
      list: root.querySelector("nav"),
      message: root.querySelector(".message"),
    };
    this.panel = null;
    this.loadCount = 0; // a load overtaken by a newer one gives way
    /** @type {Promise<object>} Resolves to the CanvasViewer once loaded. */
    this.ready = new Promise((resolve) => { this.resolveReady = resolve; });
  }

  connectedCallback() {
    this.reload();
  }

  disconnectedCallback() {
    this.loadCount += 1; // a load still under way must not finish
    this.panel?.remove();
    this.viewer?.delete();
    this.panel = null;
    this.viewer = null;
  }

  attributeChangedCallback(name) {
    if (!this.isConnected || this.viewer === null) return;
    if (name === "panel") this.showPanel();
    else if (name === "layout") this.changeLayout();
    else this.reload();
  }

  changeLayout() {
    try {
      this.viewer.setLayout(this.getAttribute("layout") ?? "overlay");
      this.parts.message.textContent = "";
    } catch (error) {
      this.report(error);
    }
  }

  /** Shows an error under the image and sends it as an `error` event. */
  report(error) {
    this.parts.message.textContent = error.message;
    this.dispatchEvent(new CustomEvent("error", { detail: error.message }));
  }

  showPanel() {
    this.parts.list.hidden = !this.hasAttribute("panel");
    if (this.hasAttribute("panel")) this.panel ??= createPanel(this.viewer, this.parts.list);
  }

  /** Loads what the attributes name, replacing what is shown. */
  async reload() {
    const loadNumber = ++this.loadCount;
    // False once the element left the page or a newer load began.
    const isCurrent = () => loadNumber === this.loadCount && this.viewer !== null;
    this.parts.message.textContent = "";
    try {
      if (this.viewer === null) {
        const viewer = await createViewer(this.parts.canvas, { autoResize: true });
        const isWanted = loadNumber === this.loadCount && this.viewer === null;
        if (isWanted) this.viewer = viewer;
        else viewer.delete(); // the element left the page, or another load made one
      }
      const texts = await Promise.all(wordsOf(this.getAttribute("src")).map(async (url) => {
        const response = await fetch(url);
        if (!response.ok) throw new Error(`${url}: ${response.status} ${response.statusText}`);
        return [await response.text(), objectNameOf(url)];
      }));
      if (!isCurrent()) return;
      this.apply(texts);
      for (const pdbId of wordsOf(this.getAttribute("pdb-id"))) {
        await this.viewer.fetch(pdbId, { add: this.viewer.summary().objects.length > 0 });
        if (!isCurrent()) return;
      }
      this.applyLook();
      this.showPanel();
      this.resolveReady(this.viewer);
      this.dispatchEvent(new CustomEvent("ready", { detail: this.viewer }));
    } catch (error) {
      if (loadNumber === this.loadCount) this.report(error);
    }
  }

  /** Replaces the objects with the fetched files. */
  apply(texts) {
    for (const object of this.viewer.summary().objects) this.viewer.deleteNamed(object.name);
    for (const [text, name] of texts) this.viewer.addStructure(text, name);
    this.viewer.resetView();
  }

  /** Applies the settings, commands and layout attributes, in that order. */
  applyLook() {
    const settings = this.getAttribute("settings");
    if (settings !== null) this.viewer.setSettings(JSON.parse(settings));
    const commands = this.getAttribute("commands");
    if (commands !== null) this.viewer.run(commands);
    if (this.hasAttribute("layout")) this.viewer.setLayout(this.getAttribute("layout"));
  }
}

customElements.define("rna-structure-viewer", RnaStructureViewer);

export { RnaStructureViewer };
