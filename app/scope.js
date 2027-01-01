/* keytrace module "scope" — вкладка «Поле»: клавиатура слышит сеть (docs/10-typing.md).
 * 68 датчиков Холла, которые прошивка опрашивает ~17,3 тыс. раз в секунду, — это магнитометр. Провода, трансформаторы
 * и выпрямители наводят переменное поле частоты сети (в России 50 Гц) и её гармоник.
 * (а) Спектр: `scope NAME|sum 2000 2` -> строки `S <seq> <rate> v1..v50` (onLine), затем `ok`; окно Ханна,
 *     БПФ radix-2 (дополнение нулями до степени двойки), амплитуда 2|X|/Σw в отсчётах АЦП, 0..min(1000, rate/2) Гц.
 * (б) Карта 50 Гц: `hum` -> {"fs","n","keys":[[name, amp50·100, amp100·100], ...]} (Гёрцель в прошивке).
 * Ядро (fft, spectrum, findPeak, parseS, assemble, parseHum) — чистые функции; в Node — module.exports. */
(function () {
  "use strict";

  /* ================= ядро ================= */
  function nextPow2(n) { let m = 1; while (m < n) m <<= 1; return m; }

  /* БПФ на месте, radix-2, n — степень двойки */
  function fft(re, im) {
    const n = re.length;
    if (n & (n - 1)) throw new Error("fft: length must be a power of two");
    for (let i = 1, j = 0; i < n; i++) {
      let bit = n >> 1;
      for (; j & bit; bit >>= 1) j ^= bit;
      j ^= bit;
      if (i < j) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (let len = 2; len <= n; len <<= 1) {
      const a = -2 * Math.PI / len, wr = Math.cos(a), wi = Math.sin(a), half = len >> 1;
      for (let i = 0; i < n; i += len) {
        let cr = 1, ci = 0;
        for (let k = 0; k < half; k++) {
          const p = i + k, q = p + half;
          const xr = re[q] * cr - im[q] * ci, xi = re[q] * ci + im[q] * cr;
          re[q] = re[p] - xr; im[q] = im[p] - xi;
          re[p] += xr; im[p] += xi;
          const t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
        }
      }
    }
  }

  /* отсчёты -> амплитудный спектр: среднее убрано, окно Ханна, амплитуда синуса в тех же единицах */
  function spectrum(samples, rate) {
    const n = samples.length;
    if (n < 8) return null;
    let mean = 0;
    for (let i = 0; i < n; i++) mean += samples[i];
    mean /= n;
    const N = nextPow2(n), re = new Float64Array(N), im = new Float64Array(N);
    let sw = 0;
    for (let i = 0; i < n; i++) {
      const w = 0.5 - 0.5 * Math.cos(2 * Math.PI * i / n);
      re[i] = (samples[i] - mean) * w;
      sw += w;
    }
    fft(re, im);
    const amps = new Float64Array(N / 2 + 1);
    for (let k = 0; k <= N / 2; k++) amps[k] = (k === 0 || k === N / 2 ? 1 : 2) * Math.hypot(re[k], im[k]) / sw;
    return { rate, n, N, df: rate / N, amps };
  }

  /* самый высокий пик в полосе, частота уточнена параболой по логарифму амплитуды */
  function findPeak(s, fmin, fmax) {
    const k0 = Math.max(1, Math.ceil(fmin / s.df)), k1 = Math.min(s.amps.length - 2, Math.floor(fmax / s.df));
    let best = k0;
    for (let k = k0; k <= k1; k++) if (s.amps[k] > s.amps[best]) best = k;
    const a = Math.log(s.amps[best - 1] + 1e-12), b = Math.log(s.amps[best] + 1e-12), c = Math.log(s.amps[best + 1] + 1e-12);
    const den = a - 2 * b + c, d = den < 0 ? Math.max(-0.5, Math.min(0.5, 0.5 * (a - c) / den)) : 0;
    return { k: best, f: (best + d) * s.df, amp: Math.exp(b - 0.25 * (a - c) * d) };
  }
  /* амплитуда синуса около f: пик в ±hw Гц (сеть гуляет на десятые доли герца), уточнённый так же, как findPeak */
  function ampAt(s, f, hw = 1) { return findPeak(s, Math.max(s.df, f - hw), f + hw).amp; }
  /* шум: медиана амплитуд в полосе без гармоник 50 Гц */
  function noiseFloor(s, fmin, fmax) {
    const v = [];
    for (let k = Math.ceil(fmin / s.df); k <= Math.min(s.amps.length - 1, fmax / s.df); k++) {
      const f = k * s.df, h = f % 50;
      if (h > 3 && h < 47) v.push(s.amps[k]);
    }
    v.sort((a, b) => a - b);
    return v.length ? v[v.length >> 1] : 0;
  }

  function parseS(line) {
    const p = line.trim().split(/\s+/);
    if (p[0] !== "S" || p.length < 4) return null;
    const seq = +p[1], rate = +p[2], v = p.slice(3).map(Number);
    if (!Number.isInteger(seq) || !(rate > 0) || v.some((x) => !isFinite(x))) return null;
    return { seq, rate, v };
  }
  /* строки -> самый длинный непрерывный кусок по seq (потерянная строка ломает равномерность отсчётов) */
  function assemble(rows) {
    const by = new Map();
    for (const r of rows) if (r) by.set(r.seq, r);
    const seqs = [...by.keys()].sort((a, b) => a - b);
    if (!seqs.length) return null;
    let bestLo = 0, bestLen = 0;
    for (let i = 0; i < seqs.length;) {
      let j = i, len = by.get(seqs[i]).v.length;
      while (j + 1 < seqs.length && seqs[j + 1] === seqs[j] + 1) { j++; len += by.get(seqs[j]).v.length; }
      if (len > bestLen) { bestLen = len; bestLo = i; }
      i = j + 1;
    }
    const samples = [];
    let i = bestLo;
    do { samples.push(...by.get(seqs[i]).v); i++; } while (i < seqs.length && seqs[i] === seqs[i - 1] + 1);
    const lost = seqs[seqs.length - 1] - seqs[0] + 1 - seqs.length;
    return { rate: by.get(seqs[bestLo]).rate, samples, lost, lines: seqs.length };
  }
  function parseHum(lines) {
    for (const l of lines || []) {
      if (!l.startsWith("{")) continue;
      try {
        const j = JSON.parse(l);
        if (Array.isArray(j.keys) && j.keys.length) return j;
      } catch (e) { /* дальше */ }
    }
    return null;
  }

  const core = { nextPow2, fft, spectrum, findPeak, ampAt, noiseFloor, parseS, assemble, parseHum };
  if (typeof module !== "undefined" && module.exports) module.exports = core;
  if (typeof window === "undefined" || !window.keytrace) return;

  /* ================= экран ================= */
  const kt = window.keytrace;
  const { fmt, mix, rgb, colors: C } = kt;
  const RATE = 2000, SECS = 2, FMAX = 1000, MARKS = [50, 100, 150, 200];
  const NAMES = { Space: "Пробел", Backspace: "⌫ Backspace", LShift: "Shift левый", RShift: "Shift правый", LCtrl: "Ctrl левый",
    RCtrl: "Ctrl правый", LAlt: "Alt левый", RAlt: "Alt правый", LGui: "⌘ Cmd / Win", CapsLock: "Caps Lock" };
  const keyName = (k) => NAMES[k] || kt.label(k);
  const css = (v, d) => (getComputedStyle(document.documentElement).getPropertyValue(v).trim() || d);
  const sleep = (t) => new Promise((r) => setTimeout(r, t));
  const amp = (x) => fmt(x, x < 10 ? 2 : x < 100 ? 1 : 0);
  const plural = (n, one, few, many) => {      /* 1 нажатие, 2 нажатия, 5 нажатий */
    const a = Math.abs(Math.round(n)) % 100, b = a % 10;
    return a > 10 && a < 20 ? many : b === 1 ? one : b >= 2 && b <= 4 ? few : many;
  };

  const sec = kt.addTab("scope", "Поле");
  const opts = [`<option value="sum">все 68 датчиков (сумма)</option>`];
  for (const row of kt.ROWS) {
    opts.push(`<optgroup label="${row.slice(0, 3).map((k) => k[2] || k[0]).join(" ")} …">`);
    for (const [name] of row) opts.push(`<option value="${name.replace(/"/g, "&quot;")}">${keyName(name).replace(/</g, "&lt;")}</option>`);
    opts.push("</optgroup>");
  }
  sec.innerHTML = `
  <div class="panel sc-panel" id="sc-spec-panel">
    <div class="panel-head">
      <div class="sc-title">
        <h2>Клавиатура слышит сеть</h2>
        <p class="hint">68 датчиков Холла меряют магнитное поле 17 тысяч раз в секунду — это магнитометр. Провода,
          трансформаторы и блоки питания под напряжением наводят переменное поле частоты сети — в России 50 Гц.
          Поднеси к клавиатуре зарядку телефона, блок питания ноутбука или настольную лампу и сними спектр.</p>
      </div>
      <div class="controls">
        <label class="sc-src"><span>Датчик</span><select id="sc-src">${opts.join("")}</select></label>
        <div class="seg" id="sc-scale"><button data-s="lin" class="on">Линейно</button><button data-s="db">дБ</button></div>
        <button class="btn" id="sc-loop">Непрерывно</button>
        <button class="btn primary" id="sc-go">Снять спектр</button>
      </div>
    </div>
    <div class="sc-demo" id="sc-demo" hidden><span>Демо — где лежит зарядка:</span>
      <div class="seg" id="sc-charger"><button data-c="none">нигде</button><button data-c="esc">у Esc</button><button data-c="space">у пробела</button><button data-c="right" class="on">справа, у Enter</button></div>
    </div>
    <div class="sc-note" id="sc-note" hidden></div>
    <div class="sc-plot"><canvas id="sc-canvas"></canvas><div class="sc-progress" id="sc-progress"><div></div></div></div>
    <div class="sc-row">
      <div class="cards sc-cards" id="sc-cards"></div>
      <div class="sc-wave"><div class="sc-wave-head">Сигнал, первые 0,2 с <span id="sc-wave-info"></span></div><canvas id="sc-wave"></canvas></div>
    </div>
    <p class="hint sc-foot" id="sc-foot"></p>
  </div>

  <div class="panel sc-panel">
    <div class="panel-head">
      <div class="sc-title">
        <h2>Карта 50 Гц</h2>
        <p class="hint">Каждый датчик секунду слушает поле, прошивка считает амплитуду на 50 и 100 Гц (алгоритм Гёрцеля).
          Ярче — туда сильнее достаёт поле. 100 Гц дают выпрямители в блоках питания и мерцающие лампы.
          Нажми на клавишу — снимем её спектр.</p>
      </div>
      <div class="controls">
        <div class="seg" id="sc-hz"><button data-hz="50" class="on">50 Гц</button><button data-hz="100">100 Гц</button></div>
        <button class="btn" id="sc-hum-loop">Следить</button>
        <button class="btn primary" id="sc-hum">Снять карту</button>
      </div>
    </div>
    <div class="sc-note" id="sc-hum-note" hidden></div>
    <div class="kb sc-kb" id="sc-kb"></div>
    <div class="legend" id="sc-legend"></div>
    <p class="sc-sum" id="sc-hum-sum"></p>
  </div>`;

  const $ = (id) => document.getElementById(id);
  const kb = kt.buildKeyboard($("sc-kb"));
  const SC = {
    src: "sum", scale: "lin", busy: false, loop: false, rows: [], listening: false, lastLine: 0, expect: 0,
    spec: null, wave: null, info: null, peak: null, hover: null,
    hum: null, hz: 50, humBusy: false, humLoop: false, charger: "right",
  };

  function note(id, html) { const el = $(id); el.hidden = !html; el.innerHTML = html || ""; }
  const active = () => sec.classList.contains("active");

  /* прошивка ответила error: старая (нет команды) или новая, но не в режиме производительности? */
  async function whyFailed() {
    const r = await kt.board.cmd("scope stop");
    return r.ok ? "Осциллограф работает только в режиме производительности: по кабелю или после команды <code>power perf</code>."
      : "Обнови прошивку: клавиатура не знает команды <code>scope</code> и <code>hum</code>.";
  }

  /* ---------- спектр ---------- */
  kt.onLine((line) => {
    if (!SC.listening || !line.startsWith("S ")) return;
    const r = parseS(line);
    if (!r) return;
    SC.rows.push(r);
    SC.lastLine = performance.now();
    progress(SC.rows.length / SC.expect);
  });
  function progress(x) {
    const el = $("sc-progress");
    el.classList.toggle("on", x > 0 && x < 1);
    el.firstElementChild.style.width = `${Math.min(100, x * 100)}%`;
  }

  async function capture() {
    if (SC.busy) return false;
    if (!kt.board || !kt.board.connected) { note("sc-note", "Клавиатура не подключена — нажми «Кабель» вверху."); return false; }
    if (!kt.demo && kt.board.air) { /* the scope sends ~30 KB/s, Bluetooth carries ~2 KB/s, the dongle ~5 */
      note("sc-note", "Спектр — только по кабелю: осциллограф шлёт ~30 КБ/с, по Bluetooth проходит ~2 КБ/с, через свисток ~5. Карта 50 Гц ниже работает и так (если клавиатура на кабеле — в режиме производительности).");
      return false;
    }
    SC.busy = true; SC.rows = []; SC.listening = true; SC.expect = Math.ceil(RATE * SECS / 50); SC.lastLine = 0;
    $("sc-go").disabled = true;
    $("sc-go").textContent = "Слушаю…";
    progress(0.001);
    let ok = true, err = "";
    const src = SC.src;
    try {
      const r = kt.demo ? await demoScope(src) : await kt.board.cmd(`scope ${src} ${RATE} ${SECS}`);
      /* ответ мог не уложиться в тайм-аут приложения: ждём, пока строки не перестанут идти */
      const t0 = performance.now();
      while (SC.rows.length < SC.expect && (performance.now() - Math.max(t0, SC.lastLine)) < 350) await sleep(50);
      if (!SC.rows.length) { ok = false; err = r.ok ? "Клавиатура не прислала ни одной строки <code>S</code> — обнови прошивку." : await whyFailed(); }
    } finally {
      SC.listening = false;
      SC.busy = false;
      $("sc-go").disabled = false;
      $("sc-go").textContent = "Снять спектр";
      progress(0);
    }
    if (!ok) { note("sc-note", err); return false; }
    const a = assemble(SC.rows);
    if (!a || a.samples.length < 256) { note("sc-note", "Слишком мало отсчётов — попробуй ещё раз."); return false; }
    SC.spec = spectrum(a.samples, a.rate);
    SC.wave = { samples: a.samples.slice(0, Math.round(a.rate * 0.2)), rate: a.rate };
    SC.info = { src, rate: a.rate, n: a.samples.length, lost: a.lost, lines: a.lines };
    const fmax = Math.min(FMAX, a.rate / 2);
    SC.peak = findPeak(SC.spec, 5, fmax - SC.spec.df);
    note("sc-note", a.lost ? `Потеряно строк: ${fmt(a.lost)} — спектр по самому длинному непрерывному куску.` : "");
    drawAll();
    return true;
  }

  async function runLoop() {
    while (SC.loop && active()) {
      const ok = await capture();
      if (!ok) break;
      await sleep(120);
    }
    SC.loop = false;
    $("sc-loop").classList.remove("on");
  }

  function readouts() {
    const s = SC.spec, i = SC.info;
    const card = (k, v, u, sub) => `<div class="card"><div class="k">${k}</div><div class="v">${v}<small>${u}</small></div><div class="s">${sub}</div></div>`;
    if (!s) {
      $("sc-cards").innerHTML = card("Пик", "—", "", "сними спектр") + card("50 Гц", "—", "", "сеть") + card("100 Гц", "—", "", "выпрямитель, лампы") + card("Шум", "—", "", "без гармоник сети");
      $("sc-foot").textContent = "";
      return;
    }
    const fmax = Math.min(FMAX, s.rate / 2);
    const a50 = ampAt(s, 50), a100 = ampAt(s, 100), nf = noiseFloor(s, 20, fmax - 5), pk = SC.peak;
    const snr = (x) => (nf > 0 ? x / nf : 0);
    const near = MARKS.concat([250, 300, 350]).find((m) => Math.abs(pk.f - m) < 1.5);
    $("sc-cards").innerHTML =
      card("Пик", fmt(pk.f, 1), " Гц", `${amp(pk.amp)} отсч.${near ? ` · ${near / 50 === 1 ? "сеть" : `${near / 50}-я гармоника`}` : ""}`) +
      card("50 Гц", amp(a50), " отсч.", `выше шума в ${fmt(snr(a50))} ${plural(snr(a50), "раз", "раза", "раз")}`) +
      card("100 Гц", amp(a100), " отсч.", a100 > a50 ? "сильнее 50 Гц — выпрямитель или лампа" : `выше шума в ${fmt(snr(a100))} ${plural(snr(a100), "раз", "раза", "раз")}`) +
      card("Шум", amp(nf), " отсч.", "медиана без гармоник сети");
    const srcName = i.src === "sum" ? "сумма 68 датчиков" : `клавиша ${keyName(i.src)}`;
    $("sc-foot").textContent = `${srcName} · ${fmt(i.n)} ${plural(i.n, "отсчёт", "отсчёта", "отсчётов")} за ${fmt(i.n / i.rate, 2)} с при ${fmt(i.rate)} Гц · ` +
      `разрешение ${fmt(s.df, 2)} Гц · окно Ханна, БПФ на ${fmt(s.N)} точек; амплитуда пика уточнена по соседним бинам` +
      `${kt.demo ? " · демо-сигнал" : ""}`;
  }

  /* ---------- рисование ---------- */
  function sizeCanvas(cv, h) {
    const dpr = window.devicePixelRatio || 1, w = cv.clientWidth;
    if (!w) return null;
    cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr);
    const g = cv.getContext("2d");
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    return { g, w, h };
  }
  function niceCeil(x) {
    if (!(x > 0)) return 1;
    const e = Math.pow(10, Math.floor(Math.log10(x))), m = x / e;
    return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 2.5 ? 2.5 : m <= 5 ? 5 : 10) * e;
  }
  const FONT = '11px -apple-system, BlinkMacSystemFont, "SF Pro Text", "Inter", system-ui, sans-serif';

  function drawSpectrum() {
    const c = sizeCanvas($("sc-canvas"), 300);
    if (!c) return;
    const { g, w, h } = c, s = SC.spec;
    const L = 52, R = 14, T = 26, B = 26, pw = w - L - R, ph = h - T - B;
    const muted = css("--muted", "#8b95a5"), line = css("--line", "#262c37"), text = css("--text", "#e8ecf2");
    const accent = css("--accent", "#4f8cff"), surface = css("--panel", "#161a21");
    const fmax = s ? Math.min(FMAX, s.rate / 2) : FMAX;
    const X = (f) => L + pw * f / fmax;
    g.font = FONT;
    /* ось Y */
    let Y, ticks, tickLabel;
    if (s) {
      const k0 = Math.ceil(3 / s.df), k1 = Math.floor(fmax / s.df);
      let mx = 0;
      for (let k = k0; k <= k1; k++) mx = Math.max(mx, s.amps[k]);
      if (SC.scale === "lin") {
        const top = niceCeil(mx * 1.12);
        Y = (a) => T + ph * (1 - Math.min(1, a / top));
        ticks = [0, 0.25, 0.5, 0.75, 1].map((q) => q * top);
        const dg = top >= 40 ? 0 : top >= 4 ? 1 : 2;
        tickLabel = (v) => fmt(v, v ? dg : 0);
      } else {
        const db = (a) => 20 * Math.log10(Math.max(a, 1e-6));
        const nf = noiseFloor(s, 20, fmax - 5);
        const lo = Math.floor((db(nf) - 12) / 10) * 10, hi = Math.ceil((db(mx) + 4) / 10) * 10;
        Y = (a) => T + ph * (1 - Math.max(0, Math.min(1, (db(a) - lo) / (hi - lo))));
        ticks = [];
        for (let d = lo; d <= hi; d += hi - lo > 60 ? 20 : 10) ticks.push(Math.pow(10, d / 20));
        tickLabel = (v) => `${fmt(20 * Math.log10(v))} дБ`;
      }
    } else { Y = (a) => T + ph * (1 - a); ticks = [0, 0.25, 0.5, 0.75, 1]; tickLabel = () => ""; }
    /* сетка */
    g.strokeStyle = line; g.lineWidth = 1; g.fillStyle = muted; g.textAlign = "right"; g.textBaseline = "middle";
    for (const v of ticks) {
      const y = Math.round(Y(v)) + 0.5;
      g.beginPath(); g.moveTo(L, y); g.lineTo(L + pw, y); g.stroke();
      if (s) g.fillText(tickLabel(v), L - 8, y);
    }
    g.textAlign = "center"; g.textBaseline = "top";
    for (let f = 0; f <= fmax + 1e-6; f += 100) g.fillText(f + 100 > fmax && f > 0 ? `${fmt(f)} Гц` : fmt(f), Math.min(X(f), w - 24), T + ph + 8);
    /* опорные линии сети */
    g.setLineDash([6, 4]); g.lineWidth = 1.5; g.strokeStyle = "rgba(139,149,165,0.55)"; g.textBaseline = "bottom";
    for (const m of MARKS) {
      const x = Math.round(X(m)) + 0.5;
      g.beginPath(); g.moveTo(x, T); g.lineTo(x, T + ph); g.stroke();
      g.fillText(m === 50 ? "50 Гц" : fmt(m), x, T - 6);
    }
    g.setLineDash([]);
    if (!s) {
      g.fillStyle = muted; g.textAlign = "center"; g.textBaseline = "middle"; g.font = '14px -apple-system, system-ui, sans-serif';
      g.fillText(SC.busy ? "слушаю поле…" : "Нажми «Снять спектр»", L + pw / 2, T + ph / 2);
      return;
    }
    /* огибающая по пикселям: максимум бинов, попавших в столбец, — узкие пики не теряются */
    const k1 = Math.floor(fmax / s.df), cols = Math.max(2, Math.round(pw)), env = new Float64Array(cols + 1);
    for (let k = 1; k <= k1; k++) { const i = Math.round((k * s.df / fmax) * cols); if (s.amps[k] > env[i]) env[i] = s.amps[k]; }
    for (let i = 1; i <= cols; i++) if (!env[i]) env[i] = env[i - 1];
    g.beginPath();
    for (let i = 0; i <= cols; i++) { const x = L + i * pw / cols, y = Y(env[i]); i ? g.lineTo(x, y) : g.moveTo(x, y); }
    g.lineTo(L + pw, T + ph); g.lineTo(L, T + ph); g.closePath();
    g.fillStyle = "rgba(79,140,255,0.12)"; g.fill();
    g.beginPath();
    for (let i = 0; i <= cols; i++) { const x = L + i * pw / cols, y = Y(env[i]); i ? g.lineTo(x, y) : g.moveTo(x, y); }
    g.strokeStyle = accent; g.lineWidth = 1.6; g.lineJoin = "round"; g.stroke();
    /* пик */
    const pk = SC.peak, px = X(pk.f), py = Y(s.amps[pk.k]);   /* точка — на линии, подпись — уточнённая амплитуда */
    g.beginPath(); g.arc(px, py, 6, 0, 2 * Math.PI); g.fillStyle = surface; g.fill();
    g.beginPath(); g.arc(px, py, 4, 0, 2 * Math.PI); g.fillStyle = accent; g.fill();
    g.font = '600 12.5px -apple-system, BlinkMacSystemFont, "SF Pro Text", system-ui, sans-serif';
    const lbl = `${fmt(pk.f, 1)} Гц · ${amp(pk.amp)}`;
    const tw = g.measureText(lbl).width, right = px + 12 + tw < L + pw;
    g.fillStyle = text; g.textAlign = right ? "left" : "right"; g.textBaseline = "middle";
    g.fillText(lbl, right ? px + 12 : px - 12, Math.max(T + 8, py));
    /* наведение */
    if (SC.hover !== null) {
      const f = Math.max(0, Math.min(fmax, (SC.hover - L) / pw * fmax));
      const k = Math.round(f / s.df), a = s.amps[k] || 0, x = Math.round(X(k * s.df)) + 0.5;
      g.strokeStyle = "rgba(232,236,242,0.35)"; g.lineWidth = 1;
      g.beginPath(); g.moveTo(x, T); g.lineTo(x, T + ph); g.stroke();
      g.beginPath(); g.arc(x, Y(a), 3.5, 0, 2 * Math.PI); g.fillStyle = text; g.fill();
      g.font = FONT;
      const t = `${fmt(k * s.df, 1)} Гц · ${amp(a)} отсч.`, bw = g.measureText(t).width + 16;
      const bx = Math.min(Math.max(L, x + 10), L + pw - bw);
      g.fillStyle = "rgba(14,16,20,0.92)"; g.strokeStyle = line;
      g.beginPath(); g.roundRect ? g.roundRect(bx, T + 4, bw, 24, 6) : g.rect(bx, T + 4, bw, 24); g.fill(); g.stroke();
      g.fillStyle = text; g.textAlign = "left"; g.textBaseline = "middle"; g.fillText(t, bx + 8, T + 16);
    }
  }

  function drawWave() {
    const c = sizeCanvas($("sc-wave"), 96);
    if (!c) return;
    const { g, w, h } = c, wv = SC.wave;
    const line = css("--line", "#262c37"), muted = css("--muted", "#8b95a5"), accent = css("--accent", "#4f8cff");
    g.strokeStyle = line; g.lineWidth = 1;
    g.beginPath(); g.moveTo(0, h / 2 + 0.5); g.lineTo(w, h / 2 + 0.5); g.stroke();
    if (!wv || !wv.samples.length) { $("sc-wave-info").textContent = ""; return; }
    const v = wv.samples, n = v.length;
    let mean = 0; for (const x of v) mean += x; mean /= n;
    let mx = 1e-9; for (const x of v) mx = Math.max(mx, Math.abs(x - mean));
    g.beginPath();
    for (let i = 0; i < n; i++) { const x = i * w / (n - 1), y = h / 2 - (v[i] - mean) / mx * (h / 2 - 6); i ? g.lineTo(x, y) : g.moveTo(x, y); }
    g.strokeStyle = accent; g.lineWidth = 1.4; g.stroke();
    g.fillStyle = muted; g.font = FONT; g.textBaseline = "top"; g.textAlign = "left";
    g.fillText(`±${amp(mx)}`, 4, 2);
    $("sc-wave-info").textContent = `· размах ±${amp(mx)} отсч. от среднего ${fmt(mean)}`;
  }
  function drawAll() { readouts(); drawSpectrum(); drawWave(); }

  /* ---------- карта 50 Гц ---------- */
  async function captureHum() {
    if (SC.humBusy) return false;
    if (!kt.board || !kt.board.connected) { note("sc-hum-note", "Клавиатура не подключена — нажми вверху «Кабель», «Bluetooth» или «2.4 ГГц»."); return false; }
    SC.humBusy = true;
    $("sc-hum").disabled = true; $("sc-hum").textContent = "Слушаю…";
    let j = null, err = "";
    try {
      const r = kt.demo ? await demoHum() : await kt.board.cmd("hum");
      j = parseHum(r.lines);
      if (!j) err = r.ok ? "Клавиатура не прислала результат — обнови прошивку." : await whyFailed();
    } finally {
      SC.humBusy = false;
      $("sc-hum").disabled = false; $("sc-hum").textContent = "Снять карту";
    }
    if (!j) { note("sc-hum-note", err); return false; }
    note("sc-hum-note", "");
    SC.hum = { fs: j.fs, n: j.n, at: Date.now(), keys: {} };
    for (const [name, a50, a100] of j.keys) SC.hum.keys[name] = [a50 / 100, a100 / 100];
    paintHum();
    return true;
  }
  async function humLoop() {
    while (SC.humLoop && active()) {
      const ok = await captureHum();
      if (!ok) break;
      await sleep(400);
    }
    SC.humLoop = false;
    $("sc-hum-loop").classList.remove("on");
  }
  function paintHum() {
    const d = SC.hum, i = SC.hz === 50 ? 0 : 1;
    const ORANGE = C.ORANGE;
    if (!d) {
      for (const el of Object.values(kb)) { el.style.background = ""; el.querySelector(".num").textContent = ""; }
      $("sc-legend").innerHTML = "";
      $("sc-hum-sum").textContent = "";
      return;
    }
    const vals = Object.entries(d.keys).map(([k, v]) => [k, v[i]]);
    const mx = Math.max(1e-6, ...vals.map((x) => x[1])), mn = Math.min(...vals.map((x) => x[1]));
    for (const [name, el] of Object.entries(kb)) {
      const v = d.keys[name];
      if (!v) { el.style.background = ""; el.querySelector(".num").textContent = ""; el.title = ""; continue; }
      const t = Math.sqrt(Math.max(0, (v[i] - mn) / Math.max(1e-6, mx - mn)));
      el.style.background = rgb(mix(C.BASE, ORANGE, 0.08 + 0.92 * t));
      el.querySelector(".num").textContent = amp(v[i]);
      el.title = `${keyName(name)}: 50 Гц — ${amp(v[0])}, 100 Гц — ${amp(v[1])} отсч.\nнажми — снять спектр этой клавиши`;
    }
    $("sc-legend").innerHTML = `<span>${amp(mn)}</span><span class="ramp" style="background:linear-gradient(90deg,${rgb(mix(C.BASE, ORANGE, 0.08))},${rgb(mix(C.BASE, ORANGE, 0.5))},${rgb(ORANGE)})"></span>` +
      `<span>${amp(mx)} отсч. АЦП на ${SC.hz} Гц</span><span class="sc-leg-note">замер ${new Date(d.at).toLocaleTimeString("ru-RU")} · ${fmt(d.n)} ${plural(d.n, "кадр", "кадра", "кадров")} при ${fmt(d.fs)} Гц</span>`;
    const top = [...vals].sort((a, b) => b[1] - a[1]).slice(0, 3), low = [...vals].sort((a, b) => a[1] - b[1])[0];
    const ratio = low[1] > 0 ? top[0][1] / low[1] : 0;
    const s50 = Object.values(d.keys).reduce((s, v) => s + v[0], 0), s100 = Object.values(d.keys).reduce((s, v) => s + v[1], 0);
    $("sc-hum-sum").innerHTML = `Сильнее всего: ${top.map(([k, v]) => `<b>${keyName(k).replace(/</g, "&lt;")}</b> ${amp(v)}`).join(", ")}` +
      `${ratio >= 3 ? ` — в ${fmt(ratio)} ${plural(ratio, "раз", "раза", "раз")} сильнее, чем у <b>${keyName(low[0]).replace(/</g, "&lt;")}</b>: источник с той стороны` : " — поле почти ровное, источник далеко"}.` +
      ` ${s100 > s50 ? "100 Гц сильнее 50 — похоже на выпрямитель (блок питания) или мерцающую лампу." : ""}`;
  }

  /* ---------- демо: виртуальная зарядка рядом с клавиатурой ---------- */
  const POS = {};
  kt.ROWS.forEach((row, y) => { let x = 0; for (const [name, wu] of row) { POS[name] = [x + wu / 2, y]; x += wu; } });
  const CHARGER = { none: null, esc: [-0.6, -0.3], space: [7.5, 5.1], right: [16.4, 2.2] };
  function field(name) {
    const at = CHARGER[SC.charger], p = POS[name] || [8, 2];
    const near = at ? 24 / (1 + ((p[0] - at[0]) ** 2 + ((p[1] - at[1]) * 1.1) ** 2) / 5) : 0;
    return [0.32 + near, 0.1 + 0.42 * near, 0.05 + 0.2 * near, 0.03 + 0.09 * near];   /* 50, 100, 150, 200 Гц */
  }
  function gaussR() { return Math.sqrt(-2 * Math.log(1 - Math.random())) * Math.cos(2 * Math.PI * Math.random()); }
  async function demoScope(src) {
    const fs = 17300, div = Math.round(fs / RATE), rate = Math.round(fs / div), n = rate * SECS;
    const names = src === "sum" ? Object.keys(POS) : [src];
    const h = [0, 0, 0, 0];
    for (const k of names) field(k).forEach((a, i) => { h[i] += a; });
    const f0 = 49.97 + Math.random() * 0.06, ph = [0, 1, 2, 3].map(() => Math.random() * 6.283);
    const base = 1860 * names.length, sd = 1.7 * Math.sqrt(names.length);
    const lines = [];
    let seq = 0, row = [];
    for (let i = 0; i < n; i++) {
      const t = i / rate;
      let v = base + 2.2 * Math.sin(2 * Math.PI * 0.4 * t) + sd * gaussR();
      for (let q = 0; q < 4; q++) v += h[q] * Math.sin(2 * Math.PI * f0 * (q + 1) * t + ph[q]);
      row.push(Math.round(v));
      if (row.length === 50 || i === n - 1) { lines.push(`S ${seq++} ${rate} ${row.join(" ")}`); row = []; }
    }
    for (let i = 0; i < lines.length; i += 8) {               /* как настоящая: строки приходят по ходу замера */
      for (const l of lines.slice(i, i + 8)) for (const f of kt.lineListeners) f(l);
      await sleep(70);
    }
    return { ok: true, lines: [] };
  }
  async function demoHum() {
    await sleep(900);
    const keys = Object.keys(POS).map((k) => {
      const f = field(k);
      return [k, Math.round(Math.max(0, f[0] + 0.12 * gaussR()) * 100), Math.round(Math.max(0, f[1] + 0.06 * gaussR()) * 100)];
    });
    return { ok: true, lines: [JSON.stringify({ fs: 17300, n: 17300, keys })] };
  }

  /* ---------- управление ---------- */
  $("sc-src").onchange = (e) => { SC.src = e.target.value; };
  $("sc-go").onclick = () => capture();
  $("sc-loop").onclick = () => {
    SC.loop = !SC.loop;
    $("sc-loop").classList.toggle("on", SC.loop);
    if (SC.loop) runLoop();
  };
  $("sc-scale").onclick = (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    SC.scale = b.dataset.s;
    $("sc-scale").querySelectorAll("button").forEach((x) => x.classList.toggle("on", x === b));
    drawSpectrum();
  };
  $("sc-hz").onclick = (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    SC.hz = +b.dataset.hz;
    $("sc-hz").querySelectorAll("button").forEach((x) => x.classList.toggle("on", x === b));
    paintHum();
  };
  $("sc-hum").onclick = () => captureHum();
  $("sc-hum-loop").onclick = () => {
    SC.humLoop = !SC.humLoop;
    $("sc-hum-loop").classList.toggle("on", SC.humLoop);
    if (SC.humLoop) humLoop();
  };
  $("sc-charger").onclick = (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    SC.charger = b.dataset.c;
    $("sc-charger").querySelectorAll("button").forEach((x) => x.classList.toggle("on", x === b));
  };
  for (const [name, el] of Object.entries(kb)) {
    el.classList.add("sc-pick");
    el.onclick = () => {
      SC.src = name; $("sc-src").value = name;
      if (!SC.loop) capture();
    };
  }
  const cv = $("sc-canvas");
  cv.addEventListener("mousemove", (e) => { SC.hover = e.offsetX; if (SC.spec) drawSpectrum(); });
  cv.addEventListener("mouseleave", () => { SC.hover = null; if (SC.spec) drawSpectrum(); });
  window.addEventListener("resize", () => { if (active()) drawAll(); });
  kt.onTab((v) => {
    if (v === "scope") requestAnimationFrame(drawAll);
    else { SC.loop = false; SC.humLoop = false; $("sc-loop").classList.remove("on"); $("sc-hum-loop").classList.remove("on"); }
  });
  kt.onState(() => { if (!kt.board.connected) { SC.loop = false; SC.humLoop = false; } });
  $("sc-demo").hidden = !kt.demo;
  readouts();
  paintHum();
})();
