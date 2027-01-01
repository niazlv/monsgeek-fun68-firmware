// Tests for app/light.js (the «Свет» tab): program bytes, `fx json`, the command line, the demo console model,
// and the JS copy of the effect table checked against the real engine (app/fx.wasm). Run: node tools/light_test.mjs
import assert from "node:assert/strict";
import fs from "node:fs";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const app = path.join(here, "..", "app");
const L = createRequire(import.meta.url)(path.join(app, "light.js"));
const wasmBytes = fs.readFileSync(path.join(app, "fx.wasm"));
const engine = async () => {
  const { instance } = await WebAssembly.instantiate(wasmBytes, {});
  instance.exports.fx_wasm_init();
  return instance.exports;
};

let passed = 0, failed = 0;
async function test(name, fn) {
  try { await fn(); passed++; console.log("ok   " + name); }
  catch (e) { failed++; console.log("FAIL " + name + "\n     " + (e && e.message ? e.message.split("\n").join("\n     ") : e)); }
}
let seed = 12345;
const rnd = () => ((seed = (seed * 1103515245 + 12345) >>> 0) >>> 16) & 255;

await test("program bytes: decode -> encode is lossless (presets + 3000 random)", () => {
  for (const [id, p] of L.PRESETS) assert.deepEqual(L.encodeProg(L.decodeProg(p)), p, "preset " + id);
  for (let n = 0; n < 3000; n++) {
    const p = Array.from({ length: 8 }, rnd);
    assert.deepEqual(L.encodeProg(L.decodeProg(p)), p, L.progHex(p));
  }
});

await test("program bytes: fields as fx.h describes them", () => {
  const d = L.decodeProg(L.PRESET_OF[47]); /* X, CONST, 16, 0, 0, FIELD|FLOOR(3), RIPPLE|FADE(5), TOP|C2 */
  assert.deepEqual([d.field, d.back, d.wave, d.opt, d.scale, d.hue, d.floor, d.react, d.fade, d.how, d.c2, d.presshue, d.forced],
    [L.FXF.X, false, L.FXW.CONST, 0, 16, L.FXH.FIELD, 3, L.FXR.RIPPLE, 5, L.FXM.TOP, true, false, 0]);
  const p9 = L.decodeProg(L.PRESET_OF[9]);
  assert.equal(p9.field, L.FXF.MIRX);
  assert.equal(p9.back, true);
  const p4 = L.decodeProg(L.PRESET_OF[4]);
  assert.equal(p4.opt, L.FXO.AXIS4);
  assert.equal(L.decodeProg(L.PRESET_OF[38]).forced, L.FXP.FIRE + 2);
  assert.equal(L.decodeProg(L.PRESET_OF[13]).forced, 15);
  const own = { field: 5, back: true, wave: 4, opt: 1, scale: 40, rate: 20, width: 90, hue: 3, floor: 2, react: 3, fade: 7,
                how: 1, c2: true, presshue: true, forced: 4 };
  const b = L.encodeProg(own);
  assert.equal(L.progHex(b), "851428145A23734D");
  assert.deepEqual(L.hexProg("851428145a23734d"), b);
  assert.equal(L.hexProg("85142814"), null);
  assert.equal(L.hexProg("zz1428145A237D4D"), null);
});

await test("white balance switch: `v` bit 4, offered only to a firmware that says so in `vm`", () => {
  const line = (v, vm) => [`{"e":1,"s":96,"b":96,"o":0,"m":0,"p":1,"l":0,"lf":5,"v":${v},"c":["FFFFFF","0078FF","000000"],"u":[],"on":1${vm}}`];
  const a = L.parseFxJson(line(4, ',"vm":7')), b = L.parseFxJson(line(0, ""));
  assert.equal(a.look.over, L.FXV.RAW);
  assert.ok(a.overMask & L.FXV.RAW);
  assert.ok(!(b.overMask & L.FXV.RAW), "1.0.1 would answer with an error");
  assert.equal(L.lookCmd({ ...b.look, over: L.FXV.RAW }, b.look), "fx v 4");
});

await test("fx json: parsed into the look, the user's programs and on", () => {
  const lines = ['{"e":37,"s":96,"b":160,"o":2,"m":4,"p":9,"l":14,"lf":5,"v":3,"c":["FFFFFF","0078FF","000000"],' +
                 '"u":["01081804000300A0","0007100600300000","0100100000135305","0904200C3C000000"],"on":1}'];
  const j = L.parseFxJson(lines);
  assert.deepEqual(j.look, { effect: 37, speed: 96, bright: 160, option: 2, cmode: 4, palette: 9, layer: 14, layerFade: 5,
                             c: [[255, 255, 255], [0, 120, 255], [0, 0, 0]], over: 3 });
  assert.equal(j.on, true);
  assert.equal(j.hasOver, true);
  const old = L.parseFxJson(['{"e":4,"s":96,"b":96,"o":0,"m":0,"p":1,"l":0,"lf":5,"c":["FFFFFF","0078FF","000000"]}']);
  assert.equal(old.hasOver, false, "firmware before the hint / errors layers");
  assert.equal(old.look.over, 0);
  assert.equal(L.parseFxJson(['{"e":1,"v":9}']).look.over, 0, "out of range -> 0");
  assert.equal(j.user.length, 4);
  assert.deepEqual(j.user[0], [0x01, 0x08, 0x18, 0x04, 0x00, 0x03, 0x00, 0xA0]);
  assert.equal(L.parseFxJson(["fx json", "ok"]), null);
  assert.equal(L.parseFxJson(['{"e":1,"s":96']), null, "torn line");
  assert.equal(L.parseFxJson(['{"e":1}']).user, null, "no programs");
  assert.deepEqual(L.parseFxJson(['{"e":1,"c":["GG0000"]}']).look.c[0], [255, 255, 255], "bad colour -> default");
});

await test("command line: the whole look, only what changed, nothing", () => {
  const a = L.cloneLook(L.DEFAULT_LOOK);
  assert.equal(L.lookCmd(a), "fx e 0 s 96 b 96 o 0 m 0 p 1 l 0 lf 5 v 0 c1 FFFFFF c2 0078FF c3 000000");
  const b = L.cloneLook(a);
  b.effect = 4; b.option = 3; b.c[2] = [16, 0, 32];
  assert.equal(L.lookCmd(b, a), "fx e 4 o 3 c3 100020");
  assert.equal(L.lookCmd({ ...b, over: L.FXV.HINT | L.FXV.ERRORS, layer: 15 }, b), "fx l 15 v 3");
  assert.equal(L.lookCmd(b, b), "");
  const big = { effect: 255, speed: 255, bright: 255, option: 99, cmode: 77, palette: 55, layer: 33, layerFade: 22, over: 99,
                c: [[255, 255, 255], [255, 255, 255], [255, 255, 255]] };
  const line = L.lookCmd(big);
  assert.equal(line, "fx e 255 s 255 b 255 o 15 m 4 p 9 l 16 lf 15 v 7 c1 FFFFFF c2 FFFFFF c3 FFFFFF", "clamped to light.c's limits");
  assert.ok(line.length <= 95, "fits the serial console's 96-byte line: " + line.length);
});

await test("demo model: commands round-trip through the firmware's parser", () => {
  const m = L.makeModel();
  const look = { effect: 42, speed: 160, bright: 40, option: 2, cmode: 2, palette: 7, layer: 13, layerFade: 9,
                 c: [[1, 2, 3], [250, 128, 0], [0, 0, 16]], over: 2 };
  const r = m.exec(L.lookCmd(look));
  assert.ok(r.ok, r.error);
  assert.deepEqual(L.parseFxJson(r.lines).look, look);
  const r2 = m.exec(L.lookCmd({ ...look, speed: 48, c: [look.c[0], look.c[1], [9, 9, 9]] }, look));
  assert.equal(L.parseFxJson(r2.lines).look.speed, 48);
  assert.deepEqual(L.parseFxJson(r2.lines).look.c[2], [9, 9, 9]);
  assert.equal(L.parseFxJson(m.exec("fx 99").lines).look.effect, 0, "no such effect -> off, like light.c");
  assert.equal(L.parseFxJson(m.exec("fx 13").lines).look.effect, 13);
  m.exec("fx e 47");
  assert.equal(L.parseFxJson(m.exec("fx next").lines).look.effect, 48);
  m.exec("fx e 59");
  assert.equal(L.parseFxJson(m.exec("fx next").lines).look.effect, 64);
  assert.equal(L.parseFxJson(m.exec("fx prev").lines).look.effect, 59);
  assert.equal(m.exec("fx o 16").ok, false);
  assert.equal(m.exec("fx l 16").ok, true); /* 01.01.2027: the app stopped at 15 and lost this layer */
  assert.equal(m.exec("fx l 17").ok, false);
  assert.equal(m.exec("fx v 4").ok, true);
  assert.equal(m.exec("fx v 8").ok, false);
  const off = L.parseFxJson(m.exec("fx e 0 v 1").lines);
  assert.deepEqual([off.look.effect, off.look.over, off.on], [0, 1, true], "the hint alone keeps the light on, like light_on()");
  assert.equal(L.parseFxJson(m.exec("fx v 0").lines).on, false);
  assert.ok(m.exec("fx leds").lines[0].startsWith("leds "));
  assert.equal(m.exec("fx e 1 x").ok, false);
  assert.equal(m.exec("fx c1 12345").ok, false);
  assert.equal(m.exec("stats json").ok, false);
  const u = m.exec("fx user 2 851428145A23734D");
  assert.equal(L.parseFxJson(u.lines).user[2].map((x) => x.toString(16).padStart(2, "0")).join("").toUpperCase(), "851428145A23734D");
  assert.equal(m.exec("fx user 4 851428145A23734D").ok, false);
});

await test("demo model: pictures", () => {
  const m = L.makeModel();
  assert.ok(m.exec("fx pic 1 fill 102030").ok);
  assert.ok(m.exec("fx pic 1 5 FF0000").ok);
  const p = L.parsePic(m.exec("fx pic 1").lines);
  assert.equal(p.length, 204);
  assert.deepEqual(Array.from(p.subarray(15, 18)), [255, 0, 0]);
  assert.deepEqual(Array.from(p.subarray(0, 3)), [16, 32, 48]);
  assert.equal(L.picHex(p).length, 408);
  assert.equal(m.exec("fx pic 5").ok, false);
  assert.equal(m.exec("fx pic 0 68 FF0000").ok, false);
});

await test("options (Fn+[) follow the program: 4 and 42 four ways, 7/11/15 two, 13 five pictures, 24 none", () => {
  assert.deepEqual(L.optionsOf(4).labels, ["вправо", "влево", "вниз", "вверх"]);
  assert.equal(L.optionsOf(42).labels.length, 4);
  assert.deepEqual(L.optionsOf(7).labels, ["зигзагом", "по кругу"]);
  assert.deepEqual(L.optionsOf(11).labels, ["наружу", "внутрь"]);
  assert.deepEqual(L.optionsOf(15).labels, ["против часовой", "по часовой"]);
  assert.equal(L.optionsOf(13).labels.length, 5);
  assert.deepEqual(L.optionsOf(57).labels, ["два источника", "три источника", "стоячая волна", "биения"]);
  assert.equal(L.optionsOf(24), null);
  assert.equal(L.optionsOf(1), null);
  assert.equal(L.optionIndex(2, 3), 1);
  assert.equal(L.optionIndex(5, 7), 2);
});

await test("JS effect table == fx.c (each preset rendered vs the same bytes as a user effect, 12 frames, presses)", async () => {
  for (const [id, p] of L.PRESETS) {
    const x = await engine();
    const mem = () => new Uint8Array(x.memory.buffer);
    mem().set(p, x.fx_wasm_user());
    const look = (slot, e) => mem().set([e, 96, 255, 0, 1, 3, 0, 5, 255, 40, 0, 0, 120, 255, 8, 0, 16], x.fx_wasm_look(slot));
    look(0, id);
    look(1, 64);
    const depth = mem().subarray(x.fx_wasm_depth(), x.fx_wasm_depth() + 68);
    const heat = mem().subarray(x.fx_wasm_heat(), x.fx_wasm_heat() + 68);
    const pic = mem().subarray(x.fx_wasm_picture(), x.fx_wasm_picture() + 204);
    for (let i = 0; i < 68; i++) { depth[i] = (i * 37) & 255; heat[i] = (i * 91) & 255; }
    for (let i = 0; i < 204; i++) pic[i] = (i * 13) & 255;
    mem().set([200, 150, 100, 80, 60, 40, 30, 20, 10, 5, 3, 2, 1, 0, 0, 0], x.fx_wasm_audio());
    mem().set([10, 200, 30], x.fx_wasm_screen());
    for (let f = 0; f < 12; f++) {
      const t = 1000 + f * 47;
      if (f === 3) { x.fx_wasm_press(0, 33, t, 180); x.fx_wasm_press(1, 33, t, 180); }
      x.fx_wasm_render(0, t);
      const a = mem().slice(x.fx_wasm_out(), x.fx_wasm_out() + 204);
      x.fx_wasm_render(1, t);
      const b = mem().slice(x.fx_wasm_out(), x.fx_wasm_out() + 204);
      assert.deepEqual(Array.from(b), Array.from(a), `effect ${id}, frame ${f}`);
    }
  }
});

await test("JS effect table == the text of firmware/src/fx.c (catches an edit before fx.wasm is rebuilt)", () => {
  const src = fs.readFileSync(path.join(here, "..", "firmware", "src", "fx.c"), "utf8");
  const E = { FXF_: L.FXF, FXW_: L.FXW, FXO_: L.FXO, FXH_: L.FXH, FXR_: L.FXR, FXP_: L.FXP };
  const val = (expr) => expr.split("|").reduce((acc, t) => {
    t = t.trim();
    let m;
    if (/^\d+$/.test(t)) return acc | +t;
    if (t === "RAINBOW") return acc | 16;
    if (t === "PICTURE") return acc | 240;
    if (t === "FXF_BACK") return acc | 0x80;
    if (t === "FXR_ADDUP") return acc | 0x80;
    if (t === "FXM_C2") return acc | 4;
    if (t === "FXM_PRESSHUE") return acc | 8;
    if ((m = /^(OPT|FLOOR|FADE|PAL)\((\w+)\)$/.exec(t))) return acc | ((m[1] === "PAL" ? val(m[2]) + 2 : val(m[2])) << 4);
    if ((m = /^FXM_(ADD|TOP|ONLY)$/.exec(t))) return acc | L.FXM[m[1]];
    for (const [pre, tab] of Object.entries(E)) if (t.startsWith(pre) && t.slice(pre.length) in tab) return acc | tab[t.slice(pre.length)];
    throw new Error("unknown token in fx.c: " + t);
  }, 0);
  const rows = [...src.matchAll(/\{(\d+), PROG\((.*?)\)\},/g)];
  assert.ok(rows.length >= 40, "found the presets table");
  const c = rows.map(([, id, args]) => [+id, args.split(",").map(val)]);
  assert.deepEqual(c.map((r) => r[0]), L.PRESETS.map((r) => r[0]), "the same effects in the same order");
  for (const [id, p] of c) assert.deepEqual(L.PRESET_OF[id], p, "effect " + id);
});

await test("effect order (Fn+\\, next/prev) and the LED map match the engine", async () => {
  const x = await engine();
  for (const e of L.ORDER) {
    assert.equal(L.fxNext(e, 1), x.fx_wasm_next(e, 1), "next of " + e);
    assert.equal(L.fxNext(e, -1), x.fx_wasm_next(e, -1), "prev of " + e);
  }
  assert.equal(L.fxNext(30, 1), x.fx_wasm_next(30, 1), "unknown effect");
  const m = new Uint8Array(x.memory.buffer), a = x.fx_wasm_ledmap();
  const map = [0, 1, 2, 3, 4].map((g) => Array.from(m.subarray(a + 15 * g, a + 15 * g + 15)));
  assert.deepEqual(map, L.LEDMAP);
  assert.equal(Object.keys(L.LED_OF).length, 68);
  assert.deepEqual(Object.values(L.LED_OF).sort((p, q) => p - q), Array.from({ length: 68 }, (_, i) => i));
});

await test("waves: the same reach at any speed (the effect's clock), smooth in time (no key jumps by more than 40 of 255 in a 60 fps frame), every press wave adds up with the others", async () => {
  const x = await engine();
  const mem = () => new Uint8Array(x.memory.buffer);
  const lum = (o, i) => (o[3 * i] * 30 + o[3 * i + 1] * 59 + o[3 * i + 2] * 11) / 100;
  let fresh = 30; /* every run its own state: a reused one kept the last run's presses */
  const run = (slot, e, opt, cmode, secs, presses, c1 = [255, 64, 0]) => {
    slot = fresh++;
    mem().set([e, 96, 255, opt, cmode, 1, 0, 5, ...c1, 0, 120, 255, 0, 0, 0, 0, 0, 0], x.fx_wasm_look(slot));
    let prev = null, jumps = 0;
    const frames = [];
    for (let f = 0; f < secs * 60; f++) {
      const t = 1000 + Math.round(f * 1000 / 60);
      for (const [pf, led] of presses) if (pf === f) x.fx_wasm_press(slot, led, t, 180);
      x.fx_wasm_render(slot, t);
      const o = mem().slice(x.fx_wasm_out(), x.fx_wasm_out() + 204), l = Array.from({ length: 68 }, (_, i) => lum(o, i));
      if (prev) for (let i = 0; i < 68; i++) jumps += l[i] - prev[i] > 40;
      prev = l;
      frames.push(l);
    }
    return { jumps, frames };
  };
  /* 31.12: the sources moved in steps of the sine table every 50 ms and the waves jumped with them (0.19 a key a
   * second); press waves two keys long at 6 keys a second flashed by (0.29) - the stock ripple makes 0.03 */
  for (let opt = 0; opt < 4; opt++)
    for (const cm of [0, 1]) assert.equal(run(opt * 2 + cm, 57, opt, cm, 6, []).jumps, 0, `57 variant ${opt}, colour mode ${cm}`);
  const presses = Array.from({ length: 12 }, (_, k) => [k * 25, [31, 33, 37, 39, 35, 20, 24, 52][k % 8]]);
  assert.ok(run(20, 58, 0, 0, 6, presses).jumps / 68 / 6 < 0.03, "58 under presses: no more than the stock ripple");
  assert.ok(run(21, 59, 0, 0, 6, presses).jumps / 68 / 6 < 0.1, "59: drops and presses");
  for (const e of [5, 51, 58]) { /* 31.12: on real time a slow wave died before it got anywhere */
    const reach = [24, 96, 192].map((sp) => {
      const slot = fresh++;
      mem().set([e, sp, 255, 0, 0, 1, 0, 5, 255, 255, 255, 0, 0, 255, 0, 0, 0, 0, 0, 0], x.fx_wasm_look(slot));
      const lit = new Set();
      for (let f = 0; f < 60 * 12; f++) {
        const t = 1000 + Math.round(f * 1000 / 60);
        if (!f) x.fx_wasm_press(slot, 35, t, 180);
        x.fx_wasm_render(slot, t);
        const o = mem().slice(x.fx_wasm_out(), x.fx_wasm_out() + 204);
        for (let i = 0; i < 68; i++) if (lum(o, i) > 20) lit.add(i);
      }
      return [...lit].sort((a, b) => a - b).join();
    });
    assert.ok(reach[0] === reach[1] && reach[1] === reach[2], `${e}: the keys a wave reaches do not depend on the speed`);
  }
  for (const e of [5, 24, 34, 51]) assert.ok(run(25, e, 0, 0, 6, presses).jumps / 68 / 6 < 0.03, `${e} under presses`);
  /* 31.12, "interference for ALL waves": ripple, Endless, the big wave, waves meet - signed, summed */
  for (const e of [58, 5, 51, 34]) { /* 34: the splash is a wave too (the user tried it first) */
    const W = [255, 255, 255]; /* white: the light itself, not how bright orange looks */
    const one = run(22, e, 0, 0, 2, [[0, 33]], W).frames, other = run(23, e, 0, 0, 2, [[0, 37]], W).frames;
    const both = run(24, e, 0, 0, 2, [[0, 33], [0, 37]], W).frames;
    let add = 0, cancel = 0;
    for (let f = 5; f < 120; f++)
      for (let i = 0; i < 68; i++) {
        add += one[f][i] > 20 && other[f][i] > 20 && both[f][i] > Math.max(one[f][i], other[f][i]) * 1.4;
        cancel += Math.max(one[f][i], other[f][i]) > 40 && both[f][i] < Math.max(one[f][i], other[f][i]) / 3;
      }
    assert.ok(add > 10 && cancel > 0, `${e}, D and J: in step the light adds up (${add}), crest on trough it goes out (${cancel})`);
  }
});

await test("waves: four keys hammered lose no wave and do not flood the keyboard; layer 16 gets across it", async () => {
  /* 01.01.2027: 8 presses were remembered, the ninth took the place of a wave half way (224 of 255 in one frame), and
   * with room for all of them 99 % of the keys stood at full light. Layer 16 died 2.7 keys from the key */
  const x = await engine(), at = x.fx_wasm_out();
  const run = (slot, look, presses, ms) => {
    new Uint8Array(x.memory.buffer).set([look[0], 96, 255, 0, 2, 1, look[1], 5, 255, 64, 0, 0, 120, 255, 0, 0, 0, 0, 0, 0], x.fx_wasm_look(slot));
    const fr = [];
    for (let t = 1000, i = 0; t < 1000 + ms; t += 16) {
      for (; i < presses.length && presses[i][0] <= t; i++) x.fx_wasm_press(slot, presses[i][1], t, 180);
      x.fx_wasm_render(slot, t);
      fr.push(new Uint8Array(x.memory.buffer).slice(at, at + 204));
    }
    return fr;
  };
  const top = (v, i) => Math.max(v[3 * i], v[3 * i + 1], v[3 * i + 2]);
  const hammer = Array.from({ length: 80 }, (_, k) => [1000 + k * 50, [17, 20, 36, 39][k % 4]]);
  let slot = 0;
  for (const look of [[51, 0], [51, 16], [58, 0]]) {
    const fr = run(slot++, look, hammer, 4000);
    let worst = 0, full = 0, n = 0;
    for (let f = 60; f < fr.length; f++)
      for (let i = 0; i < 68; i++) {
        for (let c = 0; c < 3; c++) worst = Math.max(worst, Math.abs(fr[f][3 * i + c] - fr[f - 1][3 * i + c]));
        full += top(fr[f], i) > 240;
        n++;
      }
    const swings = Array.from({ length: 68 }, (_, i) => i).filter((i) => {
      const v = fr.slice(125).map((o) => top(o, i));
      return Math.max(...v) > 60 && Math.min(...v) < 12;
    }).length;
    assert.ok(worst < 110, `${look}: no wave is cut off (${worst} of 255 in a frame)`);
    assert.ok(full / n < 0.35, `${look}: not an even light (${(100 * full / n).toFixed(0)} % at full)`);
    /* the short waves of 58 stand in a pattern: between four steady sources some keys stay dark for good */
    assert.ok(swings >= (look[0] === 58 ? 30 : 55), `${look}: crests and dark lines pass the keys (${swings} of 68)`);
  }
  const far = run(slot++, [0 + 41, 16], [[1000, 31]], 3000), none = run(slot++, [41, 0], [[1000, 31]], 3000);
  assert.ok(far.some((o, f) => Math.abs(top(o, 41) - top(none[f], 41)) > 25), "layer 16 shows 10 keys away from the press");
});

await test("look.over (byte 17): hint and erased keys over a dark keyboard, typing speed for effect 53, in fx.wasm", async () => {
  const x = await engine();
  const mem = () => new Uint8Array(x.memory.buffer);
  const out = () => Array.from(mem().slice(x.fx_wasm_out(), x.fx_wasm_out() + 204));
  const look = (slot, L0) => mem().set(L.lookBytes({ ...L.cloneLook(L.DEFAULT_LOOK), bright: 255, ...L0 }), x.fx_wasm_look(slot));
  const hint = mem().subarray(x.fx_wasm_hint(), x.fx_wasm_hint() + 68);
  hint[33] = 255;
  mem().set([255, 100, 0], x.fx_wasm_hint_rgb());
  look(0, { effect: 0, over: 0 });
  x.fx_wasm_render(0, 1000);
  assert.ok(out().every((v) => v === 0), "off and no layers: black");
  look(1, { effect: 0, over: L.FXV.HINT });
  x.fx_wasm_render(1, 1000);
  const h = out();
  assert.deepEqual(h.slice(99, 102), [255, 100, 0], "the hinted key in the hint colour");
  assert.equal(h.filter((v) => v).length, 2, "nothing else lit (R and G of LED 33)");
  hint[33] = 0;
  look(2, { effect: 0, over: L.FXV.ERRORS });
  x.fx_wasm_erased(2, 10);
  x.fx_wasm_render(2, 1000);
  x.fx_wasm_render(2, 1016);
  const e = out();
  assert.ok(e[30] > 200 && e[31] === 0 && e[32] === 0, "the erased key flashes red: " + e.slice(30, 33));
  assert.equal(e.filter((v) => v).length, 1);
  for (let t = 1032; t < 3000; t += 16) x.fx_wasm_render(2, t);
  assert.ok(out().every((v) => v === 0), "and fades in about 1.2 s");
  look(3, { effect: 53, over: 0 });
  x.fx_wasm_set_wpm(0);
  x.fx_wasm_render(3, 1000);
  const slow = out().slice(0, 3);
  x.fx_wasm_set_wpm(255);
  x.fx_wasm_render(3, 1016);
  const fast = out().slice(0, 3);
  assert.ok(slow[2] > slow[0] && fast[0] > fast[2], `slow blue ${slow}, fast red ${fast}`);
});

await test("hint predictor: the likeliest next keys from the word being typed (en and ru)", () => {
  const h = L.makeHinter({ en: "the that this then to of and", ru: "по про при что это" });
  const th = h("th", "en").map((x) => x[0]);
  assert.deepEqual(th.slice(0, 3).sort(), ["A", "E", "I"]);
  assert.equal(h("th", "en")[0][1], 255, "the best one is full");
  assert.ok(h("th", "en").every(([, v]) => v > 0 && v <= 255));
  assert.equal(h("the", "en").some(([k]) => k === "Space" || k === "N"), true);
  assert.deepEqual(h("пр", "ru").map((x) => x[0]).sort(), ["B", "J"], "про / при: о and и sit on the keys J and B");
  assert.ok(h("zzz", "en").length <= 4, "unknown: falls back to letter pairs");
  assert.equal(L.keyOfChar("ж", "ru"), ";");
  assert.equal(L.charOfKey(";", "ru"), "ж");
  assert.equal(L.charOfKey("Q", "en"), "q");
  assert.equal(L.charOfKey("LShift", "en"), null);
  assert.equal(L.charOfKey("Space", "ru"), " ");
});

await test("new press kinds are in the layer picker and count as reactive", () => {
  const layers = L.LAYERS.map((x) => x[0]);
  for (const k of [L.FXR.FORCE, L.FXR.COLUMN, L.FXR.SPARKS, L.FXR.WAVE]) assert.ok(layers.includes(k), "layer " + k);
  for (const e of [48, 49, 50, 51, 52, 54, 55, 56]) assert.equal(L.isReactive(e, L.DEFAULT_LOOK), true, "effect " + e);
  assert.equal(L.isReactive(53, L.DEFAULT_LOOK), true, "typing speed");
  assert.deepEqual(L.optionsOf(54).labels, ["вправо", "влево", "вниз", "вверх"]);
  assert.equal(L.decodeProg(L.PRESET_OF[52]).width, 1, "heat of the last minute");
});

await test("every effect has a Russian name; 20/21/22 say they need the MonsGeek program", () => {
  for (const e of L.ORDER.slice(1)) assert.ok(L.EFFECT_RU[e], "name of " + e);
  for (const [id] of L.PRESETS) assert.ok(L.EFFECT_INFO[id], "description of " + id);
  assert.equal(L.needsOf(20), "music");
  assert.equal(L.needsOf(22), "music");
  assert.equal(L.needsOf(21), "screen");
  assert.equal(L.needsOf(4), null);
  assert.equal(L.isReactive(5, L.DEFAULT_LOOK), true);
  assert.equal(L.isReactive(4, L.DEFAULT_LOOK), false);
  assert.equal(L.isReactive(4, { ...L.DEFAULT_LOOK, layer: 3 }), true);
});

console.log(`\n${passed} passed, ${failed} failed`);
process.exit(failed ? 1 : 0);
