/* keytrace: statistics and typing trainer for the FUN68 with fun68-firmware (example 08).
 * Talks to the keyboard's serial console over Web Serial: `stats json`, `stats reset`, `stream on|off`,
 * `light only KEY R G B`, `light off` (docs/10-typing.md). No build step, no dependencies. */
"use strict";

/* ---------- layout: firmware key names, widths in units, legends ---------- */
const ROWS = [
  [["Esc", 1, "Esc"], ["1", 1, "1"], ["2", 1, "2"], ["3", 1, "3"], ["4", 1, "4"], ["5", 1, "5"], ["6", 1, "6"],
   ["7", 1, "7"], ["8", 1, "8"], ["9", 1, "9"], ["0", 1, "0"], ["-", 1, "-"], ["=", 1, "="], ["Backspace", 2, "⌫"],
   ["Home", 1, "Home"]],
  [["Tab", 1.5, "Tab"], ["Q", 1, "Q", "Й"], ["W", 1, "W", "Ц"], ["E", 1, "E", "У"], ["R", 1, "R", "К"],
   ["T", 1, "T", "Е"], ["Y", 1, "Y", "Н"], ["U", 1, "U", "Г"], ["I", 1, "I", "Ш"], ["O", 1, "O", "Щ"],
   ["P", 1, "P", "З"], ["[", 1, "[", "Х"], ["]", 1, "]", "Ъ"], ["\\", 1.5, "\\"], ["Delete", 1, "Del"]],
  [["CapsLock", 1.75, "Caps"], ["A", 1, "A", "Ф"], ["S", 1, "S", "Ы"], ["D", 1, "D", "В"], ["F", 1, "F", "А"],
   ["G", 1, "G", "П"], ["H", 1, "H", "Р"], ["J", 1, "J", "О"], ["K", 1, "K", "Л"], ["L", 1, "L", "Д"],
   [";", 1, ";", "Ж"], ["'", 1, "'", "Э"], ["Enter", 2.25, "Enter"], ["PageUp", 1, "PgUp"]],
  [["LShift", 2.25, "Shift"], ["Z", 1, "Z", "Я"], ["X", 1, "X", "Ч"], ["C", 1, "C", "С"], ["V", 1, "V", "М"],
   ["B", 1, "B", "И"], ["N", 1, "N", "Т"], ["M", 1, "M", "Ь"], [",", 1, ",", "Б"], [".", 1, ".", "Ю"],
   ["/", 1, "/", "."], ["RShift", 1.75, "Shift"], ["Up", 1, "↑"], ["PageDown", 1, "PgDn"]],
  [["LCtrl", 1.25, "Ctrl"], ["LGui", 1.25, "⌘"], ["LAlt", 1.25, "Alt"], ["Space", 6.25, ""], ["RAlt", 1, "Alt"],
   ["Fn", 1, "Fn"], ["RCtrl", 1, "Ctrl"], ["Left", 1, "←"], ["Down", 1, "↓"], ["Right", 1, "→"]],
];
const LEGEND = {};
for (const row of ROWS) for (const [name, , en, ru] of row) LEGEND[name] = { en, ru };
const label = (name) => (LEGEND[name] && LEGEND[name].ru ? `${LEGEND[name].ru}·${LEGEND[name].en}` : (LEGEND[name] || {}).en || name);

/* character -> physical key (firmware name) for each layout (ЙЦУКЕН for Russian) */
const RU_KEYS = "йцукенгшщзхъфывапролджэячсмитьбю";
const PHYS = "QWERTYUIOP[]ASDFGHJKL;'ZXCVBNM,.";
function keyOf(ch, lang) {
  if (ch === " ") return "Space";
  if (lang === "ru") {
    const i = RU_KEYS.indexOf(ch);
    if (i >= 0) return PHYS[i];
    if (ch === ".") return "/";
  }
  const c = ch.toUpperCase();
  if (/[A-Z0-9]/.test(c)) return c;
  if ("[];',./-=\\".includes(ch)) return ch;
  return null;
}

function buildKeyboard(el) {
  el.innerHTML = "";
  const map = {};
  for (const row of ROWS) {
    const r = document.createElement("div");
    r.className = "row";
    for (const [name, w, en, ru] of row) {
      const k = document.createElement("div");
      k.className = "key";
      k.style.width = `calc(var(--u) * ${w} + ${6 * (w - 1)}px)`;
      k.style.flex = "none";
      k.innerHTML = `<span>${en}</span>${ru ? `<span class="ru">${ru}</span>` : ""}<span class="num"></span>`;
      r.appendChild(k);
      map[name] = k;
    }
    el.appendChild(r);
  }
  return map;
}

/* ---------- the keyboard over Web Serial ---------- */
class Board {
  constructor() {
    this.port = null;
    this.writer = null;
    this.queue = Promise.resolve();
    this.pending = null;
    this.onKey = () => {};
    this.onState = () => {};
  }
  get connected() { return !!this.writer; }
  get transport() { return "serial"; }      /* "serial" | "hid" (cable), "ble", "dongle" */
  get air() { return false; }               /* over the air: ask less often, the scope does not fit */
  get liveHz() { return 60; }
  drop() {}                                 /* the user picked another way to connect */
  send(text) { return this.writer.write(new TextEncoder().encode(text)).catch(() => {}); }
  async connect() {
    await this.open(await navigator.serial.requestPort({ filters: [{ usbVendorId: 0x3151, usbProductId: 0x5030 }] }));
    if (this.watching) return;
    this.watching = true;
    /* the keyboard connects again by itself when what it shows to the computer changes (a key became a gamepad
       axis, a macro got mouse clicks): pick it up without a click */
    navigator.serial.addEventListener("connect", (ev) => {
      if (!this.writer) setTimeout(() => this.open(ev.target).catch(() => {}), 300);
    });
  }
  async open(port) {
    if (this.writer) return;
    this.port = port;
    try { await port.open({ baudRate: 115200 }); } catch (e) { await port.close().catch(() => {}); await port.open({ baudRate: 115200 }); }
    try { await port.setSignals({ dataTerminalReady: true, requestToSend: true }); } catch (e) { /* optional */ }
    this.writer = port.writable.getWriter();
    port.addEventListener("disconnect", () => this.lost(), { once: true });
    this.readLoop();
    this.onState(true);
  }
  lost() {
    if (!this.writer) return;
    try { this.writer.releaseLock(); } catch (e) { /* gone */ }
    this.writer = null;
    this.onState(false);
  }
  async readLoop() {
    const dec = new TextDecoderStream();
    this.port.readable.pipeTo(dec.writable).catch(() => {});
    const reader = dec.readable.getReader();
    let buf = "";
    try {
      for (;;) {
        const { value, done } = await reader.read();
        if (done) break;
        buf += value;
        let i;
        while ((i = buf.indexOf("\n")) >= 0) {
          const line = buf.slice(0, i).replace(/\r$/, "");
          buf = buf.slice(i + 1);
          this.line(line);
        }
      }
    } catch (e) { /* unplugged */ }
    this.lost();
  }
  line(line) {
    if (line.startsWith("K {")) {
      try { this.onKey(JSON.parse(line.slice(2))); } catch (e) { /* torn line */ }
      return;
    }
    const p = this.pending;
    if (p) { /* a command that keeps printing (scope) does not time out while it talks */
      clearTimeout(p.timer);
      p.timer = setTimeout(p.expire, p.wait);
    }
    if (line.startsWith("S ") || line.startsWith("L ") || (/^[A-Z] /.test(line) && !p)) { /* streams: scope S, live L */
      for (const f of window.keytrace.lineListeners) f(line);
      return;
    }
    if (!p) return;
    const good = line === "ok" || line.startsWith("ok "); /* "ok saved" after a flash write */
    if (good || line.startsWith("error")) {
      this.pending = null;
      clearTimeout(p.timer);
      /* end: the closing line itself - "ok note: ..." carries what the keyboard changed on its own */
      p.resolve({ ok: good, lines: p.lines, error: good ? null : line.replace(/^error\s*/, ""), end: line });
    } else if (line !== p.cmd) {
      p.lines.push(line);
    }
  }
  cmd(cmd, wait = 2500) { /* one command at a time; resolves with the lines it printed; wait = ms of silence */
    const run = () => new Promise((resolve) => {
      if (!this.connected) return resolve({ ok: false, lines: [] });
      const expire = () => { const p = this.pending; this.pending = null; resolve({ ok: false, lines: p ? p.lines : [], error: "timeout" }); };
      const timer = setTimeout(expire, wait);
      this.pending = { cmd, lines: [], resolve, timer, expire, wait };
      this.send(cmd + "\r");
    });
    this.queue = this.queue.then(run, run);
    return this.queue;
  }
  async stats() {
    const r = await this.cmd("stats json");
    const j = r.lines.find((l) => l.startsWith("{"));
    return j ? JSON.parse(j) : null;
  }
}

/* the same console over WebHID (firmware src/aircon.c): Bluetooth through the radio's vendor collection 0xFF55, the
 * 2.4 GHz dongle or the cable through a vendor interface 0xFFFF.
 *   host -> [0xF1, seq, n, input]   keyboard -> [0xF2, seq, n, output]   n == 61: more is waiting
 * Bluetooth: output report 6 = [0x55, 64 bytes] (the radio passes 0x55 reports to the keyboard; it keeps 0xAA ones for
 * itself - never send those), the answer is input report 6 = [0x55, 64 bytes]. Cable: feature report 0, SET then GET.
 * Dongle: the same SET goes on the air; whether an answer waits says its own command 0xF7, 0xFC gives it. The dongle is
 * there also without the keyboard (switched to another channel, off): then the state is "wait" and we keep asking.
 * Never send the dongle 0xF8 (pairing), 0x7A, 0x7F (its bootloader). */
const HID_WAYS = {
  ble: { vendorId: 0x3151, usagePage: 0xFF55 },
  dongle: { vendorId: 0x3151, productId: 0x5038, usagePage: 0xFFFF, usage: 2 },
  hid: { vendorId: 0x3151, productId: 0x5030, usagePage: 0xFFFF, usage: 2 },
};
const hidWay = (d) => Object.keys(HID_WAYS).find((w) => { /* null: another interface of the same device */
  const f = HID_WAYS[w];
  return d.vendorId === f.vendorId && (!f.productId || d.productId === f.productId) &&
    d.collections.some((c) => c.usagePage === f.usagePage && (!f.usage || c.usage === f.usage));
}) || null;
class HidBoard extends Board {
  constructor(ways) {
    super();
    this.ways = ways;    /* which of HID_WAYS the chooser offers */
    this.way = null;
    this.dev = null;
    this.linked = false; /* the keyboard answers (the dongle may be there alone) */
    this.inq = "";
    this.seq = Math.floor(Math.random() * 256); /* not from 0: the number of the last page would read as its repeat */
    this.waiter = null;
    this.rx = "";
    this.dec = new TextDecoder();
  }
  get connected() { return !!this.dev && this.linked; }
  get transport() { return this.way || "hid"; }
  get air() { return this.way === "ble" || this.way === "dongle"; }
  get liveHz() { return this.way === "ble" ? 20 : this.way === "dongle" ? 40 : 60; }
  send(text) { this.inq += text; }
  drop() {
    const d = this.dev;
    this.dev = null;
    this.linked = false;
    this.ways = [];
    if (d) d.close().catch(() => {});
  }
  async connect() {
    const devs = await navigator.hid.requestDevice({ filters: this.ways.map((w) => HID_WAYS[w]) });
    const dev = devs.find((d) => this.ways.includes(hidWay(d)));
    if (!dev) { const e = new Error("none"); e.name = "NotFoundError"; throw e; }
    await this.attach(dev);
    if (this.watching) return;
    this.watching = true;
    navigator.hid.addEventListener("connect", (ev) => { /* back after connecting again (see Board.connect) */
      const d = ev.device;
      if (!this.dev && this.ways.length && hidWay(d) === this.way)
        setTimeout(() => this.attach(d).catch(() => {}), 300);
    });
  }
  async attach(dev) {
    if (this.dev) return;
    try {
      if (!dev.opened) await dev.open();
    } catch (e) {
      e.name = "HidOpenError";
      throw e;
    }
    this.way = hidWay(dev);
    this.dev = dev;
    this.linked = false;
    this.inq = this.rx = "";
    dev.addEventListener("inputreport", (ev) => this.input(ev));
    navigator.hid.addEventListener("disconnect", (ev) => { if (ev.device === dev) this.lost(); });
    if (this.way === "dongle") this.onState("wait");
    this.loop(dev);
  }
  link(on) {
    if (this.linked === on) return;
    this.linked = on;
    this.inq = this.rx = "";
    this.onState(on ? true : "wait");
  }
  lost() {
    if (!this.dev) return;
    this.dev = null;
    this.linked = false;
    this.onState(false);
  }
  input(ev) {
    if (ev.reportId !== 6 || !this.waiter) return;
    const b = new Uint8Array(ev.data.buffer, ev.data.byteOffset, ev.data.byteLength);
    if (b[0] === 0x55 && b[1] === 0xF2 && b[2] === this.waiter.seq) this.waiter.done(b.subarray(1));
  }
  async feature(req) { /* SET, then GET */
    await this.dev.sendFeatureReport(0, req);
    const v = await this.dev.receiveFeatureReport(0);
    const b = new Uint8Array(v.buffer, v.byteOffset, v.byteLength);
    return b.length === 65 ? b.subarray(1) : b;
  }
  async dongle(req, tries) { /* null: nobody at the other end */
    const own = (cmd) => { const b = new Uint8Array(64); b[0] = cmd; b[7] = 255 - cmd; return this.feature(b); };
    for (let i = 0; i < tries; i++) { /* the same number again: the keyboard answers the same, the input goes in once */
      await this.dev.sendFeatureReport(0, req);
      const end = performance.now() + 250; /* asleep, the keyboard listens a few times a second */
      while (performance.now() < end) {
        if ((await own(0xF7))[0]) {
          const b = await own(0xFC);
          if (b[0] === 0xF2 && b[1] === req[1]) return b;
        }
      }
    }
    return null;
  }
  async xfer(data) { /* one request, its answer: [bytes, more]; null: the dongle alone */
    this.seq = (this.seq + 1) & 255;
    const req = new Uint8Array(64);
    req.set([0xF1, this.seq, data.length]);
    req.set(data, 3);
    if (this.way === "dongle") {
      const r = await this.dongle(req, this.linked ? 8 : 1);
      return r && [r.subarray(3, 3 + r[2]), r[2] === 61];
    }
    for (let attempt = 0; attempt < 5 && this.dev; attempt++) {
      let r;
      if (this.way === "ble") {
        const got = new Promise((res) => { this.waiter = { seq: this.seq, done: res }; setTimeout(() => res(null), 400); });
        const out = new Uint8Array(65);
        out[0] = 0x55;
        out.set(req, 1);
        await this.dev.sendReport(6, out);
        r = await got;
        this.waiter = null;
      } else {
        const b = await this.feature(req);
        r = b[0] === 0xF2 && b[1] === this.seq ? b : null;
      }
      if (r) return [r.subarray(3, 3 + r[2]), r[2] === 61];
    }
    throw new Error("no answer");
  }
  async loop(dev) {
    let quiet = 0;
    try {
      while (this.dev === dev) {
        let take = 0, bytes = 0; /* up to 61 bytes of UTF-8, whole characters */
        for (const ch of this.inq) {
          const n = new TextEncoder().encode(ch).length;
          if (bytes + n > 61) break;
          bytes += n;
          take += ch.length;
        }
        const enc = new TextEncoder().encode(this.inq.slice(0, take));
        this.inq = this.inq.slice(take);
        const got = await this.xfer(enc);
        if (this.dev !== dev) return;
        if (!got || !this.linked) { /* nobody there; or the first answers: what was printed before us, with an "ok" of
                                       somebody else's command in it - read it away, then say that we are connected */
          if (!got || !got[1]) this.link(!!got);
          if (!got) await new Promise((r) => setTimeout(r, 700));
          continue;
        }
        const [out, more] = got;
        if (out.length) {
          quiet = 0;
          this.rx += this.dec.decode(out, { stream: true });
          let i;
          while ((i = this.rx.indexOf("\n")) >= 0) {
            const line = this.rx.slice(0, i).replace(/\r$/, "");
            this.rx = this.rx.slice(i + 1);
            this.line(line);
          }
        } else {
          quiet++;
        }
        if (!more && !this.inq) /* talking: back to back; idle: every 0.1 s over the air - the key stream still flows */
          await new Promise((r) => setTimeout(r, quiet < 20 ? 0 : this.air ? 100 : 30));
      }
    } catch (e) { /* unplugged or out of range */ }
    if (this.dev === dev) this.lost();
  }
}

/* demo data when there is no keyboard (or ?demo): the same shapes the firmware sends */
class DemoBoard extends Board {
  get connected() { return true; }
  async connect() { this.onState("demo"); }
  async cmd(c) { return { ok: true, lines: [] }; }
  async stats() {
    const keys = [];
    let g = 0;
    for (const row of ROWS) {
      let c = 0;
      for (const [name] of row) {
        const letter = /^[A-Z;',.\[\]]$/.test(name) || name === "Space";
        const n = letter ? Math.round(40 + Math.random() * 260) : Math.round(Math.random() * 20);
        keys.push([name, n, Math.round(n * (0.6 + Math.random() * 0.38)), Math.round(n * Math.random() * 0.12),
                   Math.round(2600 + Math.random() * 950), g, c++]);
      }
      g++;
    }
    const chars = keys.reduce((s, k) => s + k[1], 0);
    return { v: 1, keys, chars, erased: Math.round(chars * 0.06), active_ms: chars * 210, span_ms: chars * 330,
             work_uj: chars * 1290, needed_uj: chars * 610, down_um: chars * 3350, over_um: chars * 1350,
             bottom_um: 3300, pairs: [["N", "M", 14], ["B", "N", 9], ["T", "Y", 7], ["E", "R", 6], ["J", "H", 4]] };
  }
}

/* ---------- colours ---------- */
const mix = (a, b, t) => a.map((x, i) => Math.round(x + (b[i] - x) * Math.max(0, Math.min(1, t))));
const rgb = (c) => `rgb(${c[0]},${c[1]},${c[2]})`;
const BASE = [32, 38, 52], BLUE = [79, 140, 255], GREEN = [62, 207, 142], RED = [255, 84, 104], ORANGE = [255, 122, 61];

/* ---------- statistics view ---------- */
const S = {
  board: null, data: null, mode: "presses", kb: null, timer: null,
};
function fmt(n, d = 0) { return n.toLocaleString("ru-RU", { minimumFractionDigits: d, maximumFractionDigits: d }); }
function card(k, v, unit, s) {
  return `<div class="card"><div class="k">${k}</div><div class="v">${v}<small>${unit}</small></div><div class="s">${s}</div></div>`;
}
function renderStats() {
  const d = S.data;
  const cards = document.getElementById("cards");
  if (!d) {
    cards.innerHTML = card("Нажатий", "—", "", "подключи клавиатуру") + card("Скорость", "—", "", "") +
      card("Ошибки", "—", "", "") + card("В упор", "—", "", "") + card("Путь клавиш", "—", "", "") + card("Работа", "—", "", "");
    return;
  }
  const presses = d.keys.reduce((s, k) => s + k[1], 0), bottoms = d.keys.reduce((s, k) => s + k[2], 0);
  const wpm = d.active_ms ? d.chars * 12000 / d.active_ms : 0;
  const err = d.chars ? d.erased * 100 / d.chars : 0;
  const over = d.work_uj ? (d.work_uj - d.needed_uj) * 100 / d.work_uj : 0;
  cards.innerHTML =
    card("Нажатий", fmt(presses), "", d.saves !== undefined ? `хранится в клавиатуре · набор ${fmt(d.active_ms / 60000)} мин` : `за ${fmt(d.span_ms / 60000)} мин`) +
    card("Скорость", fmt(wpm), " сл/мин", `${fmt(d.active_ms ? d.chars * 60000 / d.active_ms : 0)} знаков/мин`) +
    card("Ошибки", fmt(err, 1), " %", `стёрто ${fmt(d.erased)} из ${fmt(d.chars)}`) +
    card("В упор", fmt(presses ? bottoms * 100 / presses : 0), " %", "глубже 3,3 мм из 3,6") +
    card("Путь клавиш", fmt(d.down_um / 1e6, 2), " м", `дожим ${fmt(d.over_um / 1e6, 2)} м`) +
    card("Работа", fmt(d.work_uj / 1e6, 2), " Дж", `${fmt(over)} % — дожим`);
  document.getElementById("bar-needed").style.width = `${100 - over}%`;
  document.getElementById("bar-over").style.width = `${over}%`;
  document.getElementById("j-needed").textContent = `${fmt(d.needed_uj / 1e3)} мДж`;
  document.getElementById("j-over").textContent = `${fmt((d.work_uj - d.needed_uj) / 1e3)} мДж`;
  const pairs = [...d.pairs].sort((a, b) => b[2] - a[2]).slice(0, 8);
  document.getElementById("pairs").innerHTML = pairs.length ? pairs.map(([a, b, n]) =>
    `<li>хотел <span class="kk">${label(b)}</span> → вышло <span class="kk">${label(a)}</span><span class="cnt">${n}×</span></li>`).join("")
    : `<li class="hint">пока не было — печатай и исправляй как обычно</li>`;
  paintHeat();
}
function paintHeat() {
  const d = S.data;
  if (!d || !S.kb) return;
  const most = Math.max(1, ...d.keys.map((k) => k[1]));
  const lg = (n) => (n ? Math.log2(n + 1) / Math.log2(most + 1) : 0);
  for (const [name, n, b, e, depth] of d.keys) {
    const el = S.kb[name];
    if (!el) continue;
    let c = BASE, num = "";
    if (S.mode === "presses") { c = mix(BASE, BLUE, lg(n)); num = n ? fmt(n) : ""; }
    if (S.mode === "bottom" && n) { c = mix(BASE, mix(GREEN, RED, b / n), 0.35 + 0.65 * lg(n)); num = `${Math.round(b * 100 / n)}%`; }
    if (S.mode === "errors" && n) { c = mix(BASE, RED, Math.min(1, e / n / 0.15) * (0.4 + 0.6 * lg(n))); num = e ? `${Math.round(e * 100 / n)}%` : ""; }
    if (S.mode === "depth" && n) { c = mix(BASE, mix(BLUE, ORANGE, (depth - 2000) / 1600), 0.35 + 0.65 * lg(n)); num = (depth / 1000).toFixed(1); }
    el.style.background = rgb(c);
    el.querySelector(".num").textContent = num;
  }
  const leg = {
    presses: ["реже", rgb(BASE), rgb(BLUE), "чаще"],
    bottom: ["не до упора", rgb(GREEN), rgb(RED), "всегда в упор"],
    errors: ["без ошибок", rgb(BASE), rgb(RED), "15 % стёрто"],
    depth: ["2,0 мм", rgb(BLUE), rgb(ORANGE), "3,6 мм"],
  }[S.mode];
  document.getElementById("legend").innerHTML =
    `<span>${leg[0]}</span><span class="ramp" style="background:linear-gradient(90deg,${leg[1]},${leg[2]})"></span><span>${leg[3]}</span>`;
}
async function refresh() {
  if (!S.board || !S.board.connected) return;
  const d = await S.board.stats();
  if (d) { S.data = d; renderStats(); }
}

/* ---------- trainer ---------- */
const T = {
  lang: "ru", n: 30, text: "", pos: 0, started: 0, ended: 0, correct: 0, errors: 0, misses: {}, bad: false,
  keys: [], kb: null, running: false, gaps: {}, lastAt: 0,
};
function pickWords(lang, n) {
  const pool = window.WORDS[lang].slice(0, 250);
  const out = [];
  while (out.length < n) {
    const w = pool[Math.floor(Math.random() * pool.length)];
    if (w !== out[out.length - 1]) out.push(w);
  }
  return out.join(" ");
}
function renderText() {
  const el = document.getElementById("tr-text");
  const t = T.text;
  let html = `<span class="done">${escapeHtml(t.slice(0, T.pos))}</span>`;
  if (T.pos < t.length) {
    const ch = t[T.pos] === " " ? "&nbsp;" : escapeHtml(t[T.pos]);
    html += `<span class="cur${T.bad ? " bad" : ""}">${ch}</span>${escapeHtml(t.slice(T.pos + 1))}`;
  }
  el.innerHTML = html;
}
function escapeHtml(s) { return s.replace(/[&<>]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;" }[c])); }
function lightNext(miss) {
  if (T.pos >= T.text.length) return;
  const key = keyOf(T.text[T.pos], T.lang);
  for (const el of Object.values(T.kb)) el.classList.remove("lit", "miss");
  if (!key) return;
  if (T.kb[key]) T.kb[key].classList.add(miss ? "miss" : "lit");
  if (S.board && S.board.connected)
    S.board.cmd(miss ? `light only ${key} 255 90 20` : `light only ${key} 0 110 255`);
}
function liveTrainer() {
  if (!T.running) return;
  const now = performance.now(), t = T.started ? (now - T.started) / 1000 : 0;
  document.getElementById("tr-time").textContent = fmt(t, 1);
  document.getElementById("tr-wpm").textContent = t > 1 ? fmt(T.correct / 5 / (t / 60)) : "0";
  document.getElementById("tr-acc").textContent = fmt(T.correct + T.errors ? T.correct * 100 / (T.correct + T.errors) : 100);
  const k = T.keys, bot = k.length ? k.filter((e) => e.p >= 3300).length * 100 / k.length : null;
  document.getElementById("tr-bottom").textContent = bot === null ? "—" : fmt(bot);
  requestAnimationFrame(liveTrainer);
}
async function startTrainer() {
  T.text = pickWords(T.lang, T.n);
  Object.assign(T, { pos: 0, started: 0, ended: 0, correct: 0, errors: 0, misses: {}, bad: false, keys: [], running: true, gaps: {}, lastAt: 0 });
  document.getElementById("tr-result").innerHTML = "";
  document.getElementById("tr-hint").textContent = "";
  renderText();
  document.getElementById("tr-text").focus();
  await window.keytrace.streamOn();
  lightNext(false);
  liveTrainer();
}
async function finishTrainer() {
  T.running = false;
  T.ended = performance.now();
  for (const el of Object.values(T.kb)) el.classList.remove("lit", "miss");
  if (S.board && S.board.connected) await S.board.cmd("light off");
  await window.keytrace.streamOff();
  const t = (T.ended - T.started) / 1000, wpm = T.correct / 5 / (t / 60);
  const acc = T.correct * 100 / (T.correct + T.errors);
  const k = T.keys, depth = k.length ? k.reduce((s, e) => s + e.p, 0) / k.length / 1000 : 0;
  const bot = k.length ? k.filter((e) => e.p >= 3300).length * 100 / k.length : 0;
  const misses = Object.entries(T.misses).sort((a, b) => b[1] - a[1]).slice(0, 6);
  const slow = Object.entries(T.gaps).map(([ch, v]) => [ch, v.sum / v.n, v.n]).filter((x) => x[2] >= 3)
    .sort((a, b) => b[1] - a[1]).slice(0, 5);
  const box = (k_, v, u) => `<div class="card"><div class="k">${k_}</div><div class="v">${v}<small>${u}</small></div></div>`;
  document.getElementById("tr-result").innerHTML =
    `<div class="sum">${box("Скорость", fmt(wpm), " сл/мин")}${box("Точность", fmt(acc, 1), " %")}` +
    `${box("Время", fmt(t, 1), " с")}${box("В упор", k.length ? fmt(bot) : "—", k.length ? " %" : "")}</div>` +
    `<div class="misses">${misses.length ? `Ошибался на: ${misses.map(([c, n]) => `<b>${c === " " ? "пробел" : c}</b> ×${n}`).join(", ")}. ` : "Без ошибок. "}` +
    `${slow.length ? `Дольше всего искал: ${slow.map(([c, ms]) => `<b>${c === " " ? "пробел" : c}</b> ${fmt(ms)} мс`).join(", ")}. ` : ""}` +
    `${k.length ? `Средняя глубина нажатия ${fmt(depth, 2)} мм — клавиша срабатывает на 2,0.` : "Подключи клавиатуру, чтобы видеть глубину нажатий."}</div>`;
  refresh();
}
function onTrainerKey(e) {
  if (!T.running || document.getElementById("view-trainer").classList.contains("active") === false) return;
  if (e.ctrlKey || e.metaKey || e.altKey) return;
  if (e.key.length !== 1) return;
  e.preventDefault();
  const want = T.text[T.pos], got = e.key.toLowerCase();
  const now = performance.now();
  if (!T.started) T.started = now;
  if (got === want) {
    if (T.lastAt) {
      const g = T.gaps[want] || (T.gaps[want] = { sum: 0, n: 0 });
      g.sum += now - T.lastAt;
      g.n++;
    }
    T.lastAt = now;
    T.correct++;
    T.pos++;
    T.bad = false;
    document.getElementById("tr-hint").textContent = "";
    renderText();
    if (T.pos >= T.text.length) return finishTrainer();
    lightNext(false);
    return;
  }
  /* the right key in the wrong layout: not a mistake, a hint */
  const other = T.lang === "ru" ? "en" : "ru";
  if (keyOf(got, other) && keyOf(got, other) === keyOf(want, T.lang)) {
    document.getElementById("tr-hint").textContent = T.lang === "ru" ? "Переключи раскладку на русскую" : "Switch the layout to English";
    return;
  }
  T.errors++;
  T.misses[want] = (T.misses[want] || 0) + 1;
  T.bad = true;
  renderText();
  lightNext(true);
}

/* ---------- wiring ---------- */
function setStatus(state) { /* true, false, "demo", "wait": the dongle is there, the keyboard is not on it */
  const el = document.getElementById("status"), btn = document.getElementById("connect"), on = state && state !== "wait";
  const way = S.board ? S.board.transport : "";
  el.className = "status " + (on && state !== true ? state : state === "wait" ? "wait" : on ? "on" : "off");
  el.textContent = state === "demo" ? "демо-данные" : state === "wait" ? "свисток есть, жду клавиатуру" :
    on ? "подключена" + (way === "ble" ? " по Bluetooth" : way === "dongle" ? " по 2.4 ГГц" : "") : "не подключена";
  btn.textContent = on ? (way === "ble" ? "Bluetooth" : way === "dongle" ? "2.4 ГГц" : "Подключена") : "Кабель";
  btn.disabled = !!on;
  for (const id of ["connect-bt", "connect-24"]) document.getElementById(id).style.display = on ? "none" : "";
  const b24 = document.getElementById("connect-24");
  b24.textContent = state === "wait" ? "Нажми Fn+Y" : "2.4 ГГц";
  b24.disabled = state === "wait";
  /* stats every 3 s on the cable; over the air (Bluetooth ~2 KB/s, dongle ~5) every 10 s */
  clearInterval(S.timer);
  if (on) { refresh(); S.timer = setInterval(() => { if (!T.running) refresh(); }, S.board.air ? 10000 : 3000); }
}
function init() {
  S.kb = buildKeyboard(document.getElementById("kb-stats"));
  T.kb = buildKeyboard(document.getElementById("kb-trainer"));
  renderStats();
  const demo = new URLSearchParams(location.search).has("demo") || !("serial" in navigator);
  const wire = (b) => {
    b.onState = (st) => {
      setStatus(st);
      if (st === true && window.keytrace.stream.users > 0) S.board.cmd("stream on"); /* replugged: the stream was on */
      for (const f of window.keytrace.stateListeners) f(st === "wait" ? false : st);
    };
    b.onKey = (e) => {
      if (T.running) T.keys.push(e);
      const el = S.kb[e.k];
      if (el) { el.classList.add("press"); setTimeout(() => el.classList.remove("press"), 90); }
      for (const f of window.keytrace.keyListeners) f(e);
    };
    return b;
  };
  S.board = wire(demo ? new DemoBoard() : new Board());
  window.keytrace.demo = demo;
  if (!("serial" in navigator))
    document.getElementById("status").textContent = "нет Web Serial — открой в Chrome";
  const fail = (e) => {
    const st = document.getElementById("status");
    st.style.fontSize = "13px";
    st.textContent = e && e.name === "NotFoundError" ? "не выбрана" :
      e && e.name === "HidOpenError" ? "macOS не дал открыть: Настройки → Конфиденциальность → Мониторинг ввода → Chrome" : "не открылась";
  };
  document.getElementById("connect").onclick = () => {
    if (!(S.board instanceof Board) || S.board instanceof HidBoard) {
      S.board.drop();
      S.board = wire(new Board());
      setStatus(false);
    }
    S.board.connect().catch(fail);
  };
  const viaHid = (...ways) => () => {
    if (!("hid" in navigator)) return fail({ name: "x" });
    S.board.drop();
    S.board = wire(new HidBoard(ways));
    setStatus(false);
    S.board.connect().catch(fail);
  };
  document.getElementById("connect-bt").onclick = viaHid("ble", "hid");
  document.getElementById("connect-24").onclick = viaHid("dongle");
  if (demo) S.board.connect();
  document.querySelector(".tabs").addEventListener("click", (ev) => { /* tabs added by plugins too */
    const b = ev.target.closest(".tab");
    if (!b) return;
    document.querySelectorAll(".tab").forEach((x) => x.classList.toggle("active", x === b));
    document.querySelectorAll(".view").forEach((v) => v.classList.toggle("active", v.id === "view-" + b.dataset.view));
    for (const f of window.keytrace.tabListeners) f(b.dataset.view);
  });
  document.querySelectorAll("#heat-mode button").forEach((b) => b.onclick = () => {
    document.querySelectorAll("#heat-mode button").forEach((x) => x.classList.toggle("on", x === b));
    S.mode = b.dataset.mode;
    paintHeat();
  });
  document.querySelectorAll("#tr-lang button").forEach((b) => b.onclick = () => {
    document.querySelectorAll("#tr-lang button").forEach((x) => x.classList.toggle("on", x === b));
    T.lang = b.dataset.lang;
  });
  document.querySelectorAll("#tr-len button").forEach((b) => b.onclick = () => {
    document.querySelectorAll("#tr-len button").forEach((x) => x.classList.toggle("on", x === b));
    T.n = +b.dataset.n;
  });
  document.getElementById("tr-start").onclick = startTrainer;
  document.getElementById("refresh").onclick = refresh;
  document.getElementById("reset").onclick = async () => {
    if (S.board && S.board.connected) { await S.board.cmd("stats reset"); refresh(); }
  };
  document.addEventListener("keydown", onTrainerKey);
  if ("serviceWorker" in navigator && (["localhost", "127.0.0.1"].includes(location.hostname) || location.protocol === "https:"))
    navigator.serviceWorker.register("sw.js").catch(() => {});
}
/* ---------- plugin API: app/*.js modules after this file add their own tabs ---------- */
window.keytrace = {
  get board() { return S.board; },            /* .connected, .cmd(text) -> {ok, lines}, .stats() */
  demo: false,                                /* no keyboard: show made-up data */
  keyListeners: [],                           /* K events {k, c, p, a, h, t} while `stream on` */
  stateListeners: [],                         /* true / false / "demo" */
  lineListeners: [],                          /* other stream lines, e.g. scope "S ..." */
  tabListeners: [],                           /* the view id that became active */
  onKey(f) { this.keyListeners.push(f); },
  onState(f) { this.stateListeners.push(f); },
  onLine(f) { this.lineListeners.push(f); },
  onTab(f) { this.tabListeners.push(f); },
  addTab(id, title) {                         /* -> the <section> to fill */
    const b = document.createElement("button");
    b.className = "tab";
    b.dataset.view = id;
    b.setAttribute("role", "tab");
    b.textContent = title;
    document.querySelector(".tabs").appendChild(b);
    const sec = document.createElement("section");
    sec.id = "view-" + id;
    sec.className = "view";
    document.querySelector("main").appendChild(sec);
    return sec;
  },
  ROWS, LEGEND, label, keyOf, buildKeyboard, fmt, mix, rgb,
  colors: { BASE, BLUE, GREEN, RED, ORANGE },
  stream: { users: 0 },                       /* modules that need `stream on` count themselves in/out */
  async streamOn() { if (this.stream.users++ === 0 && S.board.connected) await S.board.cmd("stream on"); },
  async streamOff() { if (--this.stream.users <= 0) { this.stream.users = 0; if (S.board.connected && !T.running) await S.board.cmd("stream off"); } },
};
init();
