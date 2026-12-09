// Run with: node --test   (after ./build.sh)
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";

import { createViewer, defaultSettings, rcsbUrl } from "./index.js";

const junction = readFileSync(
  new URL("../core/tests/data/two-way-junction.pdb", import.meta.url), "utf8");

test("renders RGBA pixels of the requested size", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 120, height: 90 });
  const image = viewer.render();
  assert.equal(image.rgba.length, 120 * 90 * 4);
  assert.deepEqual([...image.rgba.slice(0, 4)], [255, 255, 255, 255], "corner is background");
  assert.ok(image.rgba.some((byte) => byte !== 255), "the structure was drawn");
  viewer.delete();
});

test("settings round-trip and bad settings throw a readable Error", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 64, height: 64, fog: 0.5 });
  assert.deepEqual(viewer.getSettings(), { ...(await defaultSettings()), width: 64, height: 64, fog: 0.5 });
  assert.throws(() => viewer.setSettings({ widht: 3 }), /widht.*valid here.*width/);
  assert.throws(() => viewer.loadStructure("no atoms here"), /no atoms found/);
  viewer.delete();
});

test("a saved view is restored exactly", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 64, height: 64 });
  const first = viewer.render().rgba;
  viewer.rotate(20, 40);
  viewer.zoom(1.5);
  const saved = viewer.getView();
  const turned = viewer.render().rgba;
  assert.notDeepEqual(turned, first);
  viewer.resetView();
  assert.deepEqual(viewer.render().rgba, first);
  viewer.setView(saved);
  assert.deepEqual(viewer.render().rgba, turned);
  viewer.delete();
});

test("commands select, edit and resize a selection", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 120, height: 90, outline: { width_pixels: 0 } });
  assert.equal(viewer.run("select tips, name P"), 'selection "tips" defined with 15 atoms\n');
  assert.equal(viewer.countAtoms("tips and resi 5"), 1);
  viewer.run("deselect; as spheres; color #0000ff, resi 5");
  const before = viewer.render().rgba;
  viewer.run("set sphere_scale, 0.4, resi 5");
  assert.notDeepEqual(viewer.render().rgba, before);
  assert.throws(() => viewer.run("sing"), /unknown command 'sing'.*select/);
  assert.throws(() => viewer.run("color red, resi"), /color: /);
  viewer.delete();
});

test("a click selects the residue under it; the background clears", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 120, height: 90, outline: { width_pixels: 0 } });
  viewer.run("as spheres");
  const { rgba, width } = viewer.render();
  const drawn = [];
  for (let i = 0; i < rgba.length; i += 4) if (rgba[i] !== 255) drawn.push(i / 4);
  const middle = drawn[Math.floor(drawn.length / 2)];
  const label = viewer.click(middle % width, Math.floor(middle / width));
  assert.match(label, /^\/[ACGU]`\d+\/\S+$/);
  assert.ok(viewer.countAtoms("sele") > 15, "a whole residue");
  assert.equal(viewer.click(0, 0), "");
  viewer.delete();
});

test("frames step and wrap; PDB IDs become RCSB addresses", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 64, height: 64 });
  viewer.addFrames(junction);
  viewer.addFrames(junction);
  assert.equal(viewer.frameCount, 3);
  const seen = [];
  viewer.onFrame = (frame) => seen.push(frame);
  viewer.setFrame(2);
  viewer.setFrame(3);
  viewer.setFrame(-1);
  assert.deepEqual(seen, [2, 0, 2]);
  assert.equal(rcsbUrl(" 1Y26 "), "https://files.rcsb.org/download/1y26.cif");
  assert.throws(() => rcsbUrl("riboswitch"), /not a PDB ID/);
  viewer.delete();
});

test("frame time", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 800, height: 600 });
  for (const quality of ["full", "fast"]) {
    const start = performance.now();
    for (let frame = 0; frame < 30; ++frame) {
      viewer.core.rotate(0, 5, 0);
      viewer.core.render(quality === "fast");
    }
    console.log(`${quality} 800x600 frame: ${((performance.now() - start) / 30).toFixed(1)} ms`);
  }
  viewer.delete();
});
