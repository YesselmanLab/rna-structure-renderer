/**
 * Drives examples/viewer.html in headless Chrome with random mouse, key and
 * API input, and reports uncaught errors, freezes and broken state. Chrome
 * gets a throwaway profile, which is deleted when the run ends, however it
 * ends.
 *
 *   python3 -m http.server 8795        # in the repository root
 *   node js/browser-stress.mjs SEED STEPS [PAGE_URL]
 *
 * Exit status 0 = no problem found. LIMIT_MS caps the run (default 100 s).
 */
import { spawn } from "node:child_process";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const [seedText = "1", stepsText = "400", pageUrl = "http://localhost:8795/examples/viewer.html"] = process.argv.slice(2);
const profile = mkdtempSync(join(tmpdir(), "rna-render-chrome-"));
const port = 9333 + Number(seedText);
const chrome = spawn("/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
  ["--headless=new", `--remote-debugging-port=${port}`, `--user-data-dir=${profile}`, "--no-first-run",
   "--disable-extensions", "--disable-background-networking", "--disable-component-update", "--window-size=1300,950", "about:blank"],
  { stdio: "ignore" });
const cleanUp = () => { try { chrome.kill("SIGKILL"); } catch {} try { rmSync(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }); } catch {} };
process.on("exit", cleanUp);
process.on("SIGINT", () => process.exit(130)); process.on("SIGTERM", () => process.exit(143));
setTimeout(() => { console.log("TIME LIMIT reached"); process.exit(4); }, Number(process.env.LIMIT_MS ?? 100000)).unref();

const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
let target = null;
for (let i = 0; i < 50 && target === null; i += 1) {
  await sleep(200);
  try { target = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((t) => t.type === "page"); } catch {}
}
if (!target) { console.log("Chrome did not start"); process.exit(2); }
const socket = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((r) => socket.addEventListener("open", r));
let pausedAt = null; let lastState = "";
let nextId = 0; const waiting = new Map(); const problems = []; const trace = [];
socket.addEventListener("message", (event) => {
  const message = JSON.parse(event.data);
  if (message.id !== undefined) { waiting.get(message.id)?.(message); waiting.delete(message.id); return; }
  if (message.method === "Runtime.exceptionThrown") {
    const d = message.params.exceptionDetails;
    const frames = (d.stackTrace?.callFrames ?? []).slice(0, 6).map((f) => `${f.functionName || "?"}@${f.url.split("/").pop()}:${f.lineNumber + 1}`).join(" < ");
    problems.push(`UNCAUGHT ${d.exception?.description?.slice(0, 400) ?? d.text} [${frames}] | after: ${trace.slice(-6).join(" ; ")}`);
  }
  if (message.method === "Runtime.consoleAPICalled" && message.params.type === "error") {
    problems.push(`console.error ${message.params.args.map((a) => a.value ?? a.description).join(" ").slice(0, 300)} | after: ${trace.slice(-6).join(" ; ")}`);
  }
  if (message.method === "Debugger.paused") { pausedAt = message.params.callFrames.slice(0, 10).map((f) => `${f.functionName || "?"}@${f.url.split("/").pop()}:${f.location.lineNumber + 1}`).join(" < "); }
  if (message.method === "Inspector.targetCrashed") { problems.push(`TAB CRASHED after: ${trace.slice(-8).join(" ; ")}`); finish(); }
});
const send = (method, params = {}) => new Promise((resolve) => { const id = ++nextId; waiting.set(id, resolve); socket.send(JSON.stringify({ id, method, params })); });
const evaluate = async (expression) => {
  const reply = await send("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true });
  if (reply.result?.exceptionDetails) return { threw: reply.result.exceptionDetails.exception?.description?.slice(0, 300) ?? "?" };
  return { value: reply.result?.result?.value };
};
await send("Runtime.enable"); await send("Page.enable"); await send("Inspector.enable");
await send("Page.navigate", { url: pageUrl });
for (let i = 0; i < 60; i += 1) { await sleep(250); if ((await evaluate("!!(window.viewer && viewer.summary().atoms > 0)")).value) break; }

let state = Number(seedText) * 2654435761 % 4294967296;
const random = () => { state = (state * 1664525 + 1013904223) % 4294967296; return state / 4294967296; };
const pick = (list) => list[Math.floor(random() * list.length)];
const between = (low, high) => low + random() * (high - low);
const selections = ["all", "resi 1-20", "chain A", "name P", "not hydro", "byres name P around 6", "sele", "first", "nobody", "resi", "((", "all within 1e30 of name P", "organic", "polymer.nucleic", "bychain resi 3", "elem C and not resi 5-40", ""];
const reps = ["cartoon", "sticks", "spheres", "ball_and_stick", "lines", "everything", "wobble"];
const colors = ["red", "#ff8800", "chain", "element", "rainbow", "value", "blurple", "#12", ""];
const commands = () => pick([
  `color ${pick(colors)}, ${pick(selections)}`, `show ${pick(reps)}, ${pick(selections)}`, `hide ${pick(reps)}, ${pick(selections)}`,
  `as ${pick(reps)}, ${pick(selections)}`, `select ${pick(selections)}`, `select part, ${pick(selections)}`, `zoom ${pick(selections)}`,
  `orient ${pick(selections)}`, "reset", "undo", "redo", "deselect", `delete ${pick(["sele", "part", "copy", "nobody"])}`,
  `remove ${pick(selections)}`, `disable ${pick(selections)}`, `enable ${pick(selections)}`,
  `set ${pick(["fog", "supersample", "stick_radius", "outline.width_pixels", "field_of_view_degrees", "layout", "projection", "background", "ambient_occlusion.strength", "pick_level", "width", "nothing"])}, ${pick(["0", "1", "2", "0.5", "nan", "-3", "1e9", "grid", "overlay", "perspective", "orthographic", "#000000", "white", "chain", "atom", "residue", ""])}`,
  `translate [${between(-30, 30).toFixed(1)}, ${between(-30, 30).toFixed(1)}, 0], ${pick(["copy", "two-way-junction", "nobody", ""])}`,
  `rotate ${pick(["x", "y", "z", "w"])}, ${between(-200, 200).toFixed(0)}, ${pick(["copy", "", "nobody"])}`, `turn ${pick(["x", "y", "z"])}, ${between(-200, 200).toFixed(0)}`,
  `frame ${pick(["1", "2", "0", "99", "x"])}`, "nonsense 1, 2",
]);
let box = { x: 300, y: 60, w: 600, h: 500 };
const readBox = async () => { const r = (await evaluate("(() => { const r = document.getElementById('canvas').getBoundingClientRect(); return { x: r.x, y: r.y, w: r.width, h: r.height }; })()")).value; if (r && r.w > 2 && r.h > 2) box = r; };
const point = () => ({ x: Math.round(box.x + between(-20, box.w + 20)), y: Math.round(box.y + between(-20, box.h + 20)) });
const mouse = (type, at, extra = {}) => send("Input.dispatchMouseEvent", { type, x: at.x, y: at.y, button: "none", ...extra });
const MODS = { none: 0, alt: 1, ctrl: 2, meta: 4, shift: 8 };
async function drag() {
  const from = point(); const button = pick(["left", "left", "left", "right", "middle"]); const modifiers = MODS[pick(["none", "none", "shift", "alt", "ctrl", "meta"])];
  const buttons = { left: 1, right: 2, middle: 4 }[button];
  trace.push(`drag ${button} mods ${modifiers} from ${from.x},${from.y}`);
  await mouse("mousePressed", from, { button, buttons, clickCount: 1, modifiers });
  const moves = 1 + Math.floor(random() * 8);
  for (let i = 0; i < moves; i += 1) await mouse("mouseMoved", point(), { button, buttons, modifiers });
  if (random() < 0.1) { trace.push("…released outside"); await mouse("mouseReleased", { x: 5, y: 940 }, { button, modifiers, clickCount: 1 }); return; }
  if (random() < 0.05) { trace.push("…never released"); return; }
  await mouse("mouseReleased", point(), { button, modifiers, clickCount: 1 });
}
async function key(keyName, code, modifiers = 0, vk = 0) {
  trace.push(`key ${keyName} mods ${modifiers}`);
  await send("Input.dispatchKeyEvent", { type: "keyDown", key: keyName, code, modifiers, windowsVirtualKeyCode: vk });
  await send("Input.dispatchKeyEvent", { type: "keyUp", key: keyName, code, modifiers, windowsVirtualKeyCode: vk });
}
const page = async (label, expression) => { trace.push(label); const r = await evaluate(`(async () => { try { ${expression} } catch (e) { if (!(e instanceof Error) || !e.message || e.constructor.name !== "Error") return "BAD " + e?.constructor?.name + ": " + (e?.message ?? e); } return "ok"; })()`); if (r.threw || String(r.value).startsWith("BAD")) problems.push(`${label} -> ${r.threw ?? r.value}`); };
const actions = [
  [14, drag],
  [6, async () => { const at = point(); trace.push(`click ${at.x},${at.y}`); await mouse("mousePressed", at, { button: "left", buttons: 1, clickCount: 1 }); await mouse("mouseReleased", at, { button: "left", clickCount: 1 }); }],
  [3, async () => { const at = point(); trace.push("dblclick"); for (const n of [1, 2]) { await mouse("mousePressed", at, { button: "left", buttons: 1, clickCount: n }); await mouse("mouseReleased", at, { button: "left", clickCount: n }); } }],
  [8, async () => { const at = point(); trace.push("hover"); await mouse("mouseMoved", at); }],
  [6, async () => { const at = point(); const deltaY = pick([-2000, -120, -3, 3, 120, 2000, 1e7]); trace.push(`wheel ${deltaY}`); await mouse("mouseWheel", at, { deltaX: 0, deltaY, modifiers: MODS[pick(["none", "none", "ctrl", "shift"])] }); }],
  [3, () => key("g", "KeyG", 0, 71)],
  [4, () => key("z", "KeyZ", pick([MODS.meta, MODS.ctrl, MODS.meta | MODS.shift, MODS.ctrl | MODS.shift]), 90)],
  [1, () => key("y", "KeyY", MODS.ctrl, 89)],
  [16, async () => { const c = commands(); await page(`run ${c}`, `viewer.run(${JSON.stringify(c)});`); }],
  [3, async () => { const c = commands(); trace.push(`command box: ${c}`); await evaluate(`(() => { const f = document.getElementById('command'); document.getElementById('command-text').value = ${JSON.stringify(c)}; f.requestSubmit(); })()`); }],
  [3, () => page("add copy", `viewer.addStructure(window.__text ??= await (await fetch(${JSON.stringify(new URL("../core/tests/data/two-way-junction.pdb", pageUrl).href)})).text(), "copy");`)],
  [1, () => page("load hairpin", `viewer.loadStructure(window.__hair ??= await (await fetch(${JSON.stringify(new URL("../core/tests/data/small-hairpin-two-models.cif", pageUrl).href)})).text(), "hairpin");`)],
  [2, () => page("delete an object", `const o = viewer.summary().objects; if (o.length > 1) viewer.deleteNamed(o[${Math.floor(random() * 5)} % o.length].name);`)],
  [3, async () => { const w = pick([0, 1, 3, 40, 300, 700, 1100, 2500]); const h = pick([0, 1, 2, 50, 400, 650, 1800]); trace.push(`stage ${w}x${h}`); await evaluate(`(() => { const s = document.getElementById('stage'); s.style.width='${w}px'; s.style.height='${h}px'; })()`); await sleep(60); await readBox(); }],
  [1, async () => { trace.push("stage hidden and back"); await evaluate("document.getElementById('stage').style.display='none'"); await sleep(50); await evaluate("document.getElementById('stage').style.display=''"); }],
  [2, async () => { const id = pick(["grid", "move", "add"]); trace.push(`toggle #${id}`); await evaluate(`document.getElementById('${id}').click()`); }],
  [2, async () => { trace.push("undo/redo button"); await evaluate(`document.getElementById('${pick(["undo", "redo"])}').click()`); }],
  [2, async () => { trace.push("play button"); await evaluate("document.getElementById('play').click()"); }],
  [2, () => page("layout", `viewer.setLayout(${JSON.stringify(pick(["grid", "overlay"]))});`)],
  [2, () => page("shapes", `viewer.setShapes("g", ${JSON.stringify(pick([{}, { spheres: [{ center: [0, 0, 0], radius: 3, tag: 1 }] }, { cylinders: [{ start: [0, 0, 0], end: [0, 0, 0], radius: 1 }] }, { cones: [{ base: [1, 1, 1], tip: [1, 1, 1], radius: 0 }] }, { triangles: [{ a: [0, 0, 0], b: [0, 0, 0], c: [0, 0, 0] }] }]))});`)],
  [2, () => page("settings", `viewer.setSettings(${JSON.stringify(pick([{ supersample: 1 }, { supersample: 4 }, { projection: "perspective", field_of_view_degrees: 120 }, { outline: { width_pixels: 16 } }, { ambient_occlusion: { radius: 1000, strength: 10 } }, { fog: 1 }, {}]))});`)],
  [1, async () => { trace.push("idle 3.2 s (memory release)"); await sleep(3200); }],
  [2, () => page("add protein", `viewer.addStructure(window.__prot ??= await (await fetch(${JSON.stringify(new URL("../core/tests/data/ubiquitin-backbone.pdb", pageUrl).href)})).text(), "protein");`)],
  [3, async () => { const c = `set ${pick(["transparency", "ribbon_width"])}, ${pick(["0", "0.5", "1", "3", "-1"])}, ${pick(["all", "protein", "copy", "resi 1-30", ""])}`; await page(`run ${c}`, `viewer.run(${JSON.stringify(c)});`); }],
  [2, () => page("rings", `viewer.setShapes("rings", { rings: [{ center: [0, 0, 0], axis: [${between(-1, 1).toFixed(2)}, 1, 0], radius: ${pick([0, 3, 15, 400])}, thickness: 0.3, color: "${pick(["#ff000080", "red", "#00ff0000"])}", degrees: ${pick([360, 90, 1])}, tag: 3 }] });`)],
  [2, () => page("colorResidues + unproject", `const n = viewer.summary().objects.reduce((t, o) => t + o.chains.reduce((u, c) => u + c.residues, 0), 0); viewer.colorResidues(Array.from({ length: n }, (_, i) => ["red", "", "#00ff00", "chain"][i % 4])); const p = viewer.project([1, 2, 3]); const q = viewer.unproject(p.column, p.row, p.depth); if (n > 0 && Math.abs(q[0] - 1) > 0.05) throw new TypeError("unproject drifted " + q); viewer.settle();`)],
];
const weights = actions.reduce((sum, [w]) => sum + w, 0);
const steps = Number(stepsText);
let finished = false;
async function check(step) {
  await sleep(40);
  const r = await evaluate(`(async () => { await new Promise((r) => requestAnimationFrame(() => requestAnimationFrame(r))); const c = document.getElementById('canvas'); const s = viewer.summary(); const f = viewer.frameMs; const bad = [];
    if (!(Number.isFinite(f.full) && Number.isFinite(f.fast))) bad.push('frameMs ' + JSON.stringify(f));
    if (c.width < 1 || c.height < 1 || c.width > 16384) bad.push('canvas ' + c.width + 'x' + c.height);
    if (viewer.countAtoms('all') !== s.atoms) bad.push('summary atoms');
    if (!Array.isArray(viewer.gridCells())) bad.push('gridCells');
    viewer.getView().forEach((n) => { if (!Number.isFinite(n)) bad.push('view not finite'); });
    viewer.pickAt(c.width / 2, c.height / 2); JSON.stringify(viewer.getSettings());
    return bad.join(', '); })()`);
  lastState = (await evaluate("JSON.stringify({ settings: viewer.getSettings(), view: viewer.getView(), objects: viewer.summary().objects.map((o) => [o.name, o.atoms, viewer.objectPlacement(o.name)]), size: [canvas.width, canvas.height] })")).value ?? lastState;
  if (r.threw || r.value) problems.push(`check at step ${step}: ${r.threw ?? r.value} | after: ${trace.slice(-8).join(" ; ")}`);
}
function finish() {
  if (finished) return; finished = true;
  const unique = [...new Set(problems)];
  console.log(`seed ${seedText}: ${trace.length} actions, ${unique.length} problem(s)`);
  for (const line of unique.slice(0, 12)) console.log("  " + line.slice(0, 6000));
  process.exit(unique.length ? 1 : 0);
}
await readBox();
for (let step = 0; step < steps && problems.length < 8; step += 1) {
  let roll = random() * weights;
  const action = actions.find(([w]) => (roll -= w) < 0)[1];
  let isDone = false;
  await Promise.race([action().then(() => { isDone = true; }), sleep(8000)]);
  if (!isDone) {
    const alive = await Promise.race([evaluate("JSON.stringify({ms: viewer.frameMs, size: [canvas.width, canvas.height], layout: viewer.layout, atoms: viewer.summary().atoms, playing: viewer.isPlaying})"), sleep(5000).then(() => ({ value: "PAGE NOT ANSWERING" }))]);
    send("Debugger.enable"); send("Debugger.pause"); await sleep(4000);
    problems.push(`STACK ${pausedAt} || STATE ${lastState}`);
    problems.push(`HUNG over 8 s; page says ${alive.value ?? alive.threw} | after: ${trace.slice(-5).join(" ; ")}`);
    break;
  }
  if (step % 10 === 9) await check(step);
}
await check(steps);
const heap = await evaluate("performance.memory ? Math.round(performance.memory.usedJSHeapSize / 1e6) : -1");
console.log(`JS heap ${heap.value} MB`);
finish();
