// Tests for app/fnkeys.js (the «Fn и макросы» tab): `layout json` rows, the commands the layout editor sends (remap,
// act, fnmap, swap, reset), KeyboardEvent.code -> HID, firmware notes, macros, and the demo console model with the
// firmware's rules (one Fn always, every connection action somewhere). Run: node tools/fnkeys_test.mjs
import assert from "node:assert/strict";
import path from "node:path";
import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const F = createRequire(import.meta.url)(path.join(here, "..", "app", "fnkeys.js"));

let passed = 0, failed = 0;
function test(name, fn) {
  try { fn(); passed++; console.log("ok   " + name); }
  catch (e) { failed++; console.log("FAIL " + name + "\n     " + (e && e.message ? e.message.split("\n").join("\n     ") : e)); }
}
/* a model, its layout parsed, and helpers to run commands on it */
const fresh = (opt) => F.makeModel(opt);
const layoutOf = (m, extra) => F.parseLayout(m.exec("layout json").lines, extra);
const extraOf = (m) => ({ adv: JSON.parse(m.exec("adv json").lines[0]).adv, cfg: JSON.parse(m.exec("cfg json").lines[0]) });
const runAll = (m, cmds) => cmds.map((c) => { const r = m.exec(c); assert.ok(r.ok, `${c}: ${r.error}`); return r; });
const row = (m, name) => layoutOf(m, extraOf(m)).by[name];

test("tables: 68 keys, the action list in the firmware's order, a Russian label and group for each", () => {
  assert.equal(F.NAMES.length, 68);
  assert.equal(new Set(F.NAMES).size, 68);
  assert.deepEqual(F.ACTION_IDS, ("off bt1 bt2 bt3 dongle usb profile1 profile2 profile3 profile4 battery battery_hold game " +
    "tune macro_rec light_menu winlock os lights effect_next effect_prev bright_up bright_down speed_down speed_up color " +
    "variant react_prev react_next depth magnet scales snake predict heat soft hello text_fix text_back mode_layout " +
    "mode_clip mode_dqd mode_tachyon mode_all screen_down screen_up mission launchpad spotlight dictation prev_track " +
    "play next_track mute vol_down vol_up frow").split(" "));
  for (const a of F.ACTIONS) {
    assert.ok(F.GROUPS[a.group], a.name + " group");
    assert.ok(a.short && a.long && a.desc, a.name + " labels");
    assert.ok(/[А-Яа-яЁё]/.test(a.long) || a.long === "USB", a.name + " in Russian");
  }
  for (const c of F.CONN) assert.ok(F.ACT[c].home, c + " has a home key");
});

test("the built-in function picker: the keyboard's list in groups, text modes together, unknown names kept", () => {
  const g = F.actionGroups([...F.ACTION_IDS, "zap_future"]);
  const flat = g.flatMap((x) => x.names);
  assert.deepEqual(flat.slice().sort(), [...F.ACTION_IDS.filter((a) => a !== "off"), "zap_future"].sort(), "every name once, no off");
  const text = g.find((x) => x.label === "Режимы текста");
  assert.deepEqual(text.names, ["text_fix", "text_back", "mode_layout", "mode_clip", "mode_dqd", "mode_tachyon", "mode_all"]);
  assert.equal(F.actInfo("mode_dqd").long, "IDDQD: вкл/выкл");
  assert.deepEqual(g[g.length - 1], { label: "Другое", names: ["zap_future"] });
  assert.equal(F.actInfo("zap_future").long, "zap_future", "shown as it is");
  assert.deepEqual(F.actionGroups(["off", "bt1"]), [{ label: "Связь", names: ["bt1"] }], "only what the keyboard has");
  const m = fresh();
  assert.ok(JSON.parse(m.exec("layout json").lines[0]).actions.includes("mode_all"), "the demo sends them too");
  assert.ok(m.exec("act Home mode_tachyon").ok);
  assert.equal(row(m, "Home").main, "sys:mode_tachyon");
  assert.deepEqual(F.lookOf(row(m, "Home"), "main").label, "Tachyon");
});

test("parseWhat: every kind of `main` / `fn` string", () => {
  assert.deepEqual(F.parseWhat("key:2A"), { t: "key", code: 0x2A });
  assert.deepEqual(F.parseWhat("key:e0"), { t: "key", code: 0xE0 });
  assert.deepEqual(F.parseWhat("macro:12"), { t: "macro", n: 12 });
  assert.deepEqual(F.parseWhat("sys:bt1"), { t: "sys", name: "bt1" });
  assert.deepEqual(F.parseWhat(""), { t: "none" });
  assert.deepEqual(F.parseWhat(undefined), { t: "none" });
  for (const s of ["fn", "off", "modtap", "toggle", "dks", "axis", "midi", "mouse"]) assert.deepEqual(F.parseWhat(s), { t: s });
});

test("parseLayout: rows, safe, action names by id, what lies under an override, torn and odd input", () => {
  const line = JSON.stringify({ safe: 1, actions: ["off", "bt1", "zap"], keys: [
    ["Esc", 0, 0, 0, 0, "key:29", ""], ["E", 0, 2, 0xF3, 1, "sys:bt1", "off"], ["Fn", 0, 0, 0, 3, "fn", ""],
    ["Q", 254, 0, 0, 0, "fn", ""], "junk", [5, 1], ["Esc", 1, 1, 1, 1, "off", "off"]] });
  const L = F.parseLayout(["layout json", line, "ok"], {
    adv: [["Esc", 4, 3, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0], ["Q", 1, 4, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0]],
    cfg: { keys: [["E", 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 8]] } });
  assert.equal(L.safe, 1);
  assert.deepEqual(L.rows.map((r) => r.name), ["Esc", "E", "Fn", "Q"], "junk rows and a repeated key skipped");
  const e = L.by.E;
  assert.deepEqual([e.remap, e.act0, e.fnmap, e.act1, e.main, e.fn, e.sys0, e.sys1], [0, 2, 0xF3, 1, "sys:bt1", "off", "bt1", null]);
  assert.equal(e.role, 3, "role from cfg json column 6");
  assert.equal(L.by.Fn.sys1, "zap", "unknown names come from the firmware's own list");
  assert.deepEqual([L.by.Esc.adv, L.by.Esc.advMacro, L.by.Esc.advMode], [4, 3, 2]);
  assert.deepEqual([L.by.Q.adv, L.by.Q.advMacro], [1, -1], "Mod-Tap is not a macro");
  assert.equal(F.parseLayout(['{"safe":0,"keys":[["Esc",0']), null, "torn line");
  assert.equal(F.parseLayout(["error commands: ..."]), null);
  assert.equal(F.parseLayout('{"keys":[]}'), null);
  assert.equal(F.parseLayout({ keys: [["A", 0, 0, 0, 0, "key:04", ""]] }).actions[1], "bt1", "no list: ours");
});

test("the model's factory layout: printed codes, Fn, the built-in Fn layer", () => {
  const L = layoutOf(fresh());
  assert.equal(L.rows.length, 68);
  assert.equal(L.safe, 0);
  assert.equal(L.by.A.main, "key:04");
  assert.equal(L.by.LGui.main, "key:E3");
  assert.equal(L.by.Fn.main, "fn");
  assert.equal(L.by.Fn.fn, "");
  assert.equal(L.by.E.fn, "sys:bt1");
  assert.equal(L.by.Space.fn, "sys:battery_hold");
  assert.equal(L.by["1"].fn, "key:3A", "Fn+1 = F1");
  assert.equal(L.by["="].fn, "key:45", "Fn+= = F12");
  assert.equal(L.by.F.fn, "", "nothing on Fn+F");
  assert.ok(L.rows.every((r) => !r.remap && !r.act0 && !r.fnmap && !r.act1));
  for (const a of F.ACTIONS) if (a.home) assert.equal(L.by[a.home].fn, "sys:" + a.name, a.name);
});

test("main layer commands: key, Fn, macro, action, off, as it was", () => {
  const m = fresh(), L = layoutOf(m);
  const c = (name, t, r) => F.mainCmds(r || L.by[name], t);
  assert.deepEqual(c("CapsLock", { kind: "key", code: 0xE0 }).cmds, ["remap CapsLock 0xe0"]);
  assert.deepEqual(c("A", { kind: "key", code: 0x04 }).cmds, [], "already types A");
  assert.ok(c("A", { kind: "key", code: 0xF0 }).error, "not a keyboard code");
  assert.deepEqual(c("RCtrl", { kind: "fn" }).cmds, ["remap RCtrl fn"]);
  assert.deepEqual(c("Fn", { kind: "fn" }).cmds, [], "the printed Fn is Fn");
  assert.deepEqual(c("Fn", { kind: "key", code: 0xE4 }).cmds, ["remap Fn 0xe4"]);
  assert.deepEqual(c("F", { kind: "macro", n: 2, mode: 1 }).cmds, ["adv F macro 2 toggle"]);
  assert.ok(c("Fn", { kind: "macro", n: 0, mode: 0 }).error, "the printed Fn has no code to put a macro over");
  assert.deepEqual(c("Home", { kind: "act", name: "lights" }).cmds, ["act Home lights"]);
  assert.ok(c("Home", { kind: "act", name: "" }).error);
  assert.deepEqual(c("Home", { kind: "off" }).cmds, ["act Home off"]);
  assert.deepEqual(c("Home", { kind: "default" }).cmds, [], "nothing to undo");
  /* a key with everything on it: the override, a macro, a role from «Настройки», a remap */
  const busy = { name: "J", remap: 0x0E, act0: 5, fnmap: 0, act1: 0, main: "sys:dongle", fn: "", adv: 4, advMacro: 1, advMode: 0, role: 4, sys0: "dongle", sys1: null };
  assert.deepEqual(c("J", { kind: "key", code: 0x0D }, busy).cmds, ["act J default", "adv J off", "key J hid", "remap J default"], "J types J again");
  assert.deepEqual(c("J", { kind: "key", code: 0x04 }, busy).cmds, ["act J default", "adv J off", "key J hid", "remap J 0x04"]);
  assert.deepEqual(c("J", { kind: "default" }, busy).cmds, ["act J default", "adv J off", "key J hid", "remap J default"]);
  assert.deepEqual(c("J", { kind: "fn" }, busy).cmds, ["act J default", "adv J off", "key J hid", "remap J fn"]);
  assert.deepEqual(c("J", { kind: "macro", n: 1, mode: 2 }, busy).cmds, ["act J default", "key J hid", "adv J macro 1 hold"]);
  assert.deepEqual(c("J", { kind: "act", name: "dongle" }, busy).cmds, [], "the same action already");
  const fnKey = { ...busy, remap: 254, act0: 0, adv: 0, advMacro: -1, role: 0, main: "fn", sys0: null };
  assert.deepEqual(c("J", { kind: "macro", n: 3, mode: 0 }, fnKey).cmds, ["remap J default", "adv J macro 3 once"], "an Fn key stops being Fn first");
  assert.deepEqual(c("J", { kind: "key", code: 0x0D }, fnKey).cmds, ["remap J default"]);
});

test("Fn layer commands: code, macro, action, off, as it was; an override is cleared first", () => {
  const L = layoutOf(fresh());
  const c = (name, t, r) => F.fnCmds(r || L.by[name], t);
  assert.deepEqual(c("F", { kind: "key", code: 0x4D }).cmds, ["fnmap F 0x4d"]);
  assert.deepEqual(c("F", { kind: "macro", n: 5 }).cmds, ["fnmap F macro 5"]);
  assert.deepEqual(c("F", { kind: "act", name: "bt1" }).cmds, ["act F fn bt1"]);
  assert.deepEqual(c("E", { kind: "off" }).cmds, ["act E fn off"]);
  assert.deepEqual(c("E", { kind: "default" }).cmds, []);
  assert.ok(c("Fn", { kind: "key", code: 4 }).error, "Fn+Fn has no action");
  assert.ok(c("F", { kind: "fn" }).error, "Fn goes on the main layer");
  const over = { name: "G", remap: 0, act0: 0, fnmap: 0, act1: 7, main: "key:0A", fn: "sys:profile2", sys1: "profile2" };
  assert.deepEqual(c("G", { kind: "key", code: 0x4D }, over).cmds, ["act G fn default", "fnmap G 0x4d"]);
  assert.deepEqual(c("G", { kind: "macro", n: 0 }, over).cmds, ["act G fn default", "fnmap G macro 0"]);
  assert.deepEqual(c("G", { kind: "default" }, over).cmds, ["act G fn default"]);
  assert.deepEqual(c("G", { kind: "act", name: "profile2" }, over).cmds, []);
  const own = { ...over, act1: 0, sys1: null, fnmap: 0x4D, fn: "key:4D" };
  assert.deepEqual(c("G", { kind: "act", name: "game" }, own).cmds, ["fnmap G default", "act G fn game"]);
  assert.deepEqual(c("G", { kind: "off" }, own).cmds, ["fnmap G default", "act G fn off"]);
  assert.deepEqual(c("G", { kind: "default" }, own).cmds, ["fnmap G default"]);
  assert.deepEqual(c("G", { kind: "key", code: 0x4D }, own).cmds, [], "already there");
});

test("swap: one firmware command; codes, Fn layer, functions and macros trade places", () => {
  const m = fresh();
  let L = layoutOf(m);
  assert.deepEqual(F.swapCmds(L.by.E, L.by.R).cmds, ["swap E R"]);
  const rs = runAll(m, F.swapCmds(L.by.E, L.by.R).cmds);
  L = layoutOf(m);
  assert.deepEqual([L.by.E.main, L.by.R.main], ["key:15", "key:08"]);
  assert.deepEqual([L.by.E.fn, L.by.R.fn], ["sys:bt2", "sys:bt1"], "the built-ins follow the code");
  assert.ok(L.rows.every((r) => !r.act0 && !r.act1 && !r.fnmap), "no overrides left");
  assert.deepEqual(rs.flatMap(F.notesOf), [], "no connection note: the rule sees only the end");
  runAll(m, F.swapCmds(L.by.E, L.by.R).cmds);
  L = layoutOf(m);
  assert.deepEqual([L.by.E.remap, L.by.R.remap], [0, 0], "swapping back = defaults");
  /* Fn <-> A: A becomes Fn, the printed Fn types A */
  runAll(m, F.swapCmds(L.by.Fn, L.by.A).cmds);
  L = layoutOf(m);
  assert.deepEqual([L.by.A.main, L.by.Fn.main], ["fn", "key:04"]);
  /* an own Fn-layer code and a function move with the key */
  runAll(m, ["fnmap G 0x4D", "act H fn effect_next"]);
  L = layoutOf(m);
  runAll(m, F.swapCmds(L.by.G, L.by.H).cmds);
  L = layoutOf(m);
  assert.deepEqual([L.by.H.fn, L.by.G.fn], ["key:4D", "sys:effect_next"]);
  assert.ok(F.swapCmds(L.by.B, L.by.B).error, "the same key");
  assert.ok(F.swapCmds(L.by.A, L.by.A).error, "the same key again");
  runAll(m, ["remap Q 0x14"]);
  assert.deepEqual(F.remapCmd("Q", 0x14, 0), null);
  assert.equal(F.remapCmd("Fn", "fn", 254), "remap Fn default", "the printed Fn is Fn by default");
});

test("KeyboardEvent.code -> HID usage", () => {
  const t = { KeyA: 0x04, KeyZ: 0x1D, Digit1: 0x1E, Digit0: 0x27, Escape: 0x29, Enter: 0x28, Backspace: 0x2A, Tab: 0x2B,
    Space: 0x2C, Minus: 0x2D, Backquote: 0x35, CapsLock: 0x39, F1: 0x3A, F12: 0x45, F13: 0x68, F24: 0x73, PrintScreen: 0x46,
    ScrollLock: 0x47, Pause: 0x48, Insert: 0x49, Home: 0x4A, End: 0x4D, ArrowUp: 0x52, ArrowRight: 0x4F, ContextMenu: 0x65,
    NumLock: 0x53, Numpad0: 0x62, Numpad1: 0x59, NumpadEnter: 0x58, ControlLeft: 0xE0, ShiftRight: 0xE5, AltRight: 0xE6,
    MetaLeft: 0xE3, OSRight: 0xE7, IntlBackslash: 0x64 };
  for (const [code, hid] of Object.entries(t)) assert.equal(F.hidOfEvent(code), hid, code);
  assert.equal(F.hidOfEvent("Fn"), 0);
  assert.equal(F.hidOfEvent("AudioVolumeUp"), 0);
  assert.equal(F.hidOfEvent(""), 0);
});

test("notes: read from the ok line, said in Russian, dropped when the layout no longer shows them", () => {
  assert.deepEqual(F.notesOf({ ok: true, lines: [], end: "ok note: bt1 back on Fn+E (the last one)" }), ["bt1 back on Fn+E (the last one)"]);
  assert.deepEqual(F.notesOf({ ok: true, lines: ["note: fn back on Fn (the last one)"], end: "ok saved" }), ["fn back on Fn (the last one)"]);
  assert.deepEqual(F.notesOf({ ok: true, lines: [], end: "ok note: a back on Fn+B; c back on D" }), ["a back on Fn+B", "c back on D"]);
  assert.deepEqual(F.notesOf({ ok: true, lines: [], end: "ok saved" }), []);
  assert.deepEqual(F.notesOf(null), []);
  assert.match(F.noteRu("bt1 back on Fn+E (the last one)"), /^«Bluetooth 1» вернулась на Fn \+ E: это была последняя, а без неё не подключиться\.$/);
  assert.match(F.noteRu("fn back on Fn (the last one)"), /^Fn осталась на Fn/);
  assert.equal(F.noteRu("something new"), "Клавиатура: something new");
  const L = layoutOf(fresh());
  assert.deepEqual(F.liveNotes(["bt1 back on Fn+E (the last one)", "bt1 back on Fn+E (the last one)"], L), ["bt1 back on Fn+E (the last one)"]);
  assert.deepEqual(F.liveNotes(["bt2 back on Fn+E (the last one)", "fn back on Fn", "odd"], L), ["fn back on Fn", "odd"]);
});

test("model: the connection rule puts bt1 back on Fn+E, unless another key has it", () => {
  let m = fresh();
  let r = m.exec("act E fn off");
  assert.ok(r.ok);
  assert.deepEqual(F.notesOf(r), ["bt1 back on Fn+E (the last one)"]);
  assert.equal(row(m, "E").fn, "sys:bt1");
  assert.equal(row(m, "E").act1, 1, "the stored override stays; the rule shows bt1 over it");
  m = fresh();
  runAll(m, ["act Home bt1"]);
  r = m.exec("act E fn off");
  assert.deepEqual(F.notesOf(r), [], "bt1 lives on Home now");
  assert.equal(row(m, "E").fn, "off");
  assert.equal(row(m, "Home").main, "sys:bt1");
  r = m.exec("act Home default");
  assert.deepEqual(F.notesOf(r), ["bt1 back on Fn+E (the last one)"]);
  m = fresh();
  r = m.exec("fnmap U 0x04");
  assert.deepEqual(F.notesOf(r), ["usb back on Fn+U (the last one)"]);
  assert.equal(row(m, "U").fn, "sys:usb");
  r = m.exec("act R fn bt3");
  assert.deepEqual(F.notesOf(r), ["bt2 back on Fn+R (the last one)"], "bt3 twice, bt2 gone -> back");
});

test("model: the Fn rule keeps the printed Fn while no other key is Fn", () => {
  let m = fresh();
  let r = m.exec("remap Fn 0x04");
  assert.deepEqual(F.notesOf(r), ["fn back on Fn (the last one)"]);
  assert.equal(row(m, "Fn").main, "fn");
  r = m.exec("remap RCtrl fn");
  assert.deepEqual(F.notesOf(r), []);
  assert.equal(row(m, "Fn").main, "key:04", "another Fn exists: the printed one types A");
  assert.equal(row(m, "RCtrl").main, "fn");
  assert.equal(row(m, "RCtrl").fn, "");
  m = fresh();
  r = m.exec("act Fn off");
  assert.deepEqual(F.notesOf(r), ["fn back on Fn (the last one)"]);
  assert.equal(row(m, "Fn").main, "fn");
  runAll(m, ["remap Q fn"]);
  assert.equal(row(m, "Fn").main, "off", "Q is Fn: the printed one can be off");
});

test("model: commands, values and errors as the firmware answers", () => {
  const m = fresh();
  const r = m.exec("remap CapsLock 0xe0");
  assert.deepEqual([r.ok, r.end], [true, "ok saved"]);
  assert.equal(row(m, "CapsLock").main, "key:E0");
  runAll(m, ["remap CapsLock default", "fnmap J macro 3", "fnmap K 0x51", "act H fn effect_prev", "act Home game",
    "adv PageUp macro 1 hold", "remap X Backspace"]);
  const L = layoutOf(m, extraOf(m));
  assert.equal(L.by.CapsLock.main, "key:39");
  assert.deepEqual([L.by.J.fnmap, L.by.J.fn], [0xF3, "macro:3"]);
  assert.deepEqual([L.by.K.fnmap, L.by.K.fn], [0x51, "key:51"]);
  assert.deepEqual([L.by.H.act1, L.by.H.sys1, L.by.H.fn], [F.ACTION_IDS.indexOf("effect_prev") + 1, "effect_prev", "sys:effect_prev"]);
  assert.deepEqual([L.by.Home.sys0, L.by.Home.main], ["game", "sys:game"]);
  assert.deepEqual([L.by.PageUp.main, L.by.PageUp.advMacro, L.by.PageUp.advMode], ["macro:1", 1, 2]);
  assert.equal(L.by.X.main, "key:2A", "a key name as the code");
  runAll(m, ["fnmap H 0x04"]);
  assert.deepEqual([row(m, "H").act1, row(m, "H").fn], [0, "key:04"], "the latest assignment of Fn+H wins");
  runAll(m, ["act J fn default"]);
  assert.deepEqual([row(m, "J").fnmap, row(m, "J").fn], [0, ""], "`act .. fn default` clears fnmap too");
  runAll(m, ["remap PageUp fn"]);
  assert.equal(row(m, "PageUp").adv, 0, "an Fn key has no advanced role");
  for (const bad of ["remap Nope 0x04", "remap A 0xF0", "remap A", "fnmap A macro 16", "act A zap", "act A fn",
    "adv A macro 99", "layout", "frobnicate"]) assert.equal(m.exec(bad).ok, false, bad);
  assert.deepEqual(m.exec("safe").lines, ["safe 0"]);
});

test("model: layout reset, safe mode, macros", () => {
  const m = fresh({ safe: true });
  assert.equal(layoutOf(m).safe, 1);
  assert.deepEqual(m.exec("safe").lines, ["safe 1"]);
  runAll(m, ["safe off"]);
  assert.equal(layoutOf(m).safe, 0);
  runAll(m, ["remap A 0x05", "act E fn off", "fnmap F macro 0", "act Home lights", "remap RCtrl fn", "adv G macro 2 once"]);
  const L = layoutOf(m, extraOf(m));
  assert.deepEqual(F.resetCmds(L), ["layout reset", "adv G off"]);
  runAll(m, F.resetCmds(L));
  assert.deepEqual(m.exec("layout json").lines, fresh().exec("layout json").lines, "factory again");
  runAll(m, ["macro 3 text Hi!", "macro 0 text a b"]);
  const ms = JSON.parse(m.exec("macro json").lines[0]).macros;
  assert.deepEqual(ms.map((x) => x.n), [0, 3]);
  assert.equal(F.describe(F.decode(ms[1].hex).ev).text, "Hi!");
  runAll(m, ["macro 3 clear", "macro 0 play"]);
  assert.equal(m.exec("macro 3 play").ok, false);
});

test("macro text: encode -> decode -> the same text, Shift where needed", () => {
  for (const t of ["Hello, world!", "git commit -m \"x\"", "a_B{c}|~"]) {
    const d = F.decode(F.encodeText(t));
    assert.equal(F.describe(d.ev).text, t);
    assert.equal(d.times, 1);
  }
  const d = F.decode(F.encodeText("A"));
  assert.deepEqual(d.ev.map((e) => [e.code, e.down]), [[0xE1, true], [0x04, true], [0x04, false], [0xE1, false]]);
});

test("editor end to end: every kind on both layers lands in the model as asked", () => {
  const m = fresh();
  runAll(m, ["macro 0 text x", "act Home lights", "adv PageDown macro 0 once", "remap CapsLock 0xe0"]);
  const go = (name, layer, t) => {
    const r0 = row(m, name), p = F.editCmds(r0, layer, t);
    assert.ok(!p.error, `${name} ${layer} ${JSON.stringify(t)}: ${p.error}`);
    runAll(m, p.cmds);
    const r = row(m, name);
    return F.parseWhat(layer === "fn" ? r.fn : r.main);
  };
  for (const name of ["Home", "PageDown", "CapsLock", "S", "RAlt"]) {
    assert.deepEqual(go(name, "main", { kind: "key", code: 0x2B }), { t: "key", code: 0x2B }, name);
    assert.deepEqual(go(name, "main", { kind: "macro", n: 0, mode: 1 }), { t: "macro", n: 0 }, name);
    assert.deepEqual(go(name, "main", { kind: "act", name: "bright_up" }), { t: "sys", name: "bright_up" }, name);
    assert.deepEqual(go(name, "main", { kind: "fn" }), { t: "fn" }, name);
    assert.deepEqual(go(name, "main", { kind: "off" }), { t: "off" }, name);
    const back = go(name, "main", { kind: "default" });
    assert.deepEqual(back, F.parseWhat(layoutOf(fresh()).by[name].main), name + " default");
    assert.deepEqual(go(name, "fn", { kind: "key", code: 0x4D }), { t: "key", code: 0x4D }, name);
    assert.deepEqual(go(name, "fn", { kind: "macro", n: 0 }), { t: "macro", n: 0 }, name);
    assert.deepEqual(go(name, "fn", { kind: "act", name: "snake" }), { t: "sys", name: "snake" }, name);
    assert.deepEqual(go(name, "fn", { kind: "off" }), { t: "off" }, name);
    go(name, "fn", { kind: "default" });
    assert.equal(row(m, name).fn, layoutOf(fresh()).by[name].fn, name + " Fn default");
  }
  assert.deepEqual(m.exec("layout json").lines, (() => { const f = fresh(); runAll(f, ["macro 0 text x"]); return f.exec("layout json").lines; })(),
    "after «Как было» everywhere: factory");
});

test("lookOf / phrase: keycap labels and words", () => {
  const m = fresh();
  runAll(m, ["remap CapsLock 0xe0", "remap RCtrl fn", "fnmap J macro 2", "act PageDown fn effect_prev", "act Home off", "fnmap K 0x51"]);
  const L = layoutOf(m, extraOf(m));
  assert.deepEqual(F.lookOf(L.by.A, "main"), { label: "" }, "as printed: no label");
  assert.equal(F.lookOf(L.by.CapsLock, "main").label, "Ctrl");
  assert.equal(F.lookOf(L.by.CapsLock, "main").own, true);
  assert.equal(F.lookOf(L.by.RCtrl, "main").label, "Fn");
  assert.equal(F.lookOf(L.by.Fn, "main").label, "", "the printed Fn already says Fn");
  assert.equal(F.lookOf(L.by.RCtrl, "fn").group, "fn");
  assert.equal(F.lookOf(L.by.E, "fn").group, "conn");
  assert.equal(F.lookOf(L.by.E, "fn").mine, false);
  assert.equal(F.lookOf(L.by.PageDown, "fn").mine, true, "a built-in the user put there");
  assert.equal(F.lookOf(L.by.J, "fn").label, "Макрос 2");
  assert.equal(F.lookOf(L.by.K, "fn").own, true);
  assert.equal(F.lookOf(L.by["1"], "fn").group, "fkey");
  assert.equal(F.lookOf(L.by.F, "fn").dim, true);
  assert.equal(F.lookOf(L.by.Home, "main").off, true);
  assert.equal(F.phrase(L.by.CapsLock, "main"), "печатает Ctrl слева");
  assert.equal(F.phrase(L.by.E, "fn"), "— Bluetooth 1");
  runAll(m, ["act E fn off"]);
  assert.equal(F.lookOf(layoutOf(m).by.E, "fn").mine, false, "bt1 back by the rule over a stored «off»: not the user's");
  assert.equal(F.phrase(L.by.F, "fn"), "ничего не делает");
  assert.equal(F.phrase(L.by.J, "fn"), "играет макрос 2");
});

console.log(`\n${passed} passed, ${failed} failed`);
process.exit(failed ? 1 : 0);
