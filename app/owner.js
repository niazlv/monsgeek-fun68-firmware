/* keytrace module "owner" — вкладка «Хозяин»: клавиатура узнаёт, кто за ней печатает (docs/10-typing.md).
 * Обычная клавиатура знает только время нажатий, эта — ещё и глубину каждого (датчики Холла). Признаки нажатия:
 * удержание h, самая глубокая точка p и пауза от предыдущего нажатия до этого (пара «prev>cur», только если < 1 с).
 * Профиль: медиана и разброс (1,4826·MAD, с нижним пределом) по клавишам и парам, где >= 5 нажатий, плюс общие
 * значения на всё остальное. Узнавание: окно из 60 последних нажатий -> по каждому признаку среднее |z| (|z| <= 3)
 * -> среднее по признакам D -> оценка 0..100. Порог — 5-й процентиль оценок своих же окон при записи (каждый кусок
 * записи оценивается профилем, построенным без него, leave-one-chunk-out) минус половина разброса p50 - p5.
 * Ядро — чистые функции; в Node доступно через module.exports (проверка без браузера). */
(function () {
  "use strict";

  /* ================= ядро ================= */
  const CFG = {
    enroll: 400,            /* нажатий для профиля */
    window: 60,             /* окно узнавания */
    minN: 5,                /* меньше — берём запасное значение */
    flightMax: 1000,        /* пауза длиннее — человек отвлёкся, не почерк */
    holdMax: 3000,          /* дольше — автоповтор или модификатор, выбрасываем */
    zClip: 3,
    floor: { h: 8, p: 50, f: 15 },   /* нижний предел разброса: мс, мкм, мс */
    dGood: 0.8,             /* среднее |z| нормального распределения: «точно как в профиле» -> 100 */
    dBad: 2.2,              /* в среднем на 2,2σ мимо -> 0 */
    chunks: 5, step: 5, pct: 0.05,
    margin: 0.5,            /* порог ниже 5-го процентиля на половину разброса (p50 - p5): запас на другой день */
    thrMin: 15, thrMax: 85,
    bottomUm: 3300,
  };

  function median(a) {
    if (!a.length) return NaN;
    const s = Float64Array.from(a).sort();
    const m = s.length >> 1;
    return s.length % 2 ? s[m] : (s[m - 1] + s[m]) / 2;
  }
  function robust(a, floor) {
    const m = median(a);
    const mad = median(a.map((x) => Math.abs(x - m)));
    return [m, Math.max(floor, 1.4826 * mad)];
  }
  function percentile(a, q) {
    if (!a.length) return NaN;
    const s = Float64Array.from(a).sort();
    const x = (s.length - 1) * q, i = Math.floor(x), f = x - i;
    return i + 1 < s.length ? s[i] * (1 - f) + s[i + 1] * f : s[i];
  }
  const clamp = (x, a, b) => Math.max(a, Math.min(b, x));

  /* события потока (по отпусканию) -> признаки в порядке нажатий */
  function extract(events) {
    const ev = [];
    for (const e of events) {
      if (!e || typeof e.k !== "string" || !isFinite(e.h) || !isFinite(e.p) || !isFinite(e.t)) continue;
      if (e.h < 0 || e.h > CFG.holdMax) continue;
      ev.push({ k: e.k, h: +e.h, p: +e.p, down: e.t - e.h });
    }
    ev.sort((a, b) => a.down - b.down);
    const out = [];
    for (let i = 0; i < ev.length; i++) {
      const e = ev[i], prev = ev[i - 1];
      let f = null, dg = null;
      if (prev) {
        const df = e.down - prev.down;
        if (df > 0 && df < CFG.flightMax) { f = df; dg = prev.k + ">" + e.k; }
      }
      out.push({ k: e.k, h: e.h, p: e.p, f, dg });
    }
    return out;
  }

  function buildProfile(feats) {
    const byKey = {}, byDg = {}, into = {}, all = { h: [], p: [], f: [] };
    let bottoms = 0;
    for (const x of feats) {
      const k = byKey[x.k] || (byKey[x.k] = { h: [], p: [] });
      k.h.push(x.h); k.p.push(x.p);
      all.h.push(x.h); all.p.push(x.p);
      if (x.p >= CFG.bottomUm) bottoms++;
      if (x.f !== null) {
        (byDg[x.dg] || (byDg[x.dg] = [])).push(x.f);
        (into[x.k] || (into[x.k] = [])).push(x.f);
        all.f.push(x.f);
      }
    }
    const F = CFG.floor, P = { v: 1, n: feats.length, keys: {}, digraphs: {}, into: {}, global: {} };
    for (const [k, v] of Object.entries(byKey))
      if (v.h.length >= CFG.minN) P.keys[k] = { h: robust(v.h, F.h), p: robust(v.p, F.p), n: v.h.length };
    for (const [d, v] of Object.entries(byDg)) if (v.length >= CFG.minN) P.digraphs[d] = robust(v, F.f).concat(v.length);
    for (const [k, v] of Object.entries(into)) if (v.length >= CFG.minN) P.into[k] = robust(v, F.f);
    P.global = {
      h: all.h.length ? robust(all.h, F.h) : [100, 30],
      p: all.p.length ? robust(all.p, F.p) : [3300, 300],
      f: all.f.length ? robust(all.f, F.f) : [180, 80],
    };
    P.bottom = feats.length ? bottoms / feats.length : 0;
    return P;
  }

  const ref = (P, k, type) => (P.keys[k] ? P.keys[k][type] : P.global[type]);
  const refF = (P, dg, k) => P.digraphs[dg] || P.into[k] || P.global.f;
  function toScore(D) { return Math.round(100 * clamp((CFG.dBad - D) / (CFG.dBad - CFG.dGood), 0, 1)); }

  /* окно признаков -> {D, score, parts{h,p,f}: {n, z (ср. |z|), bias (ср. z), delta (в мс/мкм)}, keys[]} */
  function scoreWindow(P, feats) {
    const acc = {}, per = {};
    const add = (type, v, r, k) => {
      const z = clamp((v - r[0]) / r[1], -CFG.zClip, CFG.zClip);
      const a = acc[type] || (acc[type] = { n: 0, abs: 0, z: 0, d: 0 });
      a.n++; a.abs += Math.abs(z); a.z += z; a.d += v - r[0];
      if (type !== "f") {
        const q = per[k] || (per[k] = { n: 0, abs: 0, dh: 0, dp: 0, h: 0, p: 0 });
        q.n++; q.abs += Math.abs(z);
        if (type === "h") { q.dh += v - r[0]; q.h = r[0]; } else { q.dp += v - r[0]; q.p = r[0]; }
      }
    };
    for (const x of feats) {
      add("h", x.h, ref(P, x.k, "h"), x.k);
      add("p", x.p, ref(P, x.k, "p"), x.k);
      if (x.f !== null) add("f", x.f, refF(P, x.dg, x.k), x.k);
    }
    const parts = {};
    let sum = 0, m = 0;
    for (const [t, a] of Object.entries(acc)) {
      parts[t] = { n: a.n, z: a.abs / a.n, bias: a.z / a.n, delta: a.d / a.n };
      sum += parts[t].z; m++;
    }
    const D = m ? sum / m : NaN;
    const keys = Object.entries(per).map(([k, q]) => ({
      k, n: q.n / 2, z: q.abs / q.n, dh: q.dh / (q.n / 2), dp: q.dp / (q.n / 2), h: q.h, p: q.p,
    })).sort((a, b) => b.z * Math.sqrt(b.n) - a.z * Math.sqrt(a.n));
    return { D, score: m ? toScore(D) : null, parts, keys, n: feats.length };
  }

  /* порог по себе: кусок записи — профилем без этого куска, окна по 60 с шагом 5 */
  function calibrate(feats) {
    const n = feats.length, K = CFG.chunks, W = CFG.window;
    const size = Math.floor(n / K), scores = [];
    for (let c = 0; c < K; c++) {
      const lo = c * size, hi = c === K - 1 ? n : lo + size;
      const P = buildProfile(feats.slice(0, lo).concat(feats.slice(hi)));
      for (let s = lo; s + W <= hi; s += CFG.step) scores.push(scoreWindow(P, feats.slice(s, s + W)).score);
    }
    const p5 = percentile(scores, CFG.pct), p50 = percentile(scores, 0.5);
    const thr = isFinite(p5) ? p5 - CFG.margin * Math.max(0, p50 - p5) : 50;
    return { threshold: Math.round(clamp(thr, CFG.thrMin, CFG.thrMax)), p5, p50, windows: scores.length };
  }

  /* запись: события -> профиль с порогом (или null, если нажатий мало) */
  function enroll(events) {
    const feats = extract(events);
    if (feats.length < CFG.window * CFG.chunks) return null;
    const P = buildProfile(feats);
    const cal = calibrate(feats);
    P.threshold = cal.threshold;
    P.calib = { p5: cal.p5, p50: cal.p50, windows: cal.windows };
    return P;
  }

  /* узнавание по последним событиям: признаки последних W нажатий */
  function judge(P, events) {
    const feats = extract(events).slice(-CFG.window);
    const r = scoreWindow(P, feats);
    r.full = feats.length >= CFG.window;
    r.me = r.score !== null && r.score >= P.threshold;
    return r;
  }

  /* ---------- выдуманный печатающий: для демо (и как пример формы данных) ---------- */
  function mulberry32(a) {
    return function () {
      a |= 0; a = (a + 0x6D2B79F5) | 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }
  function hash(s) { let h = 2166136261; for (let i = 0; i < s.length; i++) h = Math.imul(h ^ s.charCodeAt(i), 16777619); return h >>> 0; }
  const gauss = (rng) => Math.sqrt(-2 * Math.log(1 - rng())) * Math.cos(2 * Math.PI * rng());
  const hashGauss = (s) => gauss(mulberry32(hash(s)));

  const RU = "йцукенгшщзхъфывапролджэячсмитьбю", PH = "QWERTYUIOP[]ASDFGHJKL;'ZXCVBNM,.";
  const WORDS = ("привет как дела что это было мне надо сделать сегодня потом напишу тебе код работает клавиатура " +
    "датчик глубина нажатие вечером посмотрим давай завтра хорошо конечно спасибо где сейчас просто очень много").split(" ");
  function wordKeys(words, rng) {
    let q = [];
    return () => {
      while (!q.length) {
        const w = words[Math.floor(rng() * words.length)];
        for (const ch of w) { const i = RU.indexOf(ch); if (i >= 0) q.push(PH[i]); }
        if (rng() < 0.04) q.push("Backspace", q[q.length - 1] || "Space");
        q.push("Space");
      }
      return q.shift();
    };
  }
  /* par: hold/holdSd (мс), depth/depthSd (мкм), soft (доля мягких), softDepth, flight (медиана, мс), flightSigma (лог),
   * keyH/keyP/pairF — насколько клавиши и пары отличаются друг от друга. seed — человек, run — сеанс. */
  function makeTypist(par, seed, run, words) {
    const P = Object.assign({ hold: 92, holdSd: 16, depth: 3460, depthSd: 80, soft: 0.07, softDepth: 2950,
      flight: 165, flightSigma: 0.3, keyH: 14, keyP: 60, pairF: 0.22, pause: 0.025 }, par);
    const rng = mulberry32(hash(seed + "/" + (run || 0)));
    const nextKey = wordKeys(words || WORDS, rng);
    const off = (tag, sd) => hashGauss(seed + "|" + tag) * sd;
    let tPress = 100000, prev = "Space";
    const buf = [];
    function gen() {
      const k = nextKey();
      let fl = P.flight * Math.exp(off("f" + prev + ">" + k, P.pairF) + gauss(rng) * P.flightSigma);
      if (rng() < P.pause) fl += 1300 + rng() * 2500;
      tPress += Math.max(18, fl);
      const h = Math.max(25, P.hold + off("h" + k, P.keyH) + gauss(rng) * P.holdSd);
      let p = rng() < P.soft ? P.softDepth + off("s" + k, 120) + gauss(rng) * 160
        : P.depth + off("p" + k, P.keyP) + gauss(rng) * P.depthSd;
      p = clamp(Math.round(p), 2060, 3600);
      buf.push({ k, c: 0, p, a: 2000, h: Math.round(h), t: Math.round(tPress + h) });
      prev = k;
    }
    return {
      next() { while (buf.length < 4) gen(); buf.sort((a, b) => a.t - b.t); return buf.shift(); },
      peek() { while (buf.length < 4) gen(); buf.sort((a, b) => a.t - b.t); return buf[0]; },
    };
  }

  const core = { CFG, median, robust, percentile, extract, buildProfile, scoreWindow, toScore, calibrate, enroll, judge,
    makeTypist, mulberry32 };
  if (typeof module !== "undefined" && module.exports) module.exports = core;
  if (typeof window === "undefined" || !window.keytrace) return;

  /* ================= экран ================= */
  const kt = window.keytrace;
  const { fmt, mix, rgb, colors: C } = kt;
  const STORE = kt.demo ? "keytrace.owner.demo" : "keytrace.owner";   /* демо не портит настоящий профиль */
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const keyName = (k) => (k === "Space" ? "Пробел" : k === "Backspace" ? "⌫" : kt.label(k));
  const ms = (x) => `${fmt(Math.abs(x))} мс`;
  const mm = (um) => `${fmt(Math.abs(um) / 1000, 2)} мм`;
  const plural = (n, one, few, many) => {      /* 1 нажатие, 2 нажатия, 5 нажатий */
    const a = Math.abs(Math.round(n)) % 100, b = a % 10;
    return a > 10 && a < 20 ? many : b === 1 ? one : b >= 2 && b <= 4 ? few : many;
  };

  const sec = kt.addTab("owner", "Хозяин");
  sec.innerHTML = `
  <div class="panel ow-main">
    <div class="panel-head">
      <div class="ow-title">
        <h2>Клавиатура узнаёт хозяина</h2>
        <p class="hint">Обычная клавиатура знает только, когда нажали. Эта знает ещё, насколько глубоко: кто-то бьёт
          в упор, кто-то едва касается, кто-то дольше держит пробел. Глубина, удержание и паузы между парами клавиш —
          это почерк.</p>
      </div>
      <div class="controls">
        <div class="seg ow-who" id="ow-who" hidden><button data-who="me" class="on">Печатаешь ты</button><button data-who="guest">Гость</button></div>
        <button class="btn primary" id="ow-watch" hidden>Узнавать</button>
      </div>
    </div>
    <div class="ow-note" id="ow-note" hidden></div>

    <div class="ow-enroll" id="ow-enroll">
      <div class="ow-enroll-head">
        <div>
          <div class="ow-big" id="ow-enroll-title">Сначала — запомнить тебя</div>
          <p class="hint">Нужно ${CFG.enroll} нажатий обычного набора, минуты две. Печатай где угодно — в почте, в коде,
            в чате: клавиатура сама присылает нажатия, вкладка может быть в фоне. Текст не сохраняется — только средние
            по клавишам и парам клавиш.</p>
        </div>
        <div class="actions ow-enroll-actions">
          <button class="btn ghost" id="ow-enroll-cancel" hidden>Отмена</button>
          <button class="btn primary" id="ow-enroll-btn">Запомнить меня</button>
        </div>
      </div>
      <div class="ow-progress"><div id="ow-prog"></div></div>
      <div class="ow-progress-row"><span id="ow-prog-text">0 из ${CFG.enroll}</span><span id="ow-prog-live"></span></div>
    </div>

    <div class="ow-live" id="ow-live" hidden>
      <div class="ow-gauge-box">
        <svg class="ow-gauge" viewBox="0 0 240 142" aria-hidden="true">
          <path class="ow-track" d="M 20 128 A 100 100 0 0 1 220 128"/>
          <path class="ow-arc" id="ow-arc" d="M 20 128 A 100 100 0 0 1 220 128"/>
          <line class="ow-thr" id="ow-thr" x1="0" y1="0" x2="0" y2="0"/>
          <text class="ow-thr-t" id="ow-thr-t" x="0" y="0"></text>
          <text class="ow-score" id="ow-score" x="120" y="112">—</text>
          <text class="ow-tick" x="20" y="141">0</text><text class="ow-tick" x="220" y="141">100</text>
        </svg>
        <div class="ow-verdict" id="ow-verdict">—</div>
        <div class="ow-sub" id="ow-sub"></div>
      </div>
      <div class="ow-why">
        <div class="ow-why-head">Чем отличается от профиля <span class="hint" id="ow-win"></span></div>
        <div id="ow-feats"></div>
        <div class="ow-keys" id="ow-keys"></div>
      </div>
    </div>
    <div class="kb small ow-kb" id="ow-kb"></div>
    <div class="legend" id="ow-legend"><span>как в профиле</span><span class="ramp" style="background:linear-gradient(90deg,${rgb(C.GREEN)},${rgb(mix(C.GREEN, C.RED, 0.5))},${rgb(C.RED)})"></span><span>не похоже</span><span class="ow-leg-note">клавиши из последних ${CFG.window} нажатий; наведи — цифры</span></div>
  </div>

  <div class="panel" id="ow-prof" hidden>
    <div class="panel-head">
      <h2>Профиль</h2>
      <div class="controls">
        <span class="ow-label">Если печатает чужой</span>
        <div class="seg" id="ow-alert"><button data-a="0" class="on">Только здесь</button><button data-a="1">Мигнуть красным</button></div>
        <button class="btn" id="ow-redo">Записать заново</button>
        <button class="btn ghost" id="ow-forget">Забыть</button>
      </div>
    </div>
    <div class="cards ow-cards" id="ow-cards"></div>
    <p class="hint ow-foot" id="ow-pinfo"></p>
  </div>`;

  const $ = (id) => document.getElementById(id);
  const kb = kt.buildKeyboard($("ow-kb"));

  const O = {
    profile: load(), enrolling: false, enrollEv: [], watching: false, win: [], counted: 0, strikes: 0,
    last: null, lastAlert: 0, streaming: false, who: "me", sim: null, simTimer: null, forgetArm: 0, oldFw: false,
  };

  function load() {
    try { const p = JSON.parse(localStorage.getItem(STORE) || "null"); return p && p.v === 1 && p.keys ? p : null; }
    catch (e) { return null; }
  }
  function save() {
    if (O.profile) localStorage.setItem(STORE, JSON.stringify(O.profile)); else localStorage.removeItem(STORE);
  }
  function note(html) { const el = $("ow-note"); el.hidden = !html; el.innerHTML = html || ""; }

  /* ---------- поток ---------- */
  async function want(on) {
    if (on === O.streaming) return;
    O.streaming = on;
    if (on) await kt.streamOn(); else await kt.streamOff();
  }
  kt.onState((st) => {
    if (st === true && O.streaming) kt.board.cmd("stream on");   /* клавиатуру переподключили: поток снова нужен */
    render();
  });

  function onEvent(e) {
    if (kt.softActive) { if (O.watching && !O.enrolling) renderPaused(); return; }   /* «Лёгкое касание»: манера нарочно другая */
    if (O.enrolling) {
      O.enrollEv.push(e);
      if (O.enrollEv.length >= CFG.enroll) finishEnroll(); else renderEnroll();
      return;
    }
    if (!O.watching || !O.profile) return;
    O.win.push(e);
    if (O.win.length > CFG.window + 20) O.win.splice(0, O.win.length - CFG.window - 20);
    O.counted++;
    O.last = judge(O.profile, O.win);
    if (O.counted % CFG.window === 0 && O.last.full) commitWindow(O.last);
    renderLive();
  }
  kt.onKey((e) => { if (!kt.demo) onEvent(e); });

  /* непересекающиеся окна: два «чужой» подряд — сигнал */
  function commitWindow(r) {
    O.strikes = r.me ? 0 : O.strikes + 1;
    if (O.strikes >= 2) { O.strikes = 0; alarm(); }
  }
  async function alarm() {
    O.lastAlert = Date.now();
    if (!O.profile || !O.profile.alert) return renderLive();
    sec.querySelector(".ow-main").classList.remove("ow-flash");
    void sec.offsetWidth;
    sec.querySelector(".ow-main").classList.add("ow-flash");
    if (!kt.demo && kt.board.connected) {
      const r = await kt.board.cmd("light all 120 0 0");
      if (!r.ok) { O.oldFw = true; render(); return; }
      setTimeout(() => kt.board.cmd("light off"), 1000);
    }
    renderLive();
  }

  /* ---------- демо: выдуманные «ты» и «гость» ---------- */
  const PERSONA = {
    me: [{}, "owner"],
    guest: [{ hold: 112, holdSd: 22, depth: 3250, depthSd: 140, soft: 0.28, softDepth: 2750, flight: 205, flightSigma: 0.34 }, "guest"],
  };
  let simRun = 0;
  function simWords() {
    const w = (window.WORDS && window.WORDS.ru) ? window.WORDS.ru.slice(0, 300) : null;
    return w && w.length ? w : undefined;
  }
  function simStart() {
    simStop();
    if (!kt.demo || !(O.enrolling || O.watching) || !sec.classList.contains("active")) return;
    const [par, seed] = PERSONA[O.enrolling ? "me" : O.who];
    O.sim = makeTypist(par, seed, ++simRun, simWords());
    const speed = O.enrolling ? 4 : 2.5;
    let base = null, wall = performance.now();
    O.simTimer = setInterval(() => {
      const now = performance.now();
      if (base === null) base = O.sim.peek().t;
      base += (now - wall) * speed; wall = now;
      let guard = 0;
      while (O.sim && O.sim.peek().t <= base && guard++ < 60) onEvent(O.sim.next());
    }, 60);
  }
  function simStop() { clearInterval(O.simTimer); O.simTimer = null; O.sim = null; }
  kt.onTab((v) => { if (v === "owner") { render(); simStart(); } else simStop(); });

  /* ---------- запись ---------- */
  function startEnroll() {
    if (!kt.board.connected) return note("Клавиатура не подключена — нажми вверху «Кабель», «Bluetooth» или «2.4 ГГц».");
    O.enrolling = true; O.enrollEv = [];
    stopWatch(true);
    want(true);
    render();
    simStart();
  }
  function cancelEnroll() {
    O.enrolling = false; O.enrollEv = [];
    simStop();
    if (!O.watching) want(false);
    render();
    if (O.profile) startWatch();
  }
  function finishEnroll() {
    const P = enroll(O.enrollEv);
    O.enrolling = false;
    simStop();
    if (!P) { O.enrollEv = []; render(); return; }
    P.created = new Date().toISOString();
    P.alert = O.profile ? !!O.profile.alert : false;
    O.profile = P;
    save();
    O.enrollEv = [];
    startWatch();
  }

  /* ---------- узнавание ---------- */
  function startWatch() {
    if (!O.profile) return;
    O.watching = true; O.win = []; O.counted = 0; O.strikes = 0; O.last = null;
    if (!kt.demo) localStorage.setItem(STORE + ".watch", "1");
    want(true);
    render();
    simStart();
  }
  function stopWatch(keepFlag) {
    O.watching = false;
    if (!kt.demo && !keepFlag) localStorage.removeItem(STORE + ".watch");
    simStop();
    if (!O.enrolling) want(false);
    render();
  }

  /* ---------- отрисовка ---------- */
  function render() {
    const P = O.profile, connected = kt.board && kt.board.connected;
    $("ow-who").hidden = !kt.demo || !O.watching;
    $("ow-watch").hidden = !P || O.enrolling;
    $("ow-watch").textContent = O.watching ? "Остановить" : "Узнавать";
    $("ow-watch").classList.toggle("primary", !O.watching);
    $("ow-enroll").hidden = !!P && !O.enrolling;
    $("ow-live").hidden = $("ow-kb").hidden = $("ow-legend").hidden = !P || O.enrolling;
    $("ow-prof").hidden = !P;
    $("ow-enroll-btn").hidden = O.enrolling;
    $("ow-enroll-cancel").hidden = !O.enrolling;
    $("ow-enroll-title").textContent = O.enrolling ? "Печатай как обычно…" : P ? "Записываем заново" : "Сначала — запомнить тебя";
    if (!connected) note("Клавиатура не подключена — нажми вверху «Кабель», «Bluetooth» или «2.4 ГГц».");
    else if (O.oldFw) note("Обнови прошивку: клавиатура не знает команду <code>light all</code>, поэтому мигнуть нечем. Узнавание работает.");
    else note("");
    $("ow-alert").querySelectorAll("button").forEach((b) => b.classList.toggle("on", !!(P && P.alert) === (b.dataset.a === "1")));
    renderEnroll();
    renderProfile();
    renderLive();
  }

  function renderEnroll() {
    const n = O.enrollEv.length;
    $("ow-prog").style.width = `${Math.min(100, n * 100 / CFG.enroll)}%`;
    $("ow-prog-text").textContent = O.enrolling ? `${fmt(n)} из ${fmt(CFG.enroll)} нажатий` : `0 из ${fmt(CFG.enroll)}`;
    if (O.enrolling && n >= 20 && (n % 5 === 0 || n < 25)) {
      const f = extract(O.enrollEv);
      const fl = f.filter((x) => x.f !== null).map((x) => x.f);
      $("ow-prog-live").textContent = `глубина ${mm(median(f.map((x) => x.p)))} · удержание ${ms(median(f.map((x) => x.h)))}` +
        (fl.length ? ` · пауза ${ms(median(fl))}` : "");
    } else if (!O.enrolling) $("ow-prog-live").textContent = "";
  }

  function renderProfile() {
    const P = O.profile;
    if (!P) return;
    const card = (k, v, u, s) => `<div class="card"><div class="k">${k}</div><div class="v">${v}<small>${u}</small></div><div class="s">${s}</div></div>`;
    const g = P.global;
    $("ow-cards").innerHTML =
      card("Нажатий", fmt(P.n), "", `${fmt(Object.keys(P.keys).length)} ${plural(Object.keys(P.keys).length, "клавиша", "клавиши", "клавиш")} · ${fmt(Object.keys(P.digraphs).length)} ${plural(Object.keys(P.digraphs).length, "пара", "пары", "пар")}`) +
      card("Глубина", fmt(g.p[0] / 1000, 2), " мм", `разброс ±${fmt(g.p[1] / 1000, 2)} · в упор ${fmt(P.bottom * 100)} %`) +
      card("Удержание", fmt(g.h[0]), " мс", `разброс ±${fmt(g.h[1])} мс`) +
      card("Пауза", fmt(g.f[0]), " мс", `между нажатиями, ±${fmt(g.f[1])}`) +
      card("Порог", fmt(P.threshold), "", `ниже — «кто-то другой»`) +
      card("Записан", new Date(P.created).toLocaleDateString("ru-RU"), "", new Date(P.created).toLocaleTimeString("ru-RU", { hour: "2-digit", minute: "2-digit" }));
    const cal = P.calib || {};
    $("ow-pinfo").innerHTML = `Порог подобран по тебе: каждый кусок записи проверен профилем, собранным без него
      (${fmt(cal.windows || 0)} ${plural(cal.windows || 0, "окно", "окна", "окон")}, обычно ${fmt(cal.p50 || 0)}, худшие 5 % — ниже ${fmt(cal.p5 || 0)}); порог ещё чуть ниже —
      запас на другой день. Сигнал — только после двух «чужих» окон подряд (${fmt(CFG.window * 2)} нажатий), компьютер
      никогда не блокируется. Стал печатать иначе (например, после «Лёгкого касания») — запиши профиль заново.`;
  }

  function featRow(name, part, phrase) {
    const z = part ? part.z : 0;
    const t = clamp((z - CFG.dGood) / (CFG.dBad - CFG.dGood), 0, 1);
    const w = part ? clamp(z / CFG.zClip, 0, 1) * 100 : 0;
    return `<div class="ow-feat"><div class="ow-feat-name">${name}</div>
      <div class="ow-feat-bar"><i style="width:${w}%;background:${rgb(mix(C.GREEN, C.RED, t))}"></i><b style="left:${CFG.dGood / CFG.zClip * 100}%"></b></div>
      <div class="ow-feat-text">${part ? phrase : "—"}<span>${part ? fmt(z, 1) + "σ" : ""}</span></div></div>`;
  }
  function phrase(type, p) {
    const mixed = p.z > 1.3 && Math.abs(p.bias) < 0.35 * p.z;
    if (type === "p") {
      if (mixed) return "по-разному на разных клавишах";
      if (Math.abs(p.delta) < 40) return "глубина как у тебя";
      return `жмёт ${p.delta > 0 ? "глубже" : "мельче"} на ${mm(p.delta)}`;
    }
    if (type === "h") {
      if (mixed) return "держит по-другому на разных клавишах";
      if (Math.abs(p.delta) < 6) return "держит как ты";
      return p.delta > 0 ? `держит дольше на ${ms(p.delta)}` : `отпускает быстрее на ${ms(p.delta)}`;
    }
    if (mixed) return "другой ритм на тех же парах";
    if (Math.abs(p.delta) < 10) return "темп как у тебя";
    return `${p.delta > 0 ? "медленнее" : "быстрее"} на ${ms(p.delta)}`;
  }

  function setGauge(score, thr, cls) {
    const len = Math.PI * 100;
    const arc = $("ow-arc");
    arc.style.strokeDasharray = `${score === null ? 0 : len * score / 100} ${len}`;
    arc.setAttribute("class", "ow-arc " + cls);
    $("ow-score").textContent = score === null ? "—" : String(score);
    const a = Math.PI * (1 - thr / 100), cx = 120, cy = 128;
    const pt = (r) => [cx + r * Math.cos(a), cy - r * Math.sin(a)];
    const [x1, y1] = pt(84), [x2, y2] = pt(114), [tx, ty] = pt(127);
    const l = $("ow-thr");
    l.setAttribute("x1", x1); l.setAttribute("y1", y1); l.setAttribute("x2", x2); l.setAttribute("y2", y2);
    const t = $("ow-thr-t");
    t.setAttribute("x", tx); t.setAttribute("y", ty + 4);
    t.setAttribute("text-anchor", tx < cx - 8 ? "end" : tx > cx + 8 ? "start" : "middle");
    t.textContent = `порог ${thr}`;
  }

  function renderPaused() {
    $("ow-verdict").className = "ow-verdict";
    $("ow-verdict").textContent = "пауза";
    $("ow-sub").textContent = "идёт «Лёгкое касание» — там манера нарочно другая";
  }

  function renderLive() {
    const P = O.profile;
    if (!P || O.enrolling) { paintKb(null); return; }
    const r = O.last, thr = P.threshold;
    const v = $("ow-verdict"), sub = $("ow-sub");
    if (!O.watching) {
      setGauge(null, thr, "");
      v.className = "ow-verdict"; v.textContent = "не слушаю";
      sub.textContent = "нажми «Узнавать»";
    } else if (!r || r.n < 20) {
      setGauge(null, thr, "");
      v.className = "ow-verdict"; v.textContent = "слушаю…";
      sub.textContent = `печатай — нужно ещё ${fmt(CFG.window - (r ? r.n : 0))} ${plural(CFG.window - (r ? r.n : 0), "нажатие", "нажатия", "нажатий")}`;
    } else {
      setGauge(r.score, thr, !r.full ? "pre" : r.me ? "good" : "bad");
      v.className = "ow-verdict " + (!r.full ? "" : r.me ? "good" : "bad");
      v.textContent = !r.full ? "похоже…" : r.me ? "это ты" : "кто-то другой";
      const ago = O.lastAlert ? Math.round((Date.now() - O.lastAlert) / 1000) : null;
      sub.textContent = !r.full ? `предварительно, ещё ${fmt(CFG.window - r.n)} ${plural(CFG.window - r.n, "нажатие", "нажатия", "нажатий")}`
        : ago !== null && ago < 600 ? `${P.alert ? "сигнал" : "два чужих окна подряд"} ${ago < 5 ? "только что" : `${fmt(ago)} с назад`}`
        : `по последним ${fmt(CFG.window)} нажатиям`;
    }
    const parts = r ? r.parts : {};
    const rows = [["p", "Глубина нажатия"], ["h", "Удержание"], ["f", "Пауза между клавишами"]]
      .map(([t, n]) => [t, n, parts[t]]).sort((a, b) => (b[2] ? b[2].z : 0) - (a[2] ? a[2].z : 0));
    $("ow-feats").innerHTML = rows.map(([t, n, p]) => featRow(n, p, p ? phrase(t, p) : "")).join("");
    $("ow-win").textContent = r && r.n >= 20 ? `· окно из ${fmt(r.n)} ${plural(r.n, "нажатия", "нажатий", "нажатий")}` : "";
    const top = r && r.n >= 20 && !(r.full && r.me) ? r.keys.filter((k) => k.n >= 2 && k.z > 1.2).slice(0, 4) : [];
    $("ow-keys").innerHTML = top.length ? `Сильнее всего отличаются: ${top.map((k) => `<span class="ow-kk">${esc(keyName(k.k))}</span>`).join(" ")}` : "";
    paintKb(r && r.n >= 20 ? r : null);
  }

  function paintKb(r) {
    const by = {};
    if (r) for (const k of r.keys) by[k.k] = k;
    for (const [name, el] of Object.entries(kb)) {
      const k = by[name];
      if (!k) { el.style.background = ""; el.title = ""; continue; }
      const t = clamp((k.z - CFG.dGood) / (CFG.dBad - CFG.dGood), 0, 1);
      el.style.background = rgb(mix(C.BASE, mix(C.GREEN, C.RED, t), 0.45 + 0.4 * Math.min(1, k.n / 4)));
      const pk = O.profile.keys[name];
      el.title = `${keyName(name)}: ${fmt(k.n)} ${plural(k.n, "нажатие", "нажатия", "нажатий")} в окне\nглубина ${fmt((k.p + k.dp) / 1000, 2)} мм — у тебя ${fmt(k.p / 1000, 2)}` +
        `\nудержание ${fmt(k.h + k.dh)} мс — у тебя ${fmt(k.h)}${pk ? "" : "\n(редкая клавиша: сравнение с общими средними)"}`;
    }
  }

  /* ---------- кнопки ---------- */
  $("ow-enroll-btn").onclick = startEnroll;
  $("ow-enroll-cancel").onclick = cancelEnroll;
  $("ow-watch").onclick = () => (O.watching ? stopWatch() : startWatch());
  $("ow-redo").onclick = startEnroll;
  $("ow-forget").onclick = () => {
    const b = $("ow-forget");
    if (Date.now() - O.forgetArm > 4000) {
      O.forgetArm = Date.now(); b.textContent = "Точно забыть?"; b.classList.add("ow-danger");
      setTimeout(() => { b.textContent = "Забыть"; b.classList.remove("ow-danger"); }, 4000);
      return;
    }
    O.forgetArm = 0; b.textContent = "Забыть"; b.classList.remove("ow-danger");
    stopWatch();
    O.profile = null; save();
    render();
  };
  $("ow-alert").onclick = (ev) => {
    const b = ev.target.closest("button");
    if (!b || !O.profile) return;
    O.profile.alert = b.dataset.a === "1";
    save(); render();
  };
  $("ow-who").onclick = (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    O.who = b.dataset.who;
    $("ow-who").querySelectorAll("button").forEach((x) => x.classList.toggle("on", x === b));
    O.win = []; O.counted = 0; O.strikes = 0; O.last = null;
    simStart(); renderLive();
  };

  render();
  if (O.profile && (kt.demo || localStorage.getItem(STORE + ".watch"))) startWatch();
})();
