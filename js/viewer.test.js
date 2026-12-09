// Run with: node --test   (after ./build.sh)
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { test } from "node:test";

import { createViewer, defaultSettings, objectNameOf, rcsbUrl } from "./index.js";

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
  assert.match(label, /^structure\/\/[ACGU]`\d+\/\S+$/);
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
  viewer.on("frame", (frame) => seen.push(frame));
  viewer.setFrame(2);
  viewer.setFrame(3);
  viewer.setFrame(-1);
  assert.deepEqual(seen, [2, 0, 2]);
  assert.equal(rcsbUrl(" 1Y26 "), "https://files.rcsb.org/download/1y26.cif");
  assert.throws(() => rcsbUrl("riboswitch"), /not a PDB ID/);
  viewer.delete();
});

test("structures are objects that add, hide, move and go", async () => {
  const viewer = await createViewer();
  let changes = 0;
  viewer.on("change", () => { changes += 1; });
  assert.equal(viewer.loadStructure(junction, objectNameOf("models/junction.pdb")), "junction");
  assert.equal(viewer.addStructure(junction, "junction"), "junction_2");
  assert.equal(changes, 2, "each edit is announced");
  viewer.setSettings({ width: 120, height: 90, projection: "orthographic" });
  viewer.run("as spheres");
  assert.equal(viewer.countAtoms("junction_2"), 539, "an object's name selects it");

  const summary = viewer.summary();
  assert.deepEqual(summary.objects.map((object) => object.name), ["junction", "junction_2"]);
  const [row] = summary.objects[1].chains;
  assert.equal(row.sequence, "GGGAAAUCCGGACACCC");
  assert.equal(viewer.countAtoms(row.select), row.atoms, "a row's selection is that row");

  const both = viewer.render().rgba;
  viewer.setVisible("junction_2", false);
  assert.equal(viewer.summary().objects[1].hidden_atoms, 539);
  viewer.setVisible("junction_2", true);
  assert.deepEqual(viewer.render().rgba, both, "shown again exactly as it looked");

  const atom = viewer.pickAt(60, 45).position;
  const onImage = viewer.project(atom);
  assert.ok(Math.abs(onImage.column - 60.5) < 3 && Math.abs(onImage.row - 45.5) < 3,
            "project gives the pixel an atom is drawn at");
  assert.equal(onImage.x, onImage.column, "and, with no canvas, the same in CSS pixels");
  viewer.moveObject("junction_2", 30, 0);
  assert.notDeepEqual(viewer.render().rgba, both, "a moved object is drawn elsewhere");
  const placement = viewer.objectPlacement("junction_2");
  assert.equal(placement.length, 12);
  assert.ok(placement[3] > 0, "it moved to the right");
  viewer.setObjectPlacement("junction_2", [1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0]);
  assert.deepEqual(viewer.render().rgba, both, "and can be put back");
  assert.throws(() => viewer.moveObject("nobody", 1, 1), /no object 'nobody'.*junction_2/);

  // A tagged ball in front of the atom at the middle of the image.
  const inFront = [atom[0], atom[1], atom[2] + 100];
  viewer.setShapes("markers", { spheres: [{ center: inFront, radius: 8, color: "#00ff00", tag: 4 }] });
  assert.deepEqual(viewer.pickAt(60, 45), { kind: "shape", group: "markers", tag: 4 });
  assert.throws(() => viewer.setShapes("markers", { cubes: [] }), /cubes.*valid here.*spheres/);
  viewer.setShapes("markers", {});

  viewer.deleteNamed("junction_2");
  assert.deepEqual(viewer.summary().objects.map((object) => object.name), ["junction"]);
  assert.throws(() => viewer.on("clack", () => {}), /not an event.*click/);
  viewer.delete();
});

test("the pointer marks what it is on and a click takes a whole chain", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 120, height: 90, outline: { width_pixels: 0 }, pick_level: "chain" });
  viewer.run("as spheres");
  const plain = viewer.render().rgba;
  const info = viewer.pickAt(60, 45);
  assert.equal(info.kind, "atom");
  assert.equal(info.object, "structure");
  assert.ok(viewer.core.hover(60, 45), "reaching an atom is a change");
  assert.ok(!viewer.core.hover(60, 45), "staying on it is not");
  assert.notDeepEqual(viewer.render().rgba, plain, "the mark is drawn");
  viewer.clearHover();
  assert.deepEqual(viewer.render().rgba, plain, "and goes away");
  viewer.click(60, 45);
  assert.equal(viewer.countAtoms("sele"), 539, "pick level chain");
  assert.deepEqual(viewer.summary().selections, { sele: 539 });
  viewer.delete();
});

test("edits undo, a box selects and the grid gives each structure a cell", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction, "left");
  viewer.addStructure(junction, "right");
  viewer.setSettings({ width: 400, height: 200 });
  viewer.color("red", "left");
  assert.equal(viewer.remove("right"), 539);
  assert.ok(viewer.undo(), "removing is undone");
  assert.equal(viewer.countAtoms("right"), 539);
  assert.ok(viewer.redo() && !viewer.redo(), "and redone, once");
  viewer.undo();
  const placement = viewer.objectPlacement("right");
  viewer.saveUndoPoint();
  viewer.moveObject("right", 30, 0);
  viewer.moveObject("right", 30, 0);
  assert.ok(viewer.undo(), "a whole move is one step");
  assert.deepEqual(viewer.objectPlacement("right"), placement);

  assert.equal(viewer.layout, "overlay");
  assert.deepEqual(viewer.gridCells(), []);
  viewer.setLayout("grid");
  assert.deepEqual(viewer.gridCells().map((cell) => [cell.name, cell.left, cell.width]),
    [["left", 0, 200], ["right", 200, 200]]);
  assert.equal(viewer.render().rgba.length, 400 * 200 * 4);
  assert.equal(viewer.pickAt(300, 100).object, "right", "a cell picks its own structure");
  assert.equal(viewer.selectBox(0, 0, 199, 199), 539, "a box takes what its cell shows");
  assert.equal(viewer.countAtoms("sele and right"), 0);
  viewer.delete();
});

test("bad input is an Error with a message, never a crash", async () => {
  const viewer = await createViewer();
  viewer.loadStructure(junction);
  viewer.setSettings({ width: 80, height: 60 });
  const refused = [
    () => viewer.zoom(NaN),
    () => viewer.rotate(Infinity, 0),
    () => viewer.setView([1, 2]),
    () => viewer.setObjectPlacement("structure", [1, 2, 3]),
    () => viewer.setSettings({ width: 16384, height: 16384, supersample: 4 }),
    () => viewer.run(`select ${"(".repeat(20000)}all${")".repeat(20000)}`),
    () => viewer.setSettings(JSON.parse("[".repeat(3000) + "]".repeat(3000))),
    () => viewer.setShapes("far", { spheres: [{ center: [0, 0, 0], radius: 1e30 }] }),
  ];
  for (const call of refused) assert.throws(call, (error) => error.message.length > 10, String(call));
  viewer.addStructure(junction, "modèle β");
  assert.deepEqual(viewer.summary().objects.map((object) => object.name), ["structure", "mod__le___"]);
  viewer.core.releaseBuffers();
  assert.equal(viewer.render().rgba.length, 80 * 60 * 4, "it draws after all of that");
  viewer.delete();
});

test("what an application with its own mouse needs", async () => {
  const viewer = await createViewer(null, { controls: false });
  viewer.loadStructure(junction, "piece");
  viewer.setSettings({ width: 200, height: 150 });
  const at = viewer.project([3, -2, 5]);
  const back = viewer.unproject(at.column, at.row, at.depth);
  [3, -2, 5].forEach((value, i) => assert.ok(Math.abs(back[i] - value) < 1e-3, "unproject reverses project"));

  const residues = viewer.summary().objects[0].chains.reduce((sum, chain) => sum + chain.residues, 0);
  viewer.colorResidues(Array.from({ length: residues }, (_, i) => (i % 2 ? "#ff0000" : "")), "piece");
  assert.throws(() => viewer.colorResidues(["red"], "piece"), /1 colors for/);
  assert.ok(viewer.undo(), "many colors are one undo step");

  viewer.run("set transparency, 0.6, piece");
  viewer.setShapes("gizmo", {
    rings: [{ center: [0, 0, 0], axis: [0, 0, 1], radius: 12, thickness: 0.3, color: "#ff8800", tag: 9 }],
    spheres: [{ center: [0, 0, 0], radius: 4, color: "#00aaff80" }],
  });
  const ring = viewer.project([12, 0, 0]);
  assert.equal(viewer.pickAt(Math.round(ring.column), Math.round(ring.row)).tag, 9, "a ring is clicked like any shape");
  assert.equal(viewer.render().rgba.length, 200 * 150 * 4);
  viewer.settle(); // without a canvas there is nothing to draw, and no error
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
