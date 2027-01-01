/* keytrace module "profiles" — вкладка «Профили»: четыре профиля в клавиатуре (включить, имя, копия,
 * сброс), активный профиль файлом JSON (выгрузка; загрузка с предпросмотром — уходят только отличия) и редактор
 * переназначений для обычного слоя и слоя Fn. Команды консоли (docs/15-advanced-keys.md, examples/08_wireless/main.c):
 *   profile json | profile N | profile name N ТЕКСТ | profile copy A B | profile reset N        (N = 1..4)
 *   cfg json, adv json, remap|fnmap ИМЯ 0xКОД|default, key ИМЯ ..., adv ИМЯ ..., game ...
 * Первая часть без DOM: таблицы, сравнение файла с клавиатурой -> команды, модель разбора команд прошивки (на ней
 * работает демо; тесты грузят файл в Node: require("./profiles.js")). */
"use strict";
(function () {
  /* ================= ядро ================= */
  const DEF = { act: 2000, first: 1000, rt: 200, dz: 400, mtMs: 200, d1: 1000, d2: 3300 };
  const MOUSE = ["up", "down", "left", "right", "lclick", "rclick", "wheelup", "wheeldown"];
  const MOUSE_RU = ["курсор вверх", "курсор вниз", "курсор влево", "курсор вправо", "левая кнопка", "правая кнопка",
                    "колесо вверх", "колесо вниз"];
  const AXES = ["lx", "ly", "rx", "ry", "lt", "rt"];
  const AXIS_NEG = 8;
  const GAME_ON = 1, SOCD_NEUTRAL = 2, SOCD_OFF = 4, SOCD_DEEP = 8;
  const SOCD_RU = { last: "последняя", neutral: "нейтраль", off: "выкл", deep: "глубже" };
  const GAME_SET = ["W", "A", "S", "D", "Space", "Up", "Down", "Left", "Right"];
  const ADV_RU = ["", "Mod-Tap", "Toggle", "DKS"];
  const ROLE_RU = ["клавиша", "ось геймпада", "нота MIDI", "выключена", "мышь"];
  const NAME_BYTES = 23;

  /* HID usages of the keyboard page: code, keycap label, name for lists, group, KeyboardEvent.code(s) */
  const USAGES = [], BY_CODE = {}, BY_EVENT = {};
  function use(c, cap, name, g, ev) {
    const e = { c, cap, name: name || cap, g };
    USAGES.push(e);
    BY_CODE[c] = e;
    for (const x of [].concat(ev || [])) BY_EVENT[x] = c;
  }
  for (let i = 0; i < 26; i++) { const l = String.fromCharCode(65 + i); use(0x04 + i, l, l, "letters", "Key" + l); }
  for (let i = 0; i < 10; i++) { const d = String((i + 1) % 10); use(0x1E + i, d, d, "digits", "Digit" + d); }
  use(0x2D, "-", "- _", "digits", "Minus");
  use(0x2E, "=", "= +", "digits", "Equal");
  use(0x2F, "[", "[ {  · Х", "digits", "BracketLeft");
  use(0x30, "]", "] }  · Ъ", "digits", "BracketRight");
  use(0x31, "\\", "\\ |", "digits", "Backslash");
  use(0x33, ";", "; :  · Ж", "digits", "Semicolon");
  use(0x34, "'", "' \"  · Э", "digits", "Quote");
  use(0x35, "`", "` ~  · Ё", "digits", "Backquote");
  use(0x36, ",", ", <  · Б", "digits", "Comma");
  use(0x37, ".", ". >  · Ю", "digits", "Period");
  use(0x38, "/", "/ ?", "digits", "Slash");
  use(0x28, "Enter", "Enter", "edit", "Enter");
  use(0x29, "Esc", "Esc", "edit", "Escape");
  use(0x2A, "⌫", "Backspace", "edit", "Backspace");
  use(0x2B, "Tab", "Tab", "edit", "Tab");
  use(0x2C, "Пробел", "Пробел", "edit", "Space");
  use(0x39, "Caps", "Caps Lock", "edit", "CapsLock");
  use(0x49, "Ins", "Insert", "edit", "Insert");
  use(0x4C, "Del", "Delete", "edit", "Delete");
  use(0x4A, "Home", "Home", "edit", "Home");
  use(0x4D, "End", "End", "edit", "End");
  use(0x4B, "PgUp", "Page Up", "edit", "PageUp");
  use(0x4E, "PgDn", "Page Down", "edit", "PageDown");
  use(0x50, "←", "← влево", "edit", "ArrowLeft");
  use(0x52, "↑", "↑ вверх", "edit", "ArrowUp");
  use(0x51, "↓", "↓ вниз", "edit", "ArrowDown");
  use(0x4F, "→", "→ вправо", "edit", "ArrowRight");
  use(0x46, "PrtSc", "Print Screen", "edit", "PrintScreen");
  use(0x47, "ScrLk", "Scroll Lock", "edit", "ScrollLock");
  use(0x48, "Pause", "Pause", "edit", "Pause");
  use(0x65, "Menu", "Меню (Context Menu)", "edit", "ContextMenu");
  for (let i = 0; i < 12; i++) use(0x3A + i, "F" + (i + 1), "F" + (i + 1), "f", "F" + (i + 1));
  for (let i = 0; i < 12; i++) use(0x68 + i, "F" + (i + 13), "F" + (i + 13), "f", "F" + (i + 13));
  use(0xE0, "Ctrl", "Ctrl слева", "mods", "ControlLeft");
  use(0xE1, "Shift", "Shift слева", "mods", "ShiftLeft");
  use(0xE2, "Alt", "Alt / Option слева", "mods", "AltLeft");
  use(0xE3, "⌘", "Cmd / Win слева", "mods", ["MetaLeft", "OSLeft"]);
  use(0xE4, "R Ctrl", "Ctrl справа", "mods", "ControlRight");
  use(0xE5, "R Shift", "Shift справа", "mods", "ShiftRight");
  use(0xE6, "R Alt", "Alt / Option справа", "mods", "AltRight");
  use(0xE7, "R ⌘", "Cmd / Win справа", "mods", ["MetaRight", "OSRight"]);
  use(0x53, "NumLk", "Num Lock", "num", "NumLock");
  use(0x54, "N /", "Цифр. /", "num", "NumpadDivide");
  use(0x55, "N *", "Цифр. *", "num", "NumpadMultiply");
  use(0x56, "N −", "Цифр. −", "num", "NumpadSubtract");
  use(0x57, "N +", "Цифр. +", "num", "NumpadAdd");
  use(0x58, "N ⏎", "Цифр. Enter", "num", "NumpadEnter");
  for (let i = 0; i < 10; i++) { const d = (i + 1) % 10; use(0x59 + i, "N" + d, "Цифр. " + d, "num", "Numpad" + d); }
  use(0x63, "N .", "Цифр. .", "num", "NumpadDecimal");
  use(0x67, "N =", "Цифр. =", "num", "NumpadEqual");
  use(0x85, "N ,", "Цифр. ,", "num", "NumpadComma");
  use(0xB6, "N (", "Цифр. (", "num", "NumpadParenLeft");
  use(0xB7, "N )", "Цифр. )", "num", "NumpadParenRight");
  use(0x64, "ISO \\", "ISO \\ (у левого Shift)", "other", "IntlBackslash");
  use(0x32, "ISO #", "ISO # (у Enter)", "other");
  use(0x75, "Help", "Help", "other", "Help");
  use(0x7A, "Undo", "Undo", "other", "Undo");
  use(0x79, "Again", "Again", "other", "Again");
  use(0x7B, "Cut", "Cut", "other", "Cut");
  use(0x7C, "Copy", "Copy", "other", "Copy");
  use(0x7D, "Paste", "Paste", "other", "Paste");
  use(0x7E, "Find", "Find", "other", "Find");
  use(0x77, "Select", "Select", "other", "Select");
  use(0x78, "Stop", "Stop", "other");
  use(0x74, "Exec", "Execute", "other");
  use(0x87, "Ro", "JIS Ro", "other", "IntlRo");
  use(0x89, "¥", "JIS ¥", "other", "IntlYen");
  use(0x88, "Kana", "JIS Kana", "other", "KanaMode");
  use(0x8A, "変換", "JIS Henkan", "other", "Convert");
  use(0x8B, "無変換", "JIS Muhenkan", "other", "NonConvert");
  use(0x90, "Lang1", "Lang1 (かな / 한/영)", "other", "Lang1");
  use(0x91, "Lang2", "Lang2 (英数 / 한자)", "other", "Lang2");

  /* printed HID code of each key of the FUN68 (firmware/src/keymap_fun68.h); cfg json carries it too */
  const KEY_HID = { Esc: 0x29, "1": 0x1E, "2": 0x1F, "3": 0x20, "4": 0x21, "5": 0x22, "6": 0x23, "7": 0x24, "8": 0x25,
    "9": 0x26, "0": 0x27, "-": 0x2D, "=": 0x2E, Backspace: 0x2A, Home: 0x4A, Tab: 0x2B, "[": 0x2F, "]": 0x30,
    "\\": 0x31, Delete: 0x4C, CapsLock: 0x39, ";": 0x33, "'": 0x34, Enter: 0x28, PageUp: 0x4B, LShift: 0xE1,
    ",": 0x36, ".": 0x37, "/": 0x38, RShift: 0xE5, Up: 0x52, PageDown: 0x4E, LCtrl: 0xE0, LGui: 0xE3, LAlt: 0xE2,
    Space: 0x2C, RAlt: 0xE6, Fn: 0, RCtrl: 0xE4, Left: 0x50, Down: 0x51, Right: 0x4F };
  for (let i = 0; i < 26; i++) KEY_HID[String.fromCharCode(65 + i)] = 0x04 + i;

  const hidOfEvent = (code) => (code && BY_EVENT[code]) || 0;
  const hex = (c) => "0x" + (c & 255).toString(16).padStart(2, "0");
  const capOf = (c) => (BY_CODE[c] ? BY_CODE[c].cap : hex(c));
  const nameOf = (c) => (BY_CODE[c] ? BY_CODE[c].name : "код " + hex(c));
  const mmArg = (um) => (um / 1000).toFixed(2);
  const mmRu = (um) => (um / 1000).toFixed(2).replace(".", ",");
  const bytes = (s) => new TextEncoder().encode(s).length;
  const cleanName = (s) => String(s).replace(/[\u0000-\u001f\u007f]/g, "").trim();
  function clipBytes(s, n) {
    let out = "";
    for (const ch of s) { if (bytes(out + ch) > n) break; out += ch; }
    return out;
  }
  const socdOf = (g) => (g & SOCD_OFF ? "off" : g & SOCD_NEUTRAL ? "neutral" : g & SOCD_DEEP ? "deep" : "last");

  /* what a key really does, as a string: two tuples with the same signature behave the same
   * cfg json key: [name, act_um, mode, rt_down_um, rt_up_um, role, arg, dks_um, dks_code, game_key, remap, fnmap,
   *                adv_type, printed_code]   (0 = default) */
  function keySig(t) {
    const mode = t[2] | 0, role = t[5] | 0, dd = t[7] | 0;
    const s = mode ? [mode, t[1] || DEF.first, t[3] || DEF.rt, t[4] || DEF.rt] : [0, t[1] | 0]; /* act 0 = in the game set */
    s.push(role, role === 1 || role === 2 || role === 4 ? t[6] | 0 : 0, dd, dd ? t[8] | 0 : 0);
    return s.join(",");
  }
  function outOf(name, what, um, lo, hi) {
    if (um < lo || um > hi) throw new Error(`${name}: ${what} ${mmRu(um)} мм вне ${mmRu(lo)}–${mmRu(hi)}`);
  }
  /* console commands that turn a key into tuple t: `key NAME default`, then only what is not default (key_apply) */
  function keyCmds(name, t) {
    const out = [`key ${name} default`], q = (s) => out.push(`key ${name} ${s}`);
    const act = t[1] | 0, mode = t[2] | 0, rtd = t[3] | 0, rtu = t[4] | 0, role = t[5] | 0, arg = t[6] | 0;
    const dd = t[7] | 0, dc = t[8] | 0;
    if (mode > 2) throw new Error(`${name}: неизвестный режим ${mode}`);
    if (mode === 0) {
      if (act) { outOf(name, "точка срабатывания", act, 100, 3400); q(`act ${mmArg(act)}`); }
    } else {
      const low = act > 0 && act < 300; /* `first` takes 0.3..3.4: a lower first point goes as `act`, then `rt` */
      if (rtd) outOf(name, "шаг вниз", rtd, 20, 2000);
      if (rtu) outOf(name, "шаг вверх", rtu, 20, 2000);
      if (low) { outOf(name, "первое нажатие", act, 100, 3400); q(`act ${mmArg(act)}`); }
      if (rtd || rtu || low || (mode === 1 && !act)) q(`rt ${mmArg(rtd || DEF.rt)} ${mmArg(rtu || DEF.rt)}`);
      if (act && !low) { outOf(name, "первое нажатие", act, 300, 3400); q(`first ${mmArg(act)}`); }
      if (mode === 2) q("cont"); /* last: `act` / `first` / `rt` set the mode themselves */
    }
    if (role === 1) {
      const ax = arg & 7;
      if (ax > 5) throw new Error(`${name}: неизвестная ось ${arg}`);
      q(`axis ${AXES[ax]}${arg & AXIS_NEG ? "-" : ax < 4 ? "+" : ""}`);
    } else if (role === 2) {
      if (arg > 127) throw new Error(`${name}: нота MIDI ${arg} больше 127`);
      q(`midi ${arg}`);
    } else if (role === 3) {
      q("off");
    } else if (role === 4) {
      if (arg > 7) throw new Error(`${name}: неизвестное действие мыши ${arg}`);
      q(`mouse ${MOUSE[arg]}`);
    } else if (role) {
      throw new Error(`${name}: неизвестная роль ${role}`);
    }
    if (dd) {
      outOf(name, "точка DKS", dd, 1000, 3500);
      if (!(dc > 0 && dc < 256)) throw new Error(`${name}: у DKS нет кода`);
      q(`dks ${mmArg(dd)} ${hex(dc)}`);
    }
    return out;
  }

  /* advanced keys, adv json: [name, type, a, b, ms10, c0, c1, c2, c3, m0, m1, m2, m3]; type 1 Mod-Tap, 2 Toggle, 3 DKS */
  function dksBinds(a) {
    const b = [];
    for (let i = 0; i < 4; i++) if (a[5 + i] && a[9 + i]) b.push([a[5 + i], a[9 + i]]);
    return b;
  }
  function advSig(a) {
    if (!a || !a[1]) return "0";
    if (a[1] === 1) return [1, a[2], a[3], a[4] || DEF.mtMs / 10].join(",");
    if (a[1] === 2) return [2, a[2]].join(",");
    if (a[1] === 3) return [3, a[2] || DEF.d1 / 20, a[3] || DEF.d2 / 20, ...dksBinds(a).map((x) => x.join(":"))].join(",");
    return "?" + a.slice(1).join(",");
  }
  function advCmds(name, a) {
    if (!a || !a[1]) return [`adv ${name} off`];
    if (a[1] === 1) {
      if (!(a[2] > 0 && a[3] > 0)) throw new Error(`${name}: у Mod-Tap нет кода`);
      return [`adv ${name} mt ${hex(a[2])} ${hex(a[3])}${a[4] ? " " + a[4] * 10 : ""}`];
    }
    if (a[1] === 2) return [`adv ${name} toggle${a[2] ? " " + hex(a[2]) : ""}`];
    if (a[1] === 3) {
      const d1 = (a[2] || DEF.d1 / 20) * 20, d2 = (a[3] || DEF.d2 / 20) * 20, b = dksBinds(a);
      if (!(d1 >= 300 && d2 > d1 + 300 && d2 <= 3550)) throw new Error(`${name}: точки DKS ${mmRu(d1)} и ${mmRu(d2)} мм не годятся`);
      if (!b.length || b.some(([, m]) => m > 127)) throw new Error(`${name}: у DKS нет кодов`);
      return [`adv ${name} dks ${mmArg(d1)} ${mmArg(d2)} ${b.map(([c, m]) => hex(c) + ":" + hex(m)).join(" ")}`];
    }
    throw new Error(`${name}: неизвестный тип продвинутой клавиши ${a[1]}`);
  }

  /* the game mode: only what differs (0 = default) */
  function gamePlan(cur, f) {
    const items = [], cmds = [];
    for (const [k, d, ru] of [["first", DEF.first, "первое нажатие"], ["rt", DEF.rt, "шаг rapid trigger"], ["dz", DEF.dz, "мёртвая зона"]]) {
      if (typeof f[k] !== "number") continue;
      const a = cur[k] || d, b = f[k] || d;
      if (a === b) continue;
      if (b < 20 || b > 3400) throw new Error(`игровой режим: ${ru} ${mmRu(b)} мм вне 0,02–3,40`);
      cmds.push(`game ${k} ${mmArg(b)}`);
      items.push({ what: ru, from: mmRu(a) + " мм", to: mmRu(b) + " мм" });
    }
    if (typeof f.game === "number") {
      const a = socdOf(cur.game | 0), b = socdOf(f.game);
      if (a !== b) { cmds.push(`game socd ${b}`); items.push({ what: "SOCD", from: `«${SOCD_RU[a]}»`, to: `«${SOCD_RU[b]}»` }); }
      if (((cur.game | 0) & GAME_ON) !== (f.game & GAME_ON)) {
        cmds.push(f.game & GAME_ON ? "game on" : "game off");
        items.push({ what: "Fn+G", from: cur.game & GAME_ON ? "включён" : "выключен", to: f.game & GAME_ON ? "включён" : "выключен" });
      }
    }
    return { cmds, items };
  }

  /* a profile file against the keyboard -> what changes and the console commands, in order: keys, remaps, advanced
   * keys, game mode, name. opt: {setName, slot (1..4), curName} */
  function planImport(cur, curAdv, data, opt) {
    opt = opt || {};
    const plan = { cmds: [], keys: [], remap: [], fnmap: [], adv: [], game: [], name: null, unknown: [], errors: [] };
    const curBy = new Map(cur.keys.map((t) => [t[0], t]));
    const maps = cur.keys.length > 0 && cur.keys.every((t) => t.length > 12);
    const kc = [], rc = [], ac = [];
    let gc = [], noMaps = false;
    for (const t of data.cfg.keys) {
      const c = curBy.get(t[0]);
      if (!c) { plan.unknown.push(t[0]); continue; }
      if (keySig(c) !== keySig(t)) {
        try { kc.push(...keyCmds(t[0], t)); plan.keys.push(t[0]); } catch (e) { plan.errors.push(e.message); }
      }
      if (t.length > 11) {
        for (const [i, list, word] of [[10, plan.remap, "remap"], [11, plan.fnmap, "fnmap"]]) {
          const want = t[i] | 0;
          if (!maps) { if (want) noMaps = true; continue; }
          if ((c[i] | 0) === want) continue;
          if (want > 255) { plan.errors.push(`${t[0]}: код ${want} больше 0xFF`); continue; }
          rc.push(`${word} ${t[0]} ${want ? hex(want) : "default"}`);
          list.push({ name: t[0], code: want });
        }
      }
    }
    if (Array.isArray(data.adv)) {
      const ca = new Map((curAdv || []).map((a) => [a[0], a])), fa = new Map(data.adv.map((a) => [a[0], a]));
      const inFile = new Set(data.cfg.keys.map((t) => t[0]));
      for (const n of fa.keys()) if (!curBy.has(n) && !plan.unknown.includes(n)) plan.unknown.push(n);
      if (!maps && data.adv.length) noMaps = true;
      for (const t of maps ? cur.keys : []) {
        const n = t[0];
        if (!inFile.has(n) && !fa.has(n)) continue; /* the file says nothing about this key */
        if (advSig(ca.get(n)) === advSig(fa.get(n))) continue;
        try { ac.push(...advCmds(n, fa.get(n))); plan.adv.push({ name: n, type: fa.has(n) ? fa.get(n)[1] : 0 }); } catch (e) { plan.errors.push(e.message); }
      }
    }
    if (noMaps) plan.errors.push("прошивка клавиатуры не знает переназначений и продвинутых клавиш — обнови прошивку");
    try { const g = gamePlan(cur, data.cfg); plan.game = g.items; gc = g.cmds; } catch (e) { plan.errors.push(e.message); }
    let nameCmd = null;
    if (opt.setName != null && opt.slot) {
      const nm = cleanName(clipBytes(cleanName(opt.setName), NAME_BYTES));
      if (nm !== (opt.curName || "")) { plan.name = nm; nameCmd = nm ? `profile name ${opt.slot} ${nm}` : `profile name ${opt.slot}`; }
    }
    plan.cmds = [...kc, ...rc, ...ac, ...gc, ...(nameCmd ? [nameCmd] : [])];
    return plan;
  }

  /* {format:"keytrace-profile", v:1, name, cfg, adv} -> {ok, data:{name, cfg, adv|null}} or {ok:false, error} */
  function validateProfile(o) {
    const bad = (error) => ({ ok: false, error });
    if (!o || typeof o !== "object" || Array.isArray(o)) return bad("в файле не объект JSON");
    if (o.format !== "keytrace-profile") return bad("это не профиль keytrace (нет \"format\": \"keytrace-profile\")");
    if (o.v !== 1) return bad(typeof o.v === "number" && o.v > 1 ? `файл из более новой версии keytrace (v${o.v}) — обнови приложение` : "неизвестная версия файла");
    const c = o.cfg;
    if (!c || typeof c !== "object" || !Array.isArray(c.keys) || !c.keys.length) return bad("в файле нет настроек клавиш (cfg.keys)");
    const isNum = (x) => Number.isInteger(x) && x >= 0 && x < 65536;
    const seen = new Set();
    for (let i = 0; i < c.keys.length; i++) {
      const t = c.keys[i];
      if (!Array.isArray(t) || typeof t[0] !== "string" || !t[0] || t.length < 9 || !t.slice(1).every(isNum))
        return bad(`испорчена клавиша №${i + 1} в cfg.keys`);
      if (seen.has(t[0])) return bad(`клавиша «${t[0]}» в файле дважды`);
      seen.add(t[0]);
    }
    for (const k of ["game", "first", "rt", "dz"]) if (c[k] !== undefined && !isNum(c[k])) return bad(`испорчено поле cfg.${k}`);
    let adv = null;
    if (o.adv !== undefined) {
      if (!Array.isArray(o.adv)) return bad("поле adv — не список");
      for (let i = 0; i < o.adv.length; i++) {
        const a = o.adv[i];
        if (!Array.isArray(a) || typeof a[0] !== "string" || a.length < 13 || !a.slice(1, 13).every((x) => Number.isInteger(x) && x >= 0 && x < 256))
          return bad(`испорчена продвинутая клавиша №${i + 1} в adv`);
      }
      adv = o.adv;
    }
    const name = typeof o.name === "string" ? cleanName(clipBytes(cleanName(o.name), NAME_BYTES)) : "";
    return { ok: true, data: { name, cfg: c, adv } };
  }

  /* the file: readable, one key per line */
  function formatProfile(o) {
    const J = JSON.stringify, head = {};
    for (const k of Object.keys(o.cfg)) if (k !== "keys") head[k] = o.cfg[k];
    const h = J(head);
    const cfg = (h === "{}" ? "{" : h.slice(0, -1) + ",") + '"keys":[\n' + o.cfg.keys.map((t) => "    " + J(t)).join(",\n") + "\n  ]}";
    const adv = o.adv && o.adv.length ? "[\n" + o.adv.map((a) => "    " + J(a)).join(",\n") + "\n  ]" : "[]";
    const top = ["format", "v", "name", "exported"].filter((k) => o[k] !== undefined).map((k) => `  ${J(k)}: ${J(o[k])},`);
    return ["{", ...top, `  "cfg": ${cfg},`, `  "adv": ${adv}`, "}"].join("\n") + "\n";
  }

  /* a model of the firmware's console for profiles, keys, remaps, advanced keys and the game mode (main.c, profiles.c,
   * key_apply): the demo runs on it, and the tests check the generated commands with it */
  function makeModel(names, codes) {
    const blank = () => ({ v: 1, game: 0, first: 0, rt: 0, dz: 0, def: DEF.act, pre: 28250, k: 7500, profile: 0,
      keys: names.map((n) => [n, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, codes[n] || 0]) });
    const clone = (x) => JSON.parse(JSON.stringify(x));
    const m = { active: 0, profiles: [0, 1, 2, 3].map((i) => ({ name: "", used: i === 0, cfg: blank(), adv: [] })) };
    const live = () => m.profiles[m.active];
    const find = (cfg, n) => cfg.keys.find((t) => t[0].toLowerCase() === String(n).toLowerCase());
    const q20 = (um) => Math.floor((um + 10) / 20) * 20;
    function parseMm(s) { /* parse_mm: "1.25" -> 1250 um; null = not a number */
      const r = /^(\d*)(?:[.,](\d*))?/.exec(s);
      if (!r || (!r[1] && r[2] === undefined)) return null;
      const frac = (r[2] || "").slice(0, 3);
      return (+r[1] || 0) * 1000 + (frac ? Math.floor(+frac * 1000 / 10 ** frac.length) : 0);
    }
    function codeOf(n) { /* code_of_name */
      if (/^[0-9]./.test(n)) {
        const hx = n.startsWith("0x"), digits = hx ? n.slice(2) : n;
        if (!(hx ? /^[0-9a-fA-F]*$/ : /^[0-9]+$/).test(digits)) return -1;
        const v = digits ? parseInt(digits, hx ? 16 : 10) : 0;
        return v < 256 ? v : -1;
      }
      const t = find(live().cfg, n);
      return t ? t[13] : -1;
    }
    function refresh(cfg) {
      for (const t of cfg.keys)
        t[9] = cfg.game & GAME_ON && GAME_SET.includes(t[0]) && !t[2] && !t[1] && !t[5] ? 1 : 0;
    }
    function keyApply(t, a) {
      let r, um, u2;
      if ((r = /^act (\S+)/.exec(a))) {
        um = parseMm(r[1]);
        if (um === null || um < 100 || um > 3400) return false;
        t[2] = 0; t[1] = q20(um);
      } else if ((r = /^rt (\S+)(?: (\S+))?/.exec(a))) {
        um = parseMm(r[1]);
        u2 = r[2] !== undefined ? parseMm(r[2]) : um;
        if (um === null || u2 === null || um < 20 || um > 2000 || u2 < 20 || u2 > 2000) return false;
        t[2] = 1; t[3] = q20(um); t[4] = q20(u2);
      } else if (a === "normal") { t[2] = 0; t[1] = 0;
      } else if (a === "hid" || a === "key") { t[5] = 0;
      } else if (a === "off") { t[5] = 3;
      } else if ((r = /^midi (\d*)/.exec(a))) {
        if (+r[1] > 127) return false;
        t[5] = 2; t[6] = +r[1] || 0;
      } else if ((r = /^axis (..)(.?)/.exec(a))) {
        const ax = AXES.indexOf(r[1]);
        if (ax < 0) return false;
        t[5] = 1; t[6] = ax | (r[2] === "-" ? AXIS_NEG : 0);
      } else if ((r = /^first (\S+)/.exec(a))) {
        um = parseMm(r[1]);
        if (um === null || um < 300 || um > 3400) return false;
        t[2] = 1; t[1] = q20(um);
      } else if (a === "cont") {
        if (t[2] === 0) { t[3] = t[3] || DEF.rt; t[4] = t[4] || DEF.rt; }
        t[2] = 2;
      } else if (a === "dks off") { t[7] = 0; t[8] = 0;
      } else if ((r = /^dks (\S+) (\S+)$/.exec(a))) {
        um = parseMm(r[1]);
        const c = codeOf(r[2]);
        if (um === null || um < 1000 || um > 3500 || c <= 0) return false;
        t[7] = q20(um); t[8] = c;
      } else if ((r = /^mouse (\S+)$/.exec(a))) {
        const i = MOUSE.indexOf(r[1]);
        if (i < 0) return false;
        t[5] = 4; t[6] = i;
      } else if (a === "default") { for (let i = 1; i <= 8; i++) t[i] = 0;
      } else {
        return false;
      }
      return true;
    }
    function advApply(t, words) {
      const w = words;
      if (w[0] === "off") return null;
      if (w[0] === "mt" && w.length >= 3) {
        const a = codeOf(w[1]), b = codeOf(w[2]), ms = w[3] ? parseInt(w[3], 10) || 0 : 0;
        if (!(a > 0 && b > 0 && ms <= 2550)) return false;
        return [t[0], 1, a, b, Math.floor(ms / 10), 0, 0, 0, 0, 0, 0, 0, 0];
      }
      if (w[0] === "toggle") {
        const a = w.length >= 2 ? codeOf(w[1]) : 0;
        if (a < 0) return false;
        return [t[0], 2, a, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0];
      }
      if (w[0] === "dks" && w.length >= 4) {
        const d1 = parseMm(w[1]), d2 = parseMm(w[2]);
        if (!(d1 !== null && d2 !== null && d1 >= 300 && d2 > d1 + 300 && d2 <= 3550)) return false;
        const v = [t[0], 3, Math.floor((d1 + 10) / 20), Math.floor((d2 + 10) / 20), 0, 0, 0, 0, 0, 0, 0, 0, 0];
        const binds = w.slice(3, 7);
        for (let b = 0; b < binds.length; b++) {
          const i = binds[b].indexOf(":");
          if (i < 0) return false;
          const c = codeOf(binds[b].slice(0, i)), ms = binds[b].slice(i + 1);
          const mask = /^0x[0-9a-fA-F]+$/.test(ms) ? parseInt(ms, 16) : /^\d+$/.test(ms) ? +ms : -1;
          if (!(c > 0 && mask > 0 && mask < 128)) return false;
          v[5 + b] = c; v[9 + b] = mask;
        }
        return v;
      }
      return false;
    }
    m.exec = function (line) {
      const ok = (lines) => ({ ok: true, lines: lines || [], error: null });
      const err = (e) => ({ ok: false, lines: [], error: e });
      const P = m.profiles, cur = live();
      let r;
      if (line === "profile" || line === "profile json")
        return ok([JSON.stringify({ active: m.active, profiles: P.map((p) => ({ name: p.name, used: p.used ? 1 : 0 })) })]);
      if (line === "cfg json") { cur.cfg.profile = m.active; refresh(cur.cfg); return ok([JSON.stringify(cur.cfg)]); }
      if (line === "adv json") return ok([JSON.stringify({ adv: cur.adv })]);
      if ((r = /^profile ([1-4])$/.exec(line))) {
        const n = +r[1] - 1;
        if (!P[n].used) P[n] = { name: "", used: true, cfg: blank(), adv: [] };
        m.active = n;
        return ok();
      }
      if ((r = /^profile name ([1-4])(?: (.*))?$/.exec(line))) {
        const n = +r[1] - 1, s = r[2] || "";
        if (bytes(s) > NAME_BYTES) return err("flash write failed");
        if (!P[n].used) Object.assign(P[n], { used: true, cfg: clone(cur.cfg), adv: clone(cur.adv) }); /* as profiles.c */
        P[n].name = s;
        return ok();
      }
      if ((r = /^profile copy ([1-4]) ([1-4])$/.exec(line))) {
        const a = +r[1] - 1, b = +r[2] - 1;
        if (a === b) return err("flash write failed");
        const src = P[a].used ? P[a] : cur; /* profiles.c: an empty source copies the current settings */
        P[b] = { name: P[b].name, used: true, cfg: clone(src.cfg), adv: clone(src.adv) };
        return ok();
      }
      if ((r = /^profile reset ([1-4])$/.exec(line))) {
        const n = +r[1] - 1;
        P[n] = { name: P[n].name, used: true, cfg: blank(), adv: [] };
        return ok();
      }
      if (line.startsWith("profile ")) return err("usage: profile [json] | profile 1..4 | profile name N TEXT | profile copy A B | profile reset N");
      if ((r = /^key (\S+)(?: (.*))?$/.exec(line))) {
        const all = r[1] === "all", list = all ? cur.cfg.keys : [find(cur.cfg, r[1])].filter(Boolean);
        if (!list.length) return err("no such key (names as in `keys`: W, Space, LShift, Backspace ...)");
        if (!r[2]) return ok([`${list[0][0]}: ...`]);
        for (const t of list) if (!keyApply(t, r[2])) return err("usage: key NAME|all  act 0.1..3.4 | rt DOWN [UP] | ...");
        refresh(cur.cfg);
        return ok(["ok saved"]);
      }
      if ((r = /^(remap|fnmap) (\S+)(?: (\S+))?$/.exec(line))) {
        const t = find(cur.cfg, r[2]), v = r[3] || "", code = v === "default" ? 0 : codeOf(v);
        if (!t || code < 0 || !v) return err("usage: remap|fnmap NAME KEY|0xCODE|default");
        t[r[1] === "remap" ? 10 : 11] = code;
        return ok(["ok saved"]);
      }
      if ((r = /^adv (\S+) (.+)$/.exec(line))) {
        const t = find(cur.cfg, r[1]), v = t ? advApply(t, r[2].trim().split(/\s+/)) : false;
        if (v === false) return err("usage: adv NAME off | mt TAP HOLD [MS] | toggle [KEY] | dks D1 D2 KEY:MASK [KEY:MASK..]");
        const order = cur.cfg.keys.map((k) => k[0]);
        cur.adv = cur.adv.filter((a) => a[0] !== t[0]).concat(v ? [v] : []).sort((a, b) => order.indexOf(a[0]) - order.indexOf(b[0]));
        t[12] = v ? v[1] : 0;
        return ok(["ok saved"]);
      }
      if (line === "game" || line.startsWith("game ")) {
        const a = line.slice(5), g = cur.cfg;
        let b = g.game;
        if (a === "on") b |= GAME_ON;
        else if (a === "off") b &= ~GAME_ON;
        else if (a === "socd last") b &= ~(SOCD_NEUTRAL | SOCD_OFF | SOCD_DEEP);
        else if (a === "socd deep") b = (b & ~(SOCD_NEUTRAL | SOCD_OFF)) | SOCD_DEEP;
        else if (a === "socd neutral") b = (b & ~(SOCD_OFF | SOCD_DEEP)) | SOCD_NEUTRAL;
        else if (a === "socd off") b |= SOCD_OFF;
        else if ((r = /^(first|rt|dz) (.*)$/.exec(a))) {
          const um = parseMm(r[2]);
          if (!um || um < 20 || um > 3400) return err("usage: game first 0.3..3.4 | game rt 0.02..2.0 | game dz 0.0..1.0 (mm)");
          g[r[1]] = q20(um);
        } else if (a) return err("usage: game [on|off|socd last|socd deep|socd neutral|socd off|reset|log]");
        g.game = b;
        refresh(g);
        return ok(["game mode ..."]);
      }
      return err("commands: name, name 1..3 <text>, name 1..3 default, pair 1..3, mode usb|1|2|3|dongle, ...");
    };
    return m;
  }

  const API = { USAGES, BY_CODE, BY_EVENT, KEY_HID, DEF, hidOfEvent, hex, capOf, nameOf, bytes, clipBytes, cleanName,
    keySig, keyCmds, advSig, advCmds, gamePlan, planImport, validateProfile, formatProfile, makeModel };
  if (typeof module !== "undefined" && module.exports) module.exports = API;
  if (typeof window === "undefined" || typeof document === "undefined" || !window.keytrace) return;

  /* ================= экран ================= */
  const K = window.keytrace;
  K.profilesApi = API; /* for tests in the page */
  const HOT = ["Z", "X", "C", "V"];
  const GROUPS = [["letters", "Буквы"], ["digits", "Цифры и знаки"], ["edit", "Управление"], ["f", "F1–F24"],
                  ["mods", "Модификаторы"], ["num", "Цифровой блок"], ["other", "Прочее"]];
  /* what the firmware does with Fn when the Fn layer has nothing for the key (main.c on_key, keyboard.c, demos.c) */
  const FN = {};
  ["1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "="].forEach((n, i) => { FN[n] = { cap: "F" + (i + 1), title: `F${i + 1}` }; });
  Object.assign(FN, {
    E: { cap: "BT 1", title: "Bluetooth 1; удержать 3 с — сопряжение" },
    R: { cap: "BT 2", title: "Bluetooth 2; удержать 3 с — сопряжение" },
    T: { cap: "BT 3", title: "Bluetooth 3; удержать 3 с — сопряжение" },
    Y: { cap: "2,4 ГГц", title: "радио 2,4 ГГц (донгл); удержать 3 с — сопряжение" },
    U: { cap: "USB", title: "снова по кабелю" },
    Z: { cap: "Проф. 1", title: "профиль 1" }, X: { cap: "Проф. 2", title: "профиль 2" },
    C: { cap: "Проф. 3", title: "профиль 3" }, V: { cap: "Проф. 4", title: "профиль 4" },
    Tab: { cap: "Настройка", title: "настройка точки срабатывания на самой клавиатуре" },
    G: { cap: "Игра", title: "игровой режим вкл / выкл" },
    B: { cap: "Заряд", title: "заряд батареи на цифровом ряду" },
    D: { cap: "Глубина", title: "демо: глубиномер" },
    M: { cap: "Магнит", title: "демо: магнитометр" },
    W: { cap: "Весы", title: "демо: весы" },
    S: { cap: "Змейка", title: "игра «Змейка»" },
    P: { cap: "Прогноз", title: "демо: подсказка следующей клавиши" },
    K: { cap: "Карта", title: "демо: тепловая карта (ещё раз — карта ошибок)" },
    L: { cap: "Касание", title: "тренировка лёгкого касания" },
    H: { cap: "Hello", title: "макрос «Hello, world»", fixed: true },
  });

  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const sleep = (t) => new Promise((r) => setTimeout(r, t));
  const plural = (n, one, few, many) => {
    const a = Math.abs(Math.round(n)) % 100, b = a % 10;
    return a > 10 && a < 20 ? many : b === 1 ? one : b >= 2 && b <= 4 ? few : many;
  };
  const capKey = (n) => (n === "Space" ? "Пробел" : (K.LEGEND[n] && K.LEGEND[n].en) || n);

  const sec = K.addTab("profiles", "Профили");
  sec.innerHTML = `
    <div class="panel">
      <div class="panel-head">
        <div class="pr-titles">
          <h2>Профили</h2>
          <p class="hint">Четыре набора настроек в самой клавиатуре: точки срабатывания, rapid trigger, переназначения,
            продвинутые клавиши и игровой режим. На клавиатуре переключаются через Fn+Z / X / C / V.</p>
        </div>
        <div class="controls"><span class="pr-state" id="pr-state"></span><button class="btn ghost" id="pr-reload">Обновить</button></div>
      </div>
      <div id="pr-prof-note"></div>
      <div class="pr-cards" id="pr-cards"></div>
    </div>
    <div class="panel">
      <div class="panel-head">
        <div class="pr-titles"><h2>Раскладка</h2><p class="hint" id="pr-map-hint"></p></div>
        <div class="controls">
          <span class="pr-count" id="pr-count"></span>
          <span class="pr-layer-reset" id="pr-layer-reset"></span>
          <div class="seg" id="pr-layer"><button data-layer="base" class="on">Обычный слой</button><button data-layer="fn">Слой Fn</button></div>
        </div>
      </div>
      <div id="pr-map-note"></div>
      <div class="kb" id="pr-kb"></div>
      <div class="pr-legend" id="pr-legend"></div>
      <div class="pr-picker" id="pr-picker" hidden></div>
    </div>
    <div class="panel" id="pr-file-panel">
      <div class="panel-head">
        <div class="pr-titles"><h2>Файл профиля</h2><p class="hint">Активный профиль целиком — в файл JSON: сохранить на потом,
          поделиться, перенести на другую FUN68. При загрузке видно, что изменится; в клавиатуру уходят только отличия.</p></div>
        <div class="controls">
          <button class="btn" id="pr-export">Скачать активный профиль</button>
          <button class="btn primary" id="pr-open">Загрузить из файла…</button>
          <input type="file" id="pr-file" accept=".json,application/json" hidden>
        </div>
      </div>
      <div id="pr-import"></div>
    </div>`;

  const $ = (id) => sec.querySelector("#" + id);
  const kb = K.buildKeyboard($("pr-kb"));
  for (const [n, el] of Object.entries(kb)) el.dataset.k = n;
  const NAMES = K.ROWS.flat().map((r) => r[0]);

  const st = {
    loaded: false, loading: null, old: false, noMaps: false,
    active: 0, profiles: [0, 1, 2, 3].map(() => ({ name: "", used: false })),
    cfg: null, adv: [],
    busy: false, cardMode: null, focusName: false,
    layer: "base", sel: null, group: "letters", capture: false, captureTimer: 0, eatUp: null, pickMsg: null, resetAsk: false,
    imp: null,
  };
  let tabOpen = false, model = null, toastTimer = 0;

  /* ---------- talking to the keyboard (or to the model in the demo) ---------- */
  const connected = () => K.demo || !!(K.board && K.board.connected);
  function demoModel() {
    if (model) return model;
    model = makeModel(NAMES, KEY_HID);
    for (const c of ["profile name 1 Печать", "remap CapsLock 0x2a", "fnmap I 0x52", "fnmap J 0x50", "fnmap K 0x51",
      "fnmap L 0x4f", "fnmap Backspace 0x4c", "adv ; mt 0x33 0xe0 200", "key Space act 1.60",
      "profile 2", "profile name 2 Игры", "game first 0.80", "game rt 0.10", "game socd deep", "game on",
      "key W dks 3.00 0xe1", "key LGui off", "key Q rt 0.10 0.10", "key E first 0.60", "remap CapsLock 0xe0", "profile 1"]) {
      const r = model.exec(c);
      if (!r.ok) console.warn("profiles demo:", c, r.error);
    }
    return model;
  }
  async function run(text) {
    if (K.demo) {
      await sleep(/ json$/.test(text) ? 12 : 45); /* a flash write takes ~30-60 ms on the keyboard */
      return Object.assign({ timeout: false }, demoModel().exec(text));
    }
    const b = K.board;
    if (!b || !b.connected) return { ok: false, lines: [], error: null, timeout: true };
    /* `key` / `remap` / `adv` answer "ok saved": Board resolves only on a bare "ok", so these come back after `wait` ms
     * of silence with "ok saved" among the lines - short wait, and that line counts as ok */
    const saving = /^(key|remap|fnmap|adv) /.test(text);
    const r = await b.cmd(text, saving ? (b.air ? 2500 : 900) : 2500);
    const ok = !!r.ok || (!r.error && r.lines.some((l) => /^ok\b/.test(l)));
    return { ok, lines: r.lines || [], error: r.error || null, timeout: !ok && !r.error };
  }
  function failText(text, r) {
    if (r.timeout) return "клавиатура не ответила";
    const e = r.error || "";
    if (/^commands:/.test(e)) return "прошивка не знает этой команды — обнови прошивку";
    const maybeOld = /\bcont\b|socd deep|^(adv|remap|fnmap|profile) /.test(text) && /^usage/.test(e);
    return `ответ «${e}»${maybeOld ? " — возможно, прошивка старая: обнови её" : ""}`;
  }
  function jsonOf(r) {
    const l = (r.lines || []).find((x) => x.startsWith("{"));
    try { return l ? JSON.parse(l) : null; } catch (e) { return null; }
  }
  async function loadProfiles() {
    const r = await run("profile json");
    const j = jsonOf(r);
    if (!j || !Array.isArray(j.profiles)) { st.old = !!r.error; return false; }
    const prof = [0, 1, 2, 3].map((i) => ({ name: String((j.profiles[i] || {}).name || ""), used: !!(j.profiles[i] || {}).used }));
    const act = Math.min(3, Math.max(0, j.active | 0));
    const changed = JSON.stringify(prof) !== JSON.stringify(st.profiles) || act !== st.active;
    st.profiles = prof;
    st.active = act;
    st.old = false;
    return changed;
  }
  function load(quiet) {
    if (st.loading) return st.loading;
    st.loading = (async () => {
      if (!connected()) { Object.assign(st, { loaded: false, cfg: null, adv: [], old: false, sel: null }); paintAll(); return; }
      if (!quiet) setState("читаю настройки…");
      await loadProfiles();
      const c = jsonOf(await run("cfg json"));
      st.cfg = c && Array.isArray(c.keys) ? c : null;
      st.noMaps = !!st.cfg && st.cfg.keys.some((t) => t.length < 13);
      const a = jsonOf(await run("adv json"));
      st.adv = a && Array.isArray(a.adv) ? a.adv : [];
      st.loaded = !!st.cfg;
      if (st.sel && !tuple(st.sel)) st.sel = null;
      setState(st.cfg ? "" : "клавиатура не прислала настройки (cfg json)", !st.cfg);
      paintAll();
    })().finally(() => { st.loading = null; });
    return st.loading;
  }
  const tuple = (n) => (st.cfg ? st.cfg.keys.find((t) => t[0] === n) : null);
  const advOf = (n) => st.adv.find((a) => a[0] === n);
  const printed = (n) => { const t = tuple(n); return (t && t[13]) || KEY_HID[n] || 0; };
  const profName = (i) => st.profiles[i].name || `Профиль ${i + 1}`;
  const quoted = (i) => (st.profiles[i].name ? ` «${st.profiles[i].name}»` : "");

  function setState(text, bad) {
    const el = $("pr-state");
    el.textContent = text || "";
    el.classList.toggle("bad", !!bad);
  }
  function toast(text) {
    let t = document.querySelector(".pr-toast");
    if (!t) {
      t = document.createElement("div");
      t.className = "pr-toast";
      t.setAttribute("role", "status");
      t.setAttribute("aria-live", "polite");
      document.body.appendChild(t);
    }
    t.textContent = text;
    t.classList.add("show");
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => t.classList.remove("show"), 2800);
  }
  const flashBtn = `<button class="btn" data-go="flash">Открыть «Прошивку»</button>`;
  function paintAll() { paintCards(); paintMap(); renderPicker(); renderImport(); }

  /* ---------- profiles ---------- */
  function summary() {
    if (!st.cfg) return "";
    const tuned = st.cfg.keys.filter((t) => keySig(t) !== "0,0,0,0,0,0").length;
    const re = st.cfg.keys.filter((t) => t[10]).length, fn = st.cfg.keys.filter((t) => t[11]).length;
    const parts = [];
    if (tuned) parts.push(`${tuned} ${plural(tuned, "клавиша настроена", "клавиши настроены", "клавиш настроено")}`);
    if (re) parts.push(`${re} ${plural(re, "переназначение", "переназначения", "переназначений")}`);
    if (fn) parts.push(`${fn} на Fn`);
    if (st.adv.length) parts.push(`${st.adv.length} ${plural(st.adv.length, "продвинутая", "продвинутые", "продвинутых")}`);
    if (st.cfg.game & GAME_ON) parts.push("игровой режим");
    return parts.length ? parts.join(" · ") : "заводские настройки";
  }
  function cardHtml(i) {
    const p = st.profiles[i], active = st.loaded && !st.old && i === st.active, used = p.used;
    const can = st.loaded && !st.busy && !st.old;
    const mode = st.cardMode && st.cardMode.i === i ? st.cardMode : null;
    const dis = (x) => (x ? "" : " disabled");
    let body;
    if (mode && mode.kind === "rename") {
      const b = bytes(cleanName(mode.value)), over = b > NAME_BYTES;
      body = `<div class="pr-rename">
          <input class="pr-input${over ? " over" : ""}" data-role="name" value="${esc(mode.value)}" placeholder="Профиль ${i + 1}" spellcheck="false" autocomplete="off" aria-label="Имя профиля ${i + 1}">
          <div class="pr-row"><span class="pr-bytes${over ? " over" : ""}">${b} / ${NAME_BYTES} байт</span><span class="pr-gap"></span>
            <button class="btn primary" data-act="name-save"${dis(!over && !st.busy)}>Сохранить</button><button class="btn ghost" data-act="cancel">Отмена</button></div>
          ${!used && !active ? `<div class="pr-small">Профиль создастся копией активного «${esc(profName(st.active))}» — так устроена прошивка.</div>` : ""}
        </div>`;
    } else if (mode && mode.kind === "copy") {
      body = `<div class="pr-small">Скопировать «${esc(profName(i))}» в:</div>
        <div class="pr-targets">${[0, 1, 2, 3].filter((j) => j !== i).map((j) =>
          `<button class="btn" data-act="copy-to" data-j="${j}" title="${esc(profName(j))}"><b>${j + 1}</b> ${st.profiles[j].used ? esc(st.profiles[j].name || "") : "пустой"}</button>`).join("")}
          <button class="btn ghost" data-act="cancel">Отмена</button></div>`;
    } else if (mode && mode.kind === "copy-ok") {
      const j = mode.j, tp = st.profiles[j];
      body = `<div class="pr-confirm">${tp.used ? `Профиль ${j + 1}${esc(quoted(j))} будет заменён копией «${esc(profName(i))}». Имя у него останется своё.`
          : `Профиль ${j + 1} будет создан копией «${esc(profName(i))}».`}</div>
        <div class="pr-actions"><button class="btn ${tp.used ? "pr-danger" : "primary"}" data-act="copy-go"${dis(!st.busy)}>${tp.used ? "Заменить" : "Копировать"}</button>
          <button class="btn ghost" data-act="cancel">Отмена</button></div>`;
    } else if (mode && mode.kind === "reset") {
      body = `<div class="pr-confirm">Клавиши, переназначения, продвинутые клавиши и игровой режим вернутся к заводским. Имя останется.</div>
        <div class="pr-actions"><button class="btn pr-danger" data-act="reset-go"${dis(!st.busy)}>Сбросить</button><button class="btn ghost" data-act="cancel">Отмена</button></div>`;
    } else {
      body = `<div class="pr-actions">
          ${active ? "" : `<button class="btn primary" data-act="switch"${dis(can)}>Включить</button>`}
          <button class="btn ghost" data-act="rename"${dis(can)}>Имя</button>
          <button class="btn ghost" data-act="copy"${dis(can && used)}${used ? "" : ` title="пустой профиль копировать нечего"`}>Копировать…</button>
          <button class="btn ghost" data-act="reset"${dis(can && used)}>Сбросить</button>
        </div>`;
    }
    const sub = !st.loaded ? (connected() ? "…" : "нет связи") : !used ? "не создан — начнётся с заводских настроек" : active ? summary() : "хранится в клавиатуре";
    return `<div class="card pr-card${active ? " active" : ""}${st.loaded && !used ? " unused" : ""}${mode ? " editing" : ""}" data-i="${i}">
        <div class="pr-card-top"><span class="k">Профиль ${i + 1}</span>${active ? `<span class="pr-badge">активный</span>` : ""}
          <kbd class="pr-kbd" title="переключить на клавиатуре">Fn+${HOT[i]}</kbd></div>
        <div class="pr-name${p.name ? "" : " fallback"}" title="${esc(p.name)}">${esc(profName(i))}</div>
        <div class="s pr-sub">${esc(sub)}</div>
        ${body}
      </div>`;
  }
  function paintCards() {
    const note = $("pr-prof-note");
    note.innerHTML = st.old ? `<div class="pr-note"><span>Прошивка не знает профилей (<code>profile json</code> → error) — обнови прошивку.</span>${flashBtn}</div>`
      : !connected() ? `<div class="pr-note muted"><span>Подключи клавиатуру — кабелем, по Bluetooth или через свисток 2.4 ГГц: здесь появятся её профили и раскладка.</span></div>` : "";
    const box = $("pr-cards");
    box.innerHTML = [0, 1, 2, 3].map(cardHtml).join("");
    const inp = box.querySelector(".pr-input");
    if (inp && st.focusName) {
      st.focusName = false;
      inp.focus();
      inp.setSelectionRange(inp.value.length, inp.value.length);
    }
  }
  async function profileCmd(text, after) {
    if (st.busy) return false;
    st.busy = true;
    paintCards();
    const r = await run(text);
    st.busy = false;
    if (!r.ok) {
      setState(`не вышло: ${failText(text, r)}`, true);
      paintCards();
      return false;
    }
    st.cardMode = null;
    setState("");
    await after();
    return true;
  }
  async function switchTo(i) {
    const ok = await profileCmd(`profile ${i + 1}`, () => load(true));
    if (ok) toast(`Включён профиль ${i + 1}${quoted(i)}${K.demo ? " (демо)" : ""}`);
  }
  async function saveName(i) {
    const s = cleanName(st.cardMode.value);
    if (bytes(s) > NAME_BYTES) return;
    if (s === st.profiles[i].name) { st.cardMode = null; return paintCards(); }
    const ok = await profileCmd(s ? `profile name ${i + 1} ${s}` : `profile name ${i + 1}`, async () => { await loadProfiles(); paintAll(); });
    if (ok) toast(s ? `Профиль ${i + 1} теперь «${s}»` : `У профиля ${i + 1} больше нет имени`);
  }
  async function copyTo(i, j) {
    const ok = await profileCmd(`profile copy ${i + 1} ${j + 1}`, () => (j === st.active ? load(true) : loadProfiles().then(paintAll)));
    if (ok) toast(`«${profName(i)}» скопирован в профиль ${j + 1}`);
  }
  async function resetProfile(i) {
    const ok = await profileCmd(`profile reset ${i + 1}`, () => (i === st.active ? load(true) : loadProfiles().then(paintAll)));
    if (ok) toast(`Профиль ${i + 1}${quoted(i)} сброшен к заводским`);
  }
  $("pr-cards").addEventListener("click", (ev) => {
    const b = ev.target.closest("[data-act]");
    if (!b || b.disabled) return;
    const i = +b.closest(".pr-card").dataset.i, act = b.dataset.act;
    if (act === "switch") switchTo(i);
    else if (act === "rename") { st.cardMode = { i, kind: "rename", value: st.profiles[i].name }; st.focusName = true; paintCards(); }
    else if (act === "name-save") saveName(i);
    else if (act === "copy") { st.cardMode = { i, kind: "copy" }; paintCards(); }
    else if (act === "copy-to") { st.cardMode = { i, kind: "copy-ok", j: +b.dataset.j }; paintCards(); }
    else if (act === "copy-go") copyTo(i, st.cardMode.j);
    else if (act === "reset") { st.cardMode = { i, kind: "reset" }; paintCards(); }
    else if (act === "reset-go") resetProfile(i);
    else if (act === "cancel") { st.cardMode = null; paintCards(); }
  });
  $("pr-cards").addEventListener("input", (ev) => {
    if (ev.target.dataset.role !== "name" || !st.cardMode) return;
    st.cardMode.value = ev.target.value;
    const b = bytes(cleanName(ev.target.value)), over = b > NAME_BYTES, card = ev.target.closest(".pr-card");
    ev.target.classList.toggle("over", over);
    const cnt = card.querySelector(".pr-bytes");
    cnt.textContent = `${b} / ${NAME_BYTES} байт`;
    cnt.classList.toggle("over", over);
    card.querySelector('[data-act="name-save"]').disabled = over || st.busy;
  });
  $("pr-cards").addEventListener("keydown", (ev) => {
    if (ev.target.dataset.role !== "name" || !st.cardMode) return;
    if (ev.key === "Enter") { ev.preventDefault(); if (bytes(cleanName(st.cardMode.value)) <= NAME_BYTES) saveName(st.cardMode.i); }
    if (ev.key === "Escape") { ev.preventDefault(); st.cardMode = null; paintCards(); }
  });
  sec.addEventListener("click", (ev) => { /* «Открыть «Прошивку»» in the notes */
    const b = ev.target.closest("[data-go]");
    if (!b) return;
    const tab = document.querySelector(`.tab[data-view="${b.dataset.go}"]`);
    if (tab) tab.click();
  });
  $("pr-reload").onclick = () => load();

  /* ---------- the remap editor ---------- */
  function paintMap() {
    const fn = st.layer === "fn";
    $("pr-map-hint").innerHTML = fn
      ? "Что шлёт клавиша, пока держишь Fn. Серым — встроенное в прошивку, оранжевым — своё; своё перекрывает встроенное (кроме Fn+H — макрос срабатывает раньше слоя). Сохраняется сразу в активный профиль."
      : "Нажми клавишу на схеме, чтобы она слала другой код. Оранжевым — переназначенные: новая подпись, внизу — что было напечатано. Сохраняется сразу в активный профиль.";
    sec.querySelectorAll("#pr-layer button").forEach((b) => b.classList.toggle("on", b.dataset.layer === st.layer));
    $("pr-map-note").innerHTML = st.old || st.noMaps
      ? `<div class="pr-note"><span>Прошивка не знает переназначений (в <code>cfg json</code> нет полей remap / fnmap) — обнови прошивку.</span>${flashBtn}</div>` : "";
    const re = st.cfg ? st.cfg.keys.filter((t) => t[10]).length : 0, fnc = st.cfg ? st.cfg.keys.filter((t) => t[11]).length : 0;
    $("pr-count").textContent = st.cfg ? `переназначено: ${re} · на Fn: ${fnc}` : "";
    const n = fn ? fnc : re, lr = $("pr-layer-reset");
    lr.innerHTML = !n || !st.cfg ? "" : st.resetAsk
      ? `<span class="pr-ask">Сбросить ${n} ${plural(n, "назначение", "назначения", "назначений")} ${fn ? "слоя Fn" : "обычного слоя"}?</span>
         <button class="btn pr-danger" data-act="layer-reset-go"${st.busy ? " disabled" : ""}>Сбросить</button><button class="btn ghost" data-act="layer-reset-no">Нет</button>`
      : `<button class="btn ghost" data-act="layer-reset"${st.busy ? " disabled" : ""}>Сбросить слой</button>`;
    $("pr-legend").innerHTML = fn
      ? `<span class="pr-lg remap">своё</span><span class="pr-lg builtin">встроенное</span><span class="pr-lg none">с Fn ничего не шлёт</span><span class="pr-lg tag">MT · TG · DKS · мышь — особая роль, своих кодов нет</span>`
      : `<span class="pr-lg remap">переназначена</span><span class="pr-lg plain">как напечатано</span><span class="pr-lg tag">MT · TG · DKS · мышь — особая роль, переназначение не действует</span>`;
    paintKeys();
  }
  function roleTag(name) {
    const t = tuple(name), a = advOf(name);
    if (a && a[1]) return ["MT", "TG", "DKS"][a[1] - 1] || "adv";
    if (!t) return "";
    return ["", "pad", "midi", "выкл", "мышь"][t[5]] || "";
  }
  function paintKeys() {
    const fn = st.layer === "fn";
    for (const [name, el] of Object.entries(kb)) {
      const t = tuple(name), L = K.LEGEND[name] || { en: name };
      const code = t ? (fn ? t[11] : t[10]) | 0 : 0;
      /* main label top-left; base layer: Russian letter top-right, "было X" bottom-left when remapped;
       * Fn layer: the physical key bottom-left, so long built-in labels have the whole cap */
      let main = L.en || "", sub = !fn && L.ru ? L.ru : "", low = "", lowCls = "pr-was", cls = "", title = "";
      if (name === "Fn") {
        cls = fn ? "pr-fnkey" : "pr-locked";
        title = fn ? "Fn зажата: так выглядит слой Fn" : "Fn не переназначается — ею включается слой Fn";
      } else if (code) {
        main = capOf(code);
        cls = "pr-remap";
        sub = "";
        low = fn ? capKey(name) : `было ${capKey(name)}`;
        lowCls = fn ? "pr-phys" : "pr-was";
        title = `${fn ? "Fn+" : ""}${capKey(name)} → ${nameOf(code)}`;
      } else if (fn) {
        const b = FN[name];
        if (b) { main = b.cap; cls = "pr-builtin"; low = capKey(name); lowCls = "pr-phys"; title = `Fn+${capKey(name)} — ${b.title}`; }
        else { cls = "pr-none"; title = `Fn+${capKey(name)} ничего не шлёт`; }
      } else if (t) {
        title = `${capKey(name)} — как напечатано`;
      }
      const tag = t && name !== "Fn" ? roleTag(name) : "";
      el.className = `key ${cls}${st.sel === name ? " pr-sel" : ""}${!st.cfg ? " pr-idle" : ""}`;
      el.title = title;
      el.innerHTML = `<span class="pr-main">${esc(main)}</span>${sub ? `<span class="ru">${esc(sub)}</span>` : ""}` +
        `${low ? `<span class="${lowCls}">${esc(low)}</span>` : ""}${tag ? `<i class="pr-tag">${esc(tag)}</i>` : ""}`;
    }
  }
  sec.querySelectorAll("#pr-layer button").forEach((b) => b.onclick = () => {
    st.layer = b.dataset.layer;
    st.resetAsk = false;
    st.pickMsg = null;
    stopCapture();
    paintMap();
    renderPicker();
  });
  $("pr-kb").addEventListener("click", (ev) => {
    const el = ev.target.closest(".key");
    if (!el) return;
    const name = el.dataset.k;
    if (!st.cfg) { st.sel = null; st.pickMsg = { text: connected() ? "Настройки ещё не прочитаны — нажми «Обновить»." : "Подключи клавиатуру, чтобы переназначать клавиши.", bad: true }; return renderPicker(true); }
    if (st.old || st.noMaps) return;
    if (name === "Fn") return;
    stopCapture();
    st.pickMsg = null;
    if (st.sel === name) { st.sel = null; paintKeys(); return renderPicker(); }
    st.sel = name;
    const t = tuple(name), cur = (st.layer === "fn" ? t[11] : t[10]) || printed(name);
    st.group = (BY_CODE[cur] && BY_CODE[cur].g) || "letters";
    paintKeys();
    renderPicker();
    $("pr-picker").scrollIntoView({ block: "nearest", behavior: "smooth" });
  });
  $("pr-layer-reset").addEventListener("click", async (ev) => {
    const b = ev.target.closest("[data-act]");
    if (!b || b.disabled) return;
    if (b.dataset.act === "layer-reset") { st.resetAsk = true; return paintMap(); }
    if (b.dataset.act === "layer-reset-no") { st.resetAsk = false; return paintMap(); }
    const fn = st.layer === "fn", i = fn ? 11 : 10, word = fn ? "fnmap" : "remap";
    st.resetAsk = false;
    st.busy = true;
    let done = 0, fail = null;
    for (const t of st.cfg.keys.filter((x) => x[i])) {
      const text = `${word} ${t[0]} default`, r = await run(text);
      if (!r.ok) { fail = `«${text}»: ${failText(text, r)}`; break; }
      t[i] = 0;
      done++;
      paintMap();
    }
    st.busy = false;
    paintMap();
    paintCards();
    if (fail) setState(`сброс остановлен на ${fail}`, true);
    else toast(`${fn ? "Слой Fn" : "Обычный слой"}: сброшено ${done} ${plural(done, "назначение", "назначения", "назначений")}`);
  });

  /* the picker under the keyboard */
  function renderPicker(msgOnly) {
    const el = $("pr-picker");
    if (!st.sel) {
      el.hidden = !(msgOnly && st.pickMsg);
      if (!el.hidden) el.innerHTML = `<div class="pr-pick-status bad">${esc(st.pickMsg.text)}</div>`;
      return;
    }
    const name = st.sel, t = tuple(name), fn = st.layer === "fn", cur = (fn ? t[11] : t[10]) | 0, a = advOf(name);
    const b = fn ? FN[name] : null, kc = (s, c) => `<span class="pr-kc${c ? " " + c : ""}">${esc(s)}</span>`;
    const now = cur ? kc(capOf(cur), "new") : fn ? (b ? kc(b.cap, "muted") : kc("ничего", "muted")) : kc(capKey(name));
    const notes = [];
    if (t[5]) notes.push(`Сейчас эта клавиша — ${ROLE_RU[t[5]]}${t[5] === 4 ? ` (${MOUSE_RU[t[6]] || ""})` : ""}: она не шлёт кодов. Назначение заработает, когда на вкладке «Настройки» ей вернут роль «Клавиша».`);
    if (a && a[1] && (fn || a[1] !== 2 || a[2])) notes.push(`У клавиши продвинутая роль (${ADV_RU[a[1]]}): она шлёт свои коды, ${fn ? "слой Fn" : "переназначение"} на ней не действует, пока роль не снята.`);
    if (fn && b && b.fixed) notes.push("Fn+H прошивка проверяет раньше слоя Fn: здесь всегда макрос «Hello, world», своё назначение не сработает.");
    else if (fn && b) notes.push(`Своё назначение перекроет встроенное: ${b.title}.`);
    const defLabel = fn ? (b ? `Вернуть встроенное (${b.cap})` : "Убрать (ничего)") : `По умолчанию (${capKey(name)})`;
    const chips = USAGES.filter((u) => u.g === st.group).map((u) =>
      `<button class="pr-chip${u.c === cur ? " on" : ""}" data-code="${u.c}" title="${esc(u.name)} · ${hex(u.c)}">${esc(u.g === "letters" || u.g === "digits" ? u.cap : u.name)}</button>`).join("");
    const m = st.pickMsg;
    el.hidden = false;
    el.innerHTML = `
      <div class="pr-pick-head">
        <div class="pr-pick-title">${fn ? kc("Fn") + '<span class="pr-plus">+</span>' : ""}${kc(capKey(name))}<span class="pr-arrow">→</span>${now}</div>
        <button class="btn ghost pr-x" data-act="close" title="Закрыть" aria-label="Закрыть">✕</button>
      </div>
      ${notes.map((n) => `<div class="pr-pick-note">${esc(n)}</div>`).join("")}
      <div class="pr-pick-ways">
        <button class="pr-capture${st.capture ? " on" : ""}" data-act="capture">${st.capture
          ? "<b>Жду клавишу…</b><span>нажми её на клавиатуре компьютера; ещё раз сюда — отмена</span>"
          : "<b>⌨ Нажми клавишу на компьютере</b><span>следующее нажатие станет назначением</span>"}</button>
        <button class="btn" data-act="default"${cur && !st.busy ? "" : " disabled"}>${esc(defLabel)}</button>
      </div>
      <div class="seg pr-groups">${GROUPS.map(([g, label]) => `<button data-group="${g}" class="${g === st.group ? "on" : ""}">${label}</button>`).join("")}</div>
      <div class="pr-chips">${chips}</div>
      <div class="pr-pick-foot">
        <span class="hint">Только клавиши клавиатуры — коды HID 0x04–0xE7. Медиаклавиши (громкость, пауза, яркость) прошивка пока не переназначает.</span>
        <label class="pr-hex">код HID <span>0x</span><input data-role="hex" maxlength="2" spellcheck="false" autocomplete="off" placeholder="${(cur || printed(name) || 4).toString(16).padStart(2, "0")}"></label>
      </div>
      <div class="pr-pick-status${m ? (m.bad ? " bad" : " ok") : ""}">${m ? esc(m.text) : ""}</div>`;
  }
  async function setMap(code) {
    const name = st.sel, fn = st.layer === "fn", t = tuple(name);
    if (!name || !t || st.busy) return;
    if (code && (code < 0x04 || code > 0xE7)) { st.pickMsg = { text: `Код ${hex(code)} вне 0x04–0xE7: это не клавиша клавиатуры.`, bad: true }; return renderPicker(); }
    if (!fn && code === printed(name)) code = 0; /* the key's own code = default */
    const word = fn ? "fnmap" : "remap", text = `${word} ${name} ${code ? hex(code) : "default"}`;
    st.busy = true;
    st.pickMsg = { text: "сохраняю…" };
    renderPicker();
    const r = await run(text);
    st.busy = false;
    if (!r.ok) { st.pickMsg = { text: `Не сохранилось: ${failText(text, r)}`, bad: true }; return renderPicker(); }
    t[fn ? 11 : 10] = code;
    const from = `${fn ? "Fn+" : ""}${capKey(name)}`, to = code ? nameOf(code) : fn ? (FN[name] ? `встроенное (${FN[name].cap})` : "ничего") : "как напечатано";
    st.pickMsg = { text: `${from} → ${to}: сохранено${K.demo ? " (демо, клавиатура не трогалась)" : " в профиль " + (st.active + 1)}.` };
    paintMap();
    renderPicker();
    if (!st.cardMode) paintCards();
  }
  $("pr-picker").addEventListener("click", (ev) => {
    const g = ev.target.closest("[data-group]");
    if (g) { st.group = g.dataset.group; return renderPicker(); }
    const c = ev.target.closest("[data-code]");
    if (c) { stopCapture(); return setMap(+c.dataset.code); }
    const b = ev.target.closest("[data-act]");
    if (!b || b.disabled) return;
    if (b.dataset.act === "close") { stopCapture(); st.sel = null; st.pickMsg = null; paintKeys(); renderPicker(); }
    else if (b.dataset.act === "default") { stopCapture(); setMap(0); }
    else if (b.dataset.act === "capture") { if (st.capture) { stopCapture(); renderPicker(); } else startCapture(); }
  });
  $("pr-picker").addEventListener("keydown", (ev) => {
    if (ev.target.dataset.role !== "hex" || ev.key !== "Enter") return;
    const v = ev.target.value.trim().replace(/^0x/i, "");
    if (!/^[0-9a-f]{1,2}$/i.test(v)) { st.pickMsg = { text: "Код — две шестнадцатеричные цифры, например 2a.", bad: true }; return renderPicker(); }
    setMap(parseInt(v, 16));
  });

  /* «Нажми клавишу на компьютере»: the next keydown in the page becomes the code */
  function startCapture() {
    st.capture = true;
    st.pickMsg = null;
    if (document.activeElement && document.activeElement.blur) document.activeElement.blur(); /* Space / Enter must not press a button */
    clearTimeout(st.captureTimer);
    st.captureTimer = setTimeout(() => { if (st.capture) { stopCapture(); st.pickMsg = { text: "Не дождался нажатия — попробуй ещё раз или выбери из списка.", bad: true }; renderPicker(); } }, 15000);
    renderPicker();
  }
  function stopCapture() {
    st.capture = false;
    clearTimeout(st.captureTimer);
  }
  window.addEventListener("keydown", (e) => {
    if (!st.capture || !tabOpen) return;
    e.preventDefault();
    e.stopPropagation();
    e.stopImmediatePropagation();
    if (e.repeat) return;
    stopCapture();
    st.eatUp = e.code;
    const c = hidOfEvent(e.code);
    if (!c) {
      st.pickMsg = { text: e.code ? `«${e.code}» — не клавиша клавиатуры (медиаклавиши прошивка не переназначает) или браузер её не различает. Выбери из списка.`
        : "Браузер не сказал, какая это клавиша. Выбери из списка.", bad: true };
      return renderPicker();
    }
    st.group = BY_CODE[c].g;
    setMap(c);
  }, true);
  window.addEventListener("keyup", (e) => {
    if (!st.eatUp || e.code !== st.eatUp) return;
    st.eatUp = null;
    e.preventDefault();
    e.stopPropagation();
  }, true);
  window.addEventListener("contextmenu", (e) => { if (st.capture || st.eatUp === "ContextMenu") e.preventDefault(); }, true);

  /* ---------- the profile file ---------- */
  function exportProfile() {
    if (!st.cfg) { setState(connected() ? "настройки ещё не прочитаны" : "подключи клавиатуру", true); return; }
    const name = st.profiles[st.active].name || "";
    const text = formatProfile({ format: "keytrace-profile", v: 1, name, exported: new Date().toISOString(), cfg: st.cfg, adv: st.adv });
    const d = new Date(), day = `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, "0")}-${String(d.getDate()).padStart(2, "0")}`;
    const slug = (name || `профиль-${st.active + 1}`).replace(/[\\/:*?"<>|\s]+/g, "-").replace(/^-+|-+$/g, "") || "профиль";
    const a = document.createElement("a");
    a.href = URL.createObjectURL(new Blob([text], { type: "application/json" }));
    a.download = `fun68-${slug}-${day}.json`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(a.href), 5000);
    toast(`Профиль ${st.active + 1}${quoted(st.active)} сохранён в ${a.download}`);
  }
  async function readFile(f) {
    if (!f) return;
    st.imp = null;
    if (f.size > 512 * 1024) { st.imp = { file: f.name, error: "файл слишком большой для профиля" }; return renderImport(); }
    let obj;
    try { obj = JSON.parse(await f.text()); } catch (e) { st.imp = { file: f.name, error: "это не JSON" }; return renderImport(); }
    const v = validateProfile(obj);
    if (!v.ok) { st.imp = { file: f.name, error: v.error }; return renderImport(); }
    st.imp = { file: f.name, data: v.data, useName: !!v.data.name && !st.profiles[st.active].name };
    renderImport();
    if (connected()) { await load(true); renderImport(); }
  }
  function currentPlan() {
    const imp = st.imp;
    return planImport(st.cfg, st.adv, imp.data, { setName: imp.useName ? imp.data.name : null, slot: st.active + 1, curName: st.profiles[st.active].name });
  }
  function renderImport() {
    const box = $("pr-import"), imp = st.imp;
    const drop = `<div class="pr-drop" data-act="open">Перетащи сюда файл профиля <code>.json</code> или нажми «Загрузить из файла…»</div>`;
    if (!imp) { box.innerHTML = drop; return; }
    if (imp.error) {
      box.innerHTML = `<div class="pr-note bad"><span>Не получилось прочитать «${esc(imp.file)}»: ${esc(imp.error)}.</span><button class="btn ghost" data-act="imp-close">Закрыть</button></div>${drop}`;
      return;
    }
    const nm = imp.data.name, target = `профиль ${st.active + 1}${quoted(st.active)}`;
    if (imp.running || imp.done || imp.failed) {
      const pct = imp.n ? Math.round(imp.i * 100 / imp.n) : 100;
      let tail = "";
      if (imp.done) tail = `<div class="pr-done">Готово: ${imp.n} ${plural(imp.n, "команда", "команды", "команд")}, ${esc(target)} обновлён${K.demo ? " (демо — клавиатура не трогалась)" : ""}.</div>
          <div class="pr-actions"><button class="btn" data-act="imp-close">Закрыть</button></div>`;
      if (imp.failed) tail = `<div class="pr-note bad"><span>Остановлено на ${imp.failed.i + 1} из ${imp.n}: <code>${esc(imp.failed.cmd)}</code> — ${esc(imp.failed.why)}.
          ${imp.failed.i ? `${imp.failed.i} ${plural(imp.failed.i, "команда до неё уже сохранена", "команды до неё уже сохранены", "команд до неё уже сохранено")} в клавиатуре.` : "Ничего не изменено."}</span></div>
          <div class="pr-actions"><button class="btn primary" data-act="imp-retry">Сравнить заново</button><button class="btn ghost" data-act="imp-close">Закрыть</button></div>`;
      box.innerHTML = `<div class="pr-imp">
          <div class="pr-imp-head">${imp.running ? "Применяю" : "Применено"} «${esc(nm || imp.file)}» → ${esc(target)}</div>
          <div class="pr-progress${imp.failed ? " bad" : ""}"><div style="width:${pct}%"></div></div>
          <div class="pr-progress-row"><span>${imp.i} из ${imp.n}</span><code>${esc(imp.cur || "")}</code></div>
          ${tail}</div>`;
      return;
    }
    if (!st.cfg) {
      box.innerHTML = `<div class="pr-imp"><div class="pr-imp-head">«${esc(nm || imp.file)}» из <code>${esc(imp.file)}</code></div>
        <p class="hint">${connected() ? "Читаю настройки клавиатуры, чтобы сравнить…" : "Подключи клавиатуру — сравню файл с активным профилем и покажу, что изменится."}</p>
        <div class="pr-actions"><button class="btn ghost" data-act="imp-close">Отмена</button></div></div>`;
      return;
    }
    const plan = currentPlan(), chips = (list) => list.slice(0, 18).map((x) => `<span class="pr-k">${esc(x)}</span>`).join("") + (list.length > 18 ? ` <span class="pr-more">и ещё ${list.length - 18}</span>` : "");
    const items = [], head = [];
    const n1 = plan.keys.length, n2 = plan.remap.length, n3 = plan.fnmap.length, n4 = plan.adv.length;
    if (n1) { head.push(`${n1} ${plural(n1, "клавиша", "клавиши", "клавиш")}`); items.push(`<li><b>${n1}</b> ${plural(n1, "клавиша", "клавиши", "клавиш")} — срабатывание, rapid trigger, роль или DKS: ${chips(plan.keys.map(capKey))}</li>`); }
    if (n2) { head.push(`${n2} ${plural(n2, "переназначение", "переназначения", "переназначений")}`); items.push(`<li><b>${n2}</b> на обычном слое: ${chips(plan.remap.map((x) => `${capKey(x.name)} → ${x.code ? capOf(x.code) : "как напечатано"}`))}</li>`); }
    if (n3) { head.push(`${n3} на слое Fn`); items.push(`<li><b>${n3}</b> на слое Fn: ${chips(plan.fnmap.map((x) => `Fn+${capKey(x.name)} → ${x.code ? capOf(x.code) : FN[x.name] ? FN[x.name].cap : "ничего"}`))}</li>`); }
    if (n4) { head.push(`${n4} ${plural(n4, "продвинутая клавиша", "продвинутые клавиши", "продвинутых клавиш")}`); items.push(`<li><b>${n4}</b> ${plural(n4, "продвинутая клавиша", "продвинутые клавиши", "продвинутых клавиш")}: ${chips(plan.adv.map((x) => `${capKey(x.name)} → ${x.type ? ADV_RU[x.type] : "снять"}`))}</li>`); }
    if (plan.game.length) { head.push("игровой режим"); items.push(`<li>Игровой режим: ${plan.game.map((g) => `${g.what} ${esc(g.from)} → <b>${esc(g.to)}</b>`).join(", ")}</li>`); }
    if (nm && nm !== st.profiles[st.active].name)
      items.push(`<li><label class="pr-check"><input type="checkbox" data-role="use-name"${imp.useName ? " checked" : ""}> назвать профиль «${esc(nm)}»</label></li>`);
    const nothing = !plan.cmds.length;
    box.innerHTML = `<div class="pr-imp">
        <div class="pr-imp-head">«${esc(nm || "без имени")}» из <code>${esc(imp.file)}</code> → ${esc(target)}</div>
        <div class="pr-imp-sum">${nothing ? "Всё совпадает с активным профилем — менять нечего." : head.length ? `Будет изменено: ${head.join(", ")}.` : "Изменится только имя."}</div>
        ${items.length ? `<ul class="pr-imp-list">${items.join("")}</ul>` : ""}
        ${plan.unknown.length ? `<div class="pr-small">В файле есть клавиши, которых нет на этой клавиатуре, — пропущу: ${plan.unknown.map(esc).join(", ")}.</div>` : ""}
        ${plan.errors.length ? `<div class="pr-note bad"><span>Файл нельзя применить: ${plan.errors.map(esc).join("; ")}.</span></div>` : ""}
        ${plan.cmds.length ? `<details class="pr-cmds"><summary>Команды консоли (${plan.cmds.length})</summary><pre>${esc(plan.cmds.join("\n"))}</pre></details>` : ""}
        <div class="pr-actions">
          <button class="btn primary" data-act="imp-apply"${nothing || plan.errors.length || st.busy ? " disabled" : ""}>Применить к профилю ${st.active + 1}</button>
          <button class="btn ghost" data-act="imp-close">${nothing ? "Закрыть" : "Отмена"}</button>
          ${plan.cmds.length ? `<span class="pr-small">каждая команда пишет флеш, ~${Math.max(1, Math.round(plan.cmds.length * (K.board && K.board.air ? 2.6 : 1) ))} с</span>` : ""}
        </div></div>`;
  }
  async function applyImport() {
    const imp = st.imp;
    if (!imp || imp.running || st.busy) return;
    st.busy = true;
    Object.assign(imp, { running: true, done: false, failed: null, i: 0, n: 0, cur: "сравниваю…" });
    renderImport();
    if (!K.demo) await load(true); /* fresh: compare with what the keyboard has right now */
    const plan = st.cfg ? currentPlan() : { cmds: [], errors: ["нет настроек клавиатуры"] };
    if (plan.errors.length) { Object.assign(imp, { running: false }); st.busy = false; return renderImport(); }
    imp.n = plan.cmds.length;
    for (let i = 0; i < plan.cmds.length; i++) {
      Object.assign(imp, { i, cur: plan.cmds[i] });
      renderImport();
      const r = await run(plan.cmds[i]);
      if (!r.ok) { imp.failed = { i, cmd: plan.cmds[i], why: failText(plan.cmds[i], r) }; break; }
    }
    imp.running = false;
    if (!imp.failed) Object.assign(imp, { done: true, i: imp.n, cur: "" });
    st.busy = false;
    await load(true);
    renderImport();
    if (imp.done) toast(`Профиль ${st.active + 1}${quoted(st.active)} обновлён из файла`);
  }
  $("pr-export").onclick = exportProfile;
  $("pr-open").onclick = () => $("pr-file").click();
  $("pr-file").addEventListener("change", (ev) => { const f = ev.target.files[0]; ev.target.value = ""; readFile(f); });
  $("pr-import").addEventListener("click", (ev) => {
    const b = ev.target.closest("[data-act]");
    if (!b || b.disabled) return;
    const act = b.dataset.act;
    if (act === "open") $("pr-file").click();
    else if (act === "imp-apply") applyImport();
    else if (act === "imp-close") { st.imp = null; renderImport(); }
    else if (act === "imp-retry") { Object.assign(st.imp, { failed: null, done: false }); renderImport(); }
  });
  $("pr-import").addEventListener("change", (ev) => {
    if (ev.target.dataset.role === "use-name" && st.imp) { st.imp.useName = ev.target.checked; renderImport(); }
  });
  const panel = $("pr-file-panel");
  panel.addEventListener("dragover", (ev) => {
    if (!ev.dataTransfer || ![...ev.dataTransfer.types].includes("Files")) return;
    ev.preventDefault();
    const d = panel.querySelector(".pr-drop");
    if (d) d.classList.add("over");
  });
  panel.addEventListener("dragleave", (ev) => { if (!panel.contains(ev.relatedTarget)) { const d = panel.querySelector(".pr-drop"); if (d) d.classList.remove("over"); } });
  panel.addEventListener("drop", (ev) => {
    if (!ev.dataTransfer || !ev.dataTransfer.files.length) return;
    ev.preventDefault();
    if (st.imp && st.imp.running) return;
    readFile(ev.dataTransfer.files[0]);
  });

  /* ---------- the tab, the connection, Fn+Z/X/C/V on the keyboard itself ---------- */
  K.onTab((v) => {
    if (v === "profiles") { if (!tabOpen) { tabOpen = true; load(); } }
    else if (tabOpen) { tabOpen = false; stopCapture(); }
  });
  K.onState((s) => {
    if (!s) { Object.assign(st, { loaded: false, cfg: null, adv: [], old: false, sel: null, busy: false, cardMode: null }); stopCapture(); setState(""); paintAll(); }
    else if (tabOpen) load();
  });
  let tick = 0;
  setInterval(async () => { /* the profile can change on the keyboard (Fn+Z/X/C/V): look every 4 s (12 s over the air) */
    if (!tabOpen || K.demo || st.busy || st.loading || st.capture || !connected() || !st.loaded) return;
    if (++tick % (K.board.air ? 3 : 1)) return;
    const before = st.active, changed = await loadProfiles();
    if (st.busy) return;
    if (st.active !== before) {
      await load(true);
      toast(`На клавиатуре включён профиль ${st.active + 1}${quoted(st.active)}`);
    } else if (changed && !st.cardMode) paintCards();
  }, 4000);
  paintAll();
  if (K.demo) load(true);
})();
