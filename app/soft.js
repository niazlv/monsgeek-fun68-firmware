/* keytrace module "soft" — вкладка «Лёгкое касание»: тренировка печатать, не доводя клавишу до упора (docs/09-game.md).
 * Клавиша срабатывает на 2,0 мм, упор — 3,6 мм, «в упор» — глубже 3,3 мм. Работа пружины до глубины x мм:
 * W(x) = 25 x + 3,75 x² гс·мм (F = 25 гс + 7,5 гс/мм · x), 1 гс·мм = 9,80665 мкДж: до упора 1,36 мДж, до 2,0 мм 0,64 мДж.
 * Тренировка: `stream on` (через keytrace.streamOn) + `demo soft` (клавиатура сама вспыхивает зелёным/красным),
 * в конце `demo off`; итог в localStorage "keytrace.soft" {v, sessions:[{date, presses, soft, depth, uj, ideal, best, dur}],
 * daily:[{day, presses, bottom, over}]} — daily: доля «в упор» из `stats json` в обычном наборе, раз в день при открытии. */
(function () {
  "use strict";

  /* ================= ядро ================= */
  const GF_MM_UJ = 9.80665, BOTTOM = 3300;
  const work = (mm) => (25 * mm + 3.75 * mm * mm) * GF_MM_UJ;          /* мкДж */
  function summarize(events, bottomUm = BOTTOM) {
    let soft = 0, sumP = 0, sumW = 0, sumWa = 0, streak = 0, best = 0;
    for (const e of events) {
      const s = e.p < bottomUm;
      if (s) { soft++; streak++; best = Math.max(best, streak); } else streak = 0;
      sumP += e.p; sumW += work(e.p / 1000); sumWa += work(Math.min(e.p, e.a || 2000) / 1000);
    }
    const n = events.length;
    return n ? { presses: n, soft: soft * 100 / n, depth: sumP / n / 1000, uj: sumW / n, ideal: sumWa / n,
      over: sumW ? (sumW - sumWa) * 100 / sumW : 0, best, streak } : null;
  }
  const core = { work, summarize, GF_MM_UJ };
  if (typeof module !== "undefined" && module.exports) module.exports = core;
  if (typeof window === "undefined" || !window.keytrace) return;

  /* ================= экран ================= */
  const kt = window.keytrace;
  const { fmt, mix, rgb, colors: C } = kt;
  const STORE = kt.demo ? "keytrace.soft.demo" : "keytrace.soft";     /* демо не портит настоящую историю */
  const MIN_SAVE = 20, TRAVEL = 3600, BIN = 100;
  const SER = { train: "#4f8cff", daily: "#e76624" };                    /* проверено на тёмном фоне: CVD ΔE 29 */
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const dayKey = (d) => `${d.getFullYear()}-${String(d.getMonth() + 1).padStart(2, "0")}-${String(d.getDate()).padStart(2, "0")}`;
  const sleep = (t) => new Promise((r) => setTimeout(r, t));
  const plural = (n, one, few, many) => {      /* 1 нажатие, 2 нажатия, 5 нажатий */
    const a = Math.abs(Math.round(n)) % 100, b = a % 10;
    return a > 10 && a < 20 ? many : b === 1 ? one : b >= 2 && b <= 4 ? few : many;
  };

  const sec = kt.addTab("soft", "Лёгкое касание");
  sec.innerHTML = `
  <div class="panel sf-main">
    <div class="panel-head">
      <div class="sf-title">
        <h2>Лёгкое касание</h2>
        <p class="hint">Клавиша срабатывает на 2,0 мм, а упор — на 3,6. Всё, что глубже, — лишняя работа пальца и удар
          по корпусу: пружина до упора берёт 1,36 мДж, до точки срабатывания хватило бы 0,64. Цель — отпускать клавишу,
          как только она сработала. Зелёная вспышка — мягко, красная — в упор.</p>
      </div>
      <div class="controls"><button class="btn primary" id="sf-go">Начать тренировку</button></div>
    </div>
    <div class="sf-note" id="sf-note" hidden></div>
    <div class="cards sf-cards" id="sf-cards"></div>
    <div class="sf-meter-box">
      <div class="sf-meter-head"><span>Где остановился палец</span><span id="sf-last"></span></div>
      <div class="sf-meter" id="sf-meter">
        <div class="sf-zone sf-z-idle" id="sf-z-idle"></div><div class="sf-zone sf-z-soft" id="sf-z-soft"></div><div class="sf-zone sf-z-hard" id="sf-z-hard"></div>
        <div class="sf-bins" id="sf-bins"></div>
        <div class="sf-needle" id="sf-needle" hidden></div>
      </div>
      <div class="sf-scale" id="sf-scale"></div>
    </div>
    <div class="sf-coach" id="sf-coach">Нажми «Начать тренировку» и печатай что угодно — в любом окне. Клавиатура присылает глубину каждого нажатия.</div>
    <div class="kb small sf-kb" id="sf-kb"></div>
  </div>

  <div class="panel sf-hist">
    <div class="panel-head">
      <div><h2>Прогресс</h2><p class="hint" id="sf-today"></p></div>
      <div class="sf-legend"><span><i style="background:${SER.train}"></i>тренировки — доля мягких</span><span><i style="background:${SER.daily}"></i>обычный набор за день — не в упор</span></div>
    </div>
    <div class="sf-ba" id="sf-ba"></div>
    <div class="sf-chart" id="sf-chart"><div class="sf-tip" id="sf-tip" hidden></div></div>
    <details class="sf-table"><summary>Все тренировки таблицей</summary><div id="sf-table"></div></details>
  </div>`;

  const $ = (id) => document.getElementById(id);
  const kb = kt.buildKeyboard($("sf-kb"));
  $("sf-bins").innerHTML = Array.from({ length: TRAVEL / BIN }, () => "<i></i>").join("");
  const bins = [...$("sf-bins").children];

  const L = { running: false, ev: [], streak: 0, best: 0, hist: new Array(TRAVEL / BIN).fill(0), perKey: {}, t0: 0,
    a: 2000, bottom: BOTTOM, fw: null, sim: null, simTimer: null, msgAt: 0 };

  /* ---------- хранилище ---------- */
  function load() {
    try {
      const d = JSON.parse(localStorage.getItem(STORE) || "null");
      if (d && d.v === 1 && Array.isArray(d.sessions)) return Object.assign({ daily: [] }, d);
    } catch (e) { /* испорчено — начнём заново */ }
    return { v: 1, sessions: [], daily: [] };
  }
  let H = load();
  const save = () => localStorage.setItem(STORE, JSON.stringify(H));

  /* демо: правдоподобная история за две недели, чтобы было что смотреть */
  if (kt.demo && !H.sessions.length) {
    const now = Date.now(), dayMs = 864e5;
    const plan = [[13, 6], [12, 11], [10, 15], [9, 19], [7, 24], [6, 22], [4, 31], [3, 35], [1, 41]];
    H.sessions = plan.map(([ago, s], i) => {
      const depth = 3.47 - s * 0.0105, uj = work(depth) * (1 + 0.02 * Math.sin(i));
      return { date: new Date(now - ago * dayMs - (i % 3) * 36e5).toISOString(), presses: 260 + ((i * 97) % 180), soft: s,
        depth: +depth.toFixed(3), uj: Math.round(uj), ideal: 637, best: 4 + Math.round(s / 2.2), dur: 140 + i * 9 };
    });
    H.daily = [14, 12, 11, 9, 8, 7, 5, 4, 3, 2, 1].map((ago, i) => ({
      day: dayKey(new Date(now - ago * dayMs)), presses: 3000 + i * 410, bottom: 93 - i * 1.6 - (i % 2), over: 54 - i * 0.9 }));
    save();
  }

  /* ---------- тренировка ---------- */
  function note(html) { const el = $("sf-note"); el.hidden = !html; el.innerHTML = html || ""; }
  async function start() {
    if (!kt.board || !kt.board.connected) return note("Клавиатура не подключена — нажми вверху «Кабель», «Bluetooth» или «2.4 ГГц».");
    Object.assign(L, { running: true, ev: [], streak: 0, best: 0, hist: L.hist.fill(0), perKey: {}, t0: Date.now(), fw: null });
    kt.softActive = true;                                    /* «Хозяин» не путает тренировку с чужим набором */
    for (const el of Object.values(kb)) { el.style.background = ""; el.querySelector(".num").textContent = ""; }
    $("sf-go").textContent = "Закончить";
    $("sf-go").classList.remove("primary");
    coach("Печатай как обычно, но отпускай клавишу, как только она сработала. Цель — серия зелёных подряд.");
    note("");
    renderLive();
    if (kt.demo) { simStart(); return; }
    await kt.streamOn();
    const r = await kt.board.cmd("demo soft");
    L.fw = r.ok;
    if (!r.ok && L.running) note("Обнови прошивку: клавиатура пока не умеет сама вспыхивать (<code>demo soft</code>) — смотри на экранную клавиатуру.");
  }
  async function finish() {
    if (!L.running) return;
    L.running = false;
    kt.softActive = false;
    simStop();
    $("sf-go").textContent = "Начать тренировку";
    $("sf-go").classList.add("primary");
    if (!kt.demo) {
      if (L.fw && kt.board.connected) await kt.board.cmd("demo off");
      await kt.streamOff();
    }
    const s = summarize(L.ev, L.bottom);
    if (!s || s.presses < MIN_SAVE) {
      coach(`Короткая тренировка (${fmt(s ? s.presses : 0)} ${plural(s ? s.presses : 0, "нажатие", "нажатия", "нажатий")}) — не сохранена. Нужно хотя бы ${MIN_SAVE}.`);
      return;
    }
    const prev = H.sessions[H.sessions.length - 1];
    H.sessions.push({ date: new Date().toISOString(), presses: s.presses, soft: +s.soft.toFixed(1), depth: +s.depth.toFixed(3),
      uj: Math.round(s.uj), ideal: Math.round(s.ideal), best: s.best, dur: Math.round((Date.now() - L.t0) / 1000) });
    save();
    coach(`Сохранено: ${fmt(s.presses)} ${plural(s.presses, "нажатие", "нажатия", "нажатий")}, мягких ${fmt(s.soft)} %${prev ? ` (в прошлый раз ${fmt(prev.soft)} %)` : ""}, ` +
      `лучшая серия ${fmt(s.best)}, ${fmt(s.uj)} мкДж на нажатие.`);
    renderHistory();
  }

  function onEvent(e) {
    if (!L.running || !e || !isFinite(e.p)) return;
    L.ev.push(e);
    if (e.a) L.a = e.a;
    const soft = e.p < L.bottom;
    const was = L.streak;
    if (soft) { L.streak++; L.best = Math.max(L.best, L.streak); } else L.streak = 0;
    L.hist[Math.min(L.hist.length - 1, Math.max(0, Math.floor(e.p / BIN)))]++;
    const pk = L.perKey[e.k] || (L.perKey[e.k] = { n: 0, hard: 0 });
    pk.n++; if (!soft) pk.hard++;
    flash(e.k, soft, pk);
    if (soft && [10, 25, 50, 100].includes(L.streak)) coach(`${fmt(L.streak)} подряд без упора!`, true);
    else if (!soft && was >= 8) coach(`Серия ${fmt(was)} прервалась на ${keyName(e.k)} — ничего, ещё раз.`);
    renderLive(e);
  }
  kt.onKey((e) => { if (!kt.demo) onEvent(e); });
  kt.onState((st) => {
    if (st === false && L.running) finish();
    if (st === true && L.running && !kt.demo) kt.board.cmd("stream on").then(() => kt.board.cmd("demo soft"));
  });

  const keyName = (k) => (k === "Space" ? "пробеле" : k === "Backspace" ? "⌫" : kt.label(k));
  function flash(k, soft, pk) {
    const el = kb[k];
    if (!el) return;
    el.classList.remove("sf-soft", "sf-hard");
    void el.offsetWidth;
    el.classList.add(soft ? "sf-soft" : "sf-hard");
    const share = pk.hard / pk.n;
    el.style.background = rgb(mix(C.BASE, mix(C.GREEN, C.RED, share), 0.25 + 0.35 * Math.min(1, pk.n / 8)));
    el.querySelector(".num").textContent = pk.n >= 3 ? `${Math.round(share * 100)}%` : "";
  }
  function coach(text, good) {
    const el = $("sf-coach");
    el.textContent = text;
    el.classList.toggle("good", !!good);
    L.msgAt = Date.now();
  }

  /* ---------- живые цифры ---------- */
  const card = (k, v, u, s, cls) => `<div class="card${cls ? " " + cls : ""}"><div class="k">${k}</div><div class="v">${v}<small>${u}</small></div><div class="s">${s}</div></div>`;
  function renderLive(e) {
    const s = summarize(L.ev, L.bottom);
    if (!s) {
      $("sf-cards").innerHTML = card("Мягких", "—", "", "глубже 3,3 мм — «в упор»") + card("Серия", "—", "", "мягких подряд") +
        card("Глубина", "—", "", "срабатывает на 2,0 · упор 3,6 мм") + card("Работа", "—", "", "пружины на одно нажатие");
    } else {
      $("sf-cards").innerHTML =
        card("Мягких", fmt(s.soft), " %", `${fmt(s.presses - Math.round(s.presses * (100 - s.soft) / 100))} из ${fmt(s.presses)} без упора`, s.soft >= 50 ? "sf-good" : "") +
        card("Серия", fmt(L.streak), "", `рекорд тренировки ${fmt(L.best)}`, L.streak >= 10 ? "sf-good" : "") +
        card("Глубина", fmt(s.depth, 2), " мм", `в среднем; срабатывает на ${fmt(L.a / 1000, 1)}`) +
        card("Работа", fmt(s.uj), " мкДж", `на нажатие; нужно ${fmt(s.ideal)} — лишние ${fmt(s.over)} %`);
    }
    renderMeter(e);
  }
  function renderMeter(e) {
    const a = L.a, b = L.bottom;
    $("sf-z-idle").style.width = `${a * 100 / TRAVEL}%`;
    $("sf-z-soft").style.left = `${a * 100 / TRAVEL}%`;
    $("sf-z-soft").style.width = `${(b - a) * 100 / TRAVEL}%`;
    $("sf-z-hard").style.left = `${b * 100 / TRAVEL}%`;
    $("sf-z-hard").style.width = `${(TRAVEL - b) * 100 / TRAVEL}%`;
    const mx = Math.max(1, ...L.hist);
    bins.forEach((el, i) => {
      const c = (i + 0.5) * BIN;
      el.style.height = `${L.hist[i] ? 6 + 94 * L.hist[i] / mx : 0}%`;
      el.className = c >= b ? "hard" : c < a ? "idle" : "soft";
      el.title = L.hist[i] ? `${fmt(i * BIN / 1000, 1)}–${fmt((i + 1) * BIN / 1000, 1)} мм: ${fmt(L.hist[i])} ${plural(L.hist[i], "нажатие", "нажатия", "нажатий")}` : "";
    });
    const nd = $("sf-needle");
    if (e) {
      nd.hidden = false;
      nd.style.left = `${Math.min(100, e.p * 100 / TRAVEL)}%`;
      nd.className = "sf-needle " + (e.p < b ? "soft" : "hard");
      $("sf-last").textContent = `последнее: ${fmt(e.p / 1000, 2)} мм на ${e.k === "Space" ? "пробеле" : kt.label(e.k)}`;
    } else if (!L.ev.length) { nd.hidden = true; $("sf-last").textContent = ""; }
  }
  $("sf-scale").innerHTML = [[0, "0"], [1000, "1"], [2000, "2,0 срабатывание"], [3000, "3"], [3300, "3,3 упор"], [3600, "3,6 мм"]]
    .map(([v, t]) => `<span style="left:${v * 100 / TRAVEL}%"${v === 3600 ? ' class="end"' : v === 0 ? ' class="start"' : ""}>${t}</span>`).join("");

  /* ---------- демо: печатающий, который понемногу учится ---------- */
  function simStart() {
    simStop();
    if (!kt.demo || !L.running || !sec.classList.contains("active")) return;
    const words = (window.WORDS && window.WORDS.ru) ? window.WORDS.ru.slice(0, 250) : ["привет", "лёгкое", "касание"];
    let q = [], t = 1e6;
    const g = () => Math.sqrt(-2 * Math.log(1 - Math.random())) * Math.cos(2 * Math.PI * Math.random());
    const next = () => {
      while (!q.length) {
        for (const ch of words[Math.floor(Math.random() * words.length)]) { const k = kt.keyOf(ch, "ru"); if (k) q.push(k); }
        q.push("Space");
      }
      return q.shift();
    };
    let focus = 0;   /* «собранность»: то держит серию, то срывается */
    const prev = H.sessions[H.sessions.length - 1], from = prev ? Math.max(0.15, prev.soft / 100 - 0.05) : 0.2;
    const tick = () => {
      if (!L.running) return;
      const k = next(), n = L.ev.length;
      focus = Math.max(-1, Math.min(1, focus * 0.9 + g() * 0.35));
      const pSoft = Math.min(0.85, from + n * 0.0015 + focus * 0.22) * (k === "Space" ? 0.6 : 1);
      const soft = Math.random() < pSoft;
      const p = soft ? Math.round(Math.min(3290, Math.max(2040, 2780 + g() * 230))) : Math.round(Math.min(3600, Math.max(3300, 3500 + g() * 70)));
      const h = Math.round(Math.max(30, 92 + g() * 18));
      t += 150 + Math.abs(g()) * 90;
      onEvent({ k, c: 0, p, a: 2000, h, t: Math.round(t + h) });
      L.simTimer = setTimeout(tick, 120 + Math.random() * 110);
    };
    L.simTimer = setTimeout(tick, 300);
  }
  function simStop() { clearTimeout(L.simTimer); L.simTimer = null; }

  /* ---------- снимок обычного набора: раз в день, при открытии вкладки ---------- */
  async function snapshot() {
    if (!kt.board || !kt.board.connected) return;
    let d = null;
    try { d = await kt.board.stats(); } catch (e) { d = null; }
    if (!d || !Array.isArray(d.keys)) return;
    if (d.bottom_um) L.bottom = d.bottom_um;
    const presses = d.keys.reduce((s, k) => s + k[1], 0), bottoms = d.keys.reduce((s, k) => s + k[2], 0);
    const over = d.work_uj ? (d.work_uj - d.needed_uj) * 100 / d.work_uj : 0;
    $("sf-today").textContent = presses ? `Обычный набор сейчас (stats): ${fmt(bottoms * 100 / presses)} % нажатий в упор, ` +
      `${fmt(over)} % работы пружин — дожим.` : "";
    if (kt.demo || presses < 50) return;                     /* демо-цифры каждый раз случайные — в историю не пишем */
    const day = dayKey(new Date()), row = { day, presses, bottom: +(bottoms * 100 / presses).toFixed(1), over: +over.toFixed(1) };
    const i = H.daily.findIndex((x) => x.day === day);
    if (i >= 0) H.daily[i] = row; else H.daily.push(row);
    H.daily.sort((a, b) => (a.day < b.day ? -1 : 1));
    save();
    renderHistory();
  }

  /* ---------- история ---------- */
  function renderBA() {
    const s = H.sessions, d = H.daily;
    if (s.length < 2) {
      $("sf-ba").innerHTML = `<div class="sf-ba-empty">${s.length ? "После второй тренировки здесь будет «до → после»." : "Пока нет тренировок — история появится после первой."}</div>`;
      return;
    }
    const a = s[0], b = s[s.length - 1];
    const item = (k, from, to, unit, better, digits = 0) => {
      const good = better === "up" ? to > from : to < from;
      const same = Math.abs(to - from) < Math.pow(10, -digits) / 2;
      return `<div class="card sf-ba-card"><div class="k">${k}${unit ? `, ${unit.trim()}` : ""}</div><div class="v"><span class="sf-from">${fmt(from, digits)}</span>` +
        `<span class="sf-arrow">→</span>${fmt(to, digits)}</div>` +
        `<div class="s ${same ? "" : good ? "sf-up" : "sf-down"}">${same ? "без изменений" : `${to > from ? "+" : "−"}${fmt(Math.abs(to - from), digits)}${unit === " %" ? " п. п." : unit}`}</div></div>`;
    };
    let html = item("Мягких", a.soft, b.soft, " %", "up") + item("Глубина", a.depth, b.depth, " мм", "down", 2) +
      item("Работа", a.uj, b.uj, " мкДж", "down") + item("Лучшая серия", a.best || 0, b.best || 0, "", "up");
    if (d.length >= 2) html += item("В упор за день", d[0].bottom, d[d.length - 1].bottom, " %", "down");
    $("sf-ba").innerHTML = `<div class="sf-ba-head">Первая тренировка ${new Date(a.date).toLocaleDateString("ru-RU")} → последняя ${new Date(b.date).toLocaleDateString("ru-RU")} · всего ${fmt(s.length)}</div><div class="sf-ba-row">${html}</div>`;
  }

  let PTS = [];
  function renderChart() {
    const box = $("sf-chart"), W = box.clientWidth, Hh = 230;
    const old = box.querySelector("svg");
    if (old) old.remove();
    if (!W) return;
    const tr = H.sessions.map((s) => ({ x: Date.parse(s.date), y: s.soft, s, kind: "train" }));
    const dl = H.daily.map((d) => ({ x: Date.parse(d.day + "T12:00:00"), y: 100 - d.bottom, d, kind: "daily" }));
    const all = tr.concat(dl);
    const ns = "http://www.w3.org/2000/svg";
    const svg = document.createElementNS(ns, "svg");
    svg.setAttribute("viewBox", `0 0 ${W} ${Hh}`);
    svg.setAttribute("width", W); svg.setAttribute("height", Hh);
    const Lm = 44, Rm = 118, Tm = 12, Bm = 26, pw = W - Lm - Rm, ph = Hh - Tm - Bm;
    let x0 = all.length ? Math.min(...all.map((p) => p.x)) : Date.now() - 6 * 864e5, x1 = all.length ? Math.max(...all.map((p) => p.x)) : Date.now();
    if (x1 - x0 < 2 * 864e5) { const m = (x0 + x1) / 2; x0 = m - 864e5; x1 = m + 864e5; }
    const pad = (x1 - x0) * 0.04; x0 -= pad; x1 += pad;
    const yMax = Math.min(100, Math.max(50, Math.ceil((Math.max(0, ...all.map((p) => p.y)) + 8) / 25) * 25));
    const X = (x) => Lm + pw * (x - x0) / (x1 - x0), Y = (y) => Tm + ph * (1 - y / yMax);
    let html = "";
    for (let v = 0; v <= yMax; v += 25)
      html += `<line class="sf-grid" x1="${Lm}" x2="${Lm + pw}" y1="${Y(v) + 0.5}" y2="${Y(v) + 0.5}"/><text class="sf-ax" x="${Lm - 8}" y="${Y(v) + 4}" text-anchor="end">${v} %</text>`;
    const days = Math.max(1, Math.round((x1 - x0) / 864e5)), step = Math.max(1, Math.ceil(days / 7));
    const d0 = new Date(x0); d0.setHours(12, 0, 0, 0);
    for (let t = d0.getTime(), i = 0; t <= x1; t += 864e5, i++) {
      if (t < x0 || i % step) continue;
      html += `<text class="sf-ax" x="${X(t)}" y="${Hh - 6}" text-anchor="middle">${new Date(t).toLocaleDateString("ru-RU", { day: "numeric", month: "short" }).replace(".", "")}</text>`;
    }
    const path = (pts) => pts.map((p, i) => `${i ? "L" : "M"}${X(p.x).toFixed(1)},${Y(p.y).toFixed(1)}`).join("");
    const ends = [];
    for (const [pts, col, name] of [[dl, SER.daily, "обычный"], [tr, SER.train, "тренировки"]]) {
      if (!pts.length) continue;
      if (pts.length > 1) html += `<path d="${path(pts)}" fill="none" stroke="${col}" stroke-width="2" stroke-linejoin="round" stroke-linecap="round"/>`;
      for (const p of pts) html += `<circle cx="${X(p.x)}" cy="${Y(p.y)}" r="4" fill="${col}" stroke="var(--panel)" stroke-width="2"/>`;
      const last = pts[pts.length - 1];
      ends.push({ y: Y(last.y), x: X(last.x), t: `${name} ${fmt(last.y)} %` });
    }
    if (ends.length === 2 && Math.abs(ends[0].y - ends[1].y) < 15) {           /* развести подписи на концах */
      const [a, b] = ends[0].y < ends[1].y ? ends : [ends[1], ends[0]];
      const m = (a.y + b.y) / 2; a.y = m - 8; b.y = m + 8;
    }
    for (const e of ends) html += `<text class="sf-end" x="${Lm + pw + 10}" y="${e.y + 4}">${esc(e.t)}</text>`;
    if (!all.length) html += `<text class="sf-ax" x="${Lm + pw / 2}" y="${Tm + ph / 2}" text-anchor="middle">здесь появятся тренировки и дни</text>`;
    html += `<line id="sf-cross" class="sf-cross" x1="0" x2="0" y1="${Tm}" y2="${Tm + ph}" visibility="hidden"/>`;
    svg.innerHTML = html;
    box.appendChild(svg);
    PTS = all.map((p) => ({ ...p, px: X(p.x), py: Y(p.y) }));
  }
  function tipAt(mx, my) {
    const tip = $("sf-tip"), cross = $("sf-cross");
    let best = null, bd = 28;
    for (const p of PTS) { const d = Math.hypot(p.px - mx, (p.py - my) * 0.35); if (d < bd) { bd = d; best = p; } }
    if (!best) { tip.hidden = true; if (cross) cross.setAttribute("visibility", "hidden"); return; }
    const dt = new Date(best.x);
    tip.innerHTML = best.kind === "train"
      ? `<b>Тренировка</b> · ${dt.toLocaleDateString("ru-RU")} ${dt.toLocaleTimeString("ru-RU", { hour: "2-digit", minute: "2-digit" })}<br>` +
        `мягких ${fmt(best.s.soft)} % из ${fmt(best.s.presses)} нажатий<br>глубина ${fmt(best.s.depth, 2)} мм · ${fmt(best.s.uj)} мкДж на нажатие<br>лучшая серия ${fmt(best.s.best || 0)}`
      : `<b>Обычный набор</b> · ${dt.toLocaleDateString("ru-RU")}<br>в упор ${fmt(best.d.bottom)} % из ${fmt(best.d.presses)} нажатий<br>дожим — ${fmt(best.d.over || 0)} % работы`;
    tip.hidden = false;
    const bw = tip.offsetWidth, W = $("sf-chart").clientWidth;
    tip.style.left = `${Math.min(W - bw - 4, Math.max(4, best.px + 12))}px`;
    tip.style.top = `${Math.max(0, best.py - 30)}px`;
    if (cross) { cross.setAttribute("x1", best.px); cross.setAttribute("x2", best.px); cross.setAttribute("visibility", "visible"); }
  }
  $("sf-chart").addEventListener("mousemove", (e) => {
    const r = $("sf-chart").getBoundingClientRect();
    tipAt(e.clientX - r.left, e.clientY - r.top);
  });
  $("sf-chart").addEventListener("mouseleave", () => tipAt(-1e4, -1e4));

  function renderTable() {
    const rows = [...H.sessions].reverse().map((s) => `<tr><td>${new Date(s.date).toLocaleString("ru-RU", { day: "2-digit", month: "2-digit", hour: "2-digit", minute: "2-digit" })}</td>` +
      `<td>${fmt(s.presses)}</td><td>${fmt(s.soft)} %</td><td>${fmt(s.depth, 2)} мм</td><td>${fmt(s.uj)}</td><td>${fmt(s.best || 0)}</td></tr>`).join("");
    const days = [...H.daily].reverse().map((d) => `<tr><td>${d.day.split("-").reverse().join(".")}</td><td>${fmt(d.presses)}</td><td>${fmt(d.bottom)} %</td><td>${fmt(d.over || 0)} %</td></tr>`).join("");
    $("sf-table").innerHTML = (rows ? `<table><thead><tr><th>Когда</th><th>Нажатий</th><th>Мягких</th><th>Глубина</th><th>мкДж/нажатие</th><th>Серия</th></tr></thead><tbody>${rows}</tbody></table>` : `<p class="hint">Тренировок пока нет.</p>`) +
      (days ? `<table><thead><tr><th>День (stats)</th><th>Нажатий</th><th>В упор</th><th>Дожим</th></tr></thead><tbody>${days}</tbody></table>` : "");
  }
  function renderHistory() { renderBA(); renderChart(); renderTable(); }

  /* ---------- кнопки, вкладка ---------- */
  $("sf-go").onclick = () => (L.running ? finish() : start());
  kt.onTab((v) => {
    if (v !== "soft") { if (kt.demo) simStop(); return; }
    requestAnimationFrame(renderHistory);
    if (kt.demo && L.running) simStart();
    sleep(50).then(snapshot);
  });
  window.addEventListener("resize", () => { if (sec.classList.contains("active")) renderChart(); });
  renderLive();
  renderHistory();
})();
