/* keytrace module "tester" — вкладка «Тест» (docs/15-advanced-keys.md, docs/07-analog.md).
 * Калибровка: `cal start` / `cal stop` / `cal json` -> {"running":1,"keys":[[name,source,span_q16,seen_q16,um],…]},
 *   `cal apply` -> "N keys calibrated" + "ok saved", `cal clear` -> "ok saved".
 * Тест клавиш: K-события (`stream on` через keytrace.streamOn) и `live A,B,C,D 60|20` -> `L <name> <um> <held> <sent>`.
 * SOCD: `cfg json` (биты game: 1 игровой режим, 2 нейтраль, 4 выкл, 8 глубже; нет битов — последняя), `game on`,
 *   `game socd last|deep|neutral|off`, `live A,D 60|20`. Демо (?demo) изображает всё само, в клавиатуру не ходит.
 * Чистые функции — в C: Node-тест берёт их через require (module.exports), браузер — как keytrace.tester. */
(function () {
  "use strict";

  /* ======================= чистые функции: без DOM, без клавиатуры ======================= */
  const C = (function () {
    const TRAVEL = 3600;
    /* analog_cal_apply берёт клавишу, если её провал 20..60 % покоя (Q16) — иначе остаётся прежняя калибровка */
    const WIN_LO = 13107, WIN_HI = 39321;
    const DONE = 0.95;      /* до дна: увиденное >= 95 % нынешнего «дна» … */
    const DONE_WIN = 0.90;  /* … или >= 90 %, если оно в окне прошивки (разброс заводской калибровки ±5 %) */
    const OUTLIER = 0.08;   /* расходится с нынешним «дном» больше чем на 8 % — глубина этой клавиши изменится сильнее всех */
    const TOUCHED = 0.05;   /* меньше 5 % «дна» — шум покоя, клавишу не трогали */

    /* одна клавиша мастера: idle (не нажата) · partial (нажимается, прошивка её не возьмёт) · short (не до дна, но
     * прошивка её возьмёт как есть!) · done (до дна, возьмёт) · reject (до дна, но вне окна 20–60 % — не возьмёт) */
    function calKey(span, seen) {
      span = +span || 0;
      seen = +seen || 0;
      const fill = span > 0 ? seen / span : 0;
      const inWin = seen >= WIN_LO && seen <= WIN_HI;
      const done = span > 0 && (seen >= DONE * span || (inWin && seen >= DONE_WIN * span));
      const change = span > 0 ? seen / span - 1 : 0;
      let state;
      if (fill < TOUCHED) state = "idle";
      else if (done) state = inWin ? "done" : "reject";
      else state = inWin ? "short" : "partial";
      return { state, fill, inWin, change, outlier: state === "done" && Math.abs(change) > OUTLIER };
    }

    function parseCalJson(lines) {
      const j = (lines || []).find((l) => typeof l === "string" && l.startsWith("{") && l.includes("\"keys\""));
      if (!j) return null;
      try {
        const o = JSON.parse(j);
        if (!Array.isArray(o.keys)) return null;
        return { running: !!o.running,
                 keys: o.keys.map((k) => ({ name: String(k[0]), src: +k[1] || 0, span: +k[2] || 0, seen: +k[3] || 0, um: +k[4] || 0 })) };
      } catch (e) {
        return null;
      }
    }

    function calSummary(keys) {
      const s = { total: keys.length, done: 0, touched: 0, short: [], reject: [], stay: [], outliers: [], pressed: [], src: [0, 0, 0, 0] };
      for (const k of keys) {
        s.src[k.src] = (s.src[k.src] || 0) + 1;
        const c = calKey(k.span, k.seen);
        if (c.state === "short" && k.um >= 150) c.state = "partial"; /* ещё нажимается: «не до упора» — только отпущенная */
        if (c.state !== "idle") s.touched++;
        if (c.state === "done") s.done++;
        else if (c.state === "short") s.short.push(k.name);
        else s.stay.push(k.name);              /* idle, partial, reject: останутся на прежней калибровке */
        if (c.state === "reject") s.reject.push(k.name);
        if (c.outlier) s.outliers.push({ name: k.name, change: c.change });
        if (k.um >= 150) s.pressed.push({ name: k.name, um: k.um });
      }
      s.outliers.sort((a, b) => Math.abs(b.change) - Math.abs(a.change));
      s.pressed.sort((a, b) => b.um - a.um);
      return s;
    }

    /* после `cal apply`: у взятых клавиш span стал ровно seen, источник 3 — так проверяем, что сохранилось */
    function calApplied(keys) {
      return keys.filter((k) => k.src === 3 && k.seen > 0 && k.span === k.seen).length;
    }

    /* L <name> <um> <held> <sent>; без <sent> (старая прошивка) — как held */
    function parseL(line) {
      const m = /^L (\S+) (\d+) ([01])(?: ([01]))?\s*$/.exec(line || "");
      if (!m) return null;
      return { name: m[1], um: +m[2], held: m[3] === "1", sent: m[4] === undefined ? m[3] === "1" : m[4] === "1" };
    }

    const liveCmd = (names, hz) => (names && names.length ? `live ${names.join(",")} ${hz || 60}` : "live off");
    const canWatch = (name) => name !== ","; /* запятая в `live` — разделитель, эту клавишу прошивка не примет */

    /* биты settings.game: 1 игровой режим; SOCD: 4 выкл > 2 нейтраль > 8 глубже > ничего = последняя */
    function gameState(bits) {
      bits = +bits || 0;
      return { on: !!(bits & 1), socd: bits & 4 ? "off" : bits & 2 ? "neutral" : bits & 8 ? "deep" : "last" };
    }
    const SOCD_BITS = { last: 0, neutral: 2, off: 4, deep: 8 };
    /* ответ `game …`: "game mode on: … SOCD last wins" */
    function parseGameReply(lines) {
      const l = (lines || []).find((x) => /^game mode (on|off)/.test(x));
      if (!l) return null;
      const m = /SOCD (.+?)\s*$/.exec(l);
      const t = m ? m[1] : "";
      const socd = /^off/.test(t) ? "off" : /^neutral/.test(t) ? "neutral" : /deeper/.test(t) ? "deep" : /^last/.test(t) ? "last" : null;
      return { on: /^game mode on/.test(l), socd };
    }

    /* SOCD: что зажато и что уходит, по отрезкам времени в окне [from, to] */
    const socdCode = (a, d) => (a && d ? "both" : a ? "A" : d ? "D" : "none");
    function socdTimeline(samples, from, to) {
      const out = { held: [], sent: [] };
      const push = (row, t0, t1, v) => {
        if (t1 <= t0) return;
        const last = row[row.length - 1];
        if (last && last.v === v && last.t1 === t0) last.t1 = t1;
        else row.push({ t0, t1, v });
      };
      let i = 0, cur = null;
      for (; i < samples.length && samples[i].t <= from; i++) cur = samples[i];
      let t = from;
      let h = cur ? socdCode(cur.heldA, cur.heldD) : "none", s = cur ? socdCode(cur.sentA, cur.sentD) : "none";
      for (; i < samples.length && samples[i].t < to; i++) {
        const p = samples[i];
        push(out.held, t, p.t, h);
        push(out.sent, t, p.t, s);
        t = p.t;
        h = socdCode(p.heldA, p.heldD);
        s = socdCode(p.sentA, p.sentD);
      }
      push(out.held, t, to, h);
      push(out.sent, t, to, s);
      return out;
    }

    /* одна строка: что сейчас происходит с парой */
    function socdVerdict(A, D, la, ld, game) {
      if (!A.held && !D.held) return { tone: "", text: `Зажми ${la} и ${ld} вместе — посмотри, какая уйдёт.` };
      if (A.held !== D.held) {
        const x = A.held ? la : ld, sent = A.held ? A.sent : D.sent;
        return { tone: A.held ? "a" : "d", text: sent ? `Нажата ${x} — она и уходит.` : `Нажата ${x}, но не уходит.` };
      }
      if (A.sent && D.sent)
        return { tone: "both", text: `Обе нажаты — уходят обе${!game.on ? ": игровой режим выключен" : game.socd === "off" ? ": SOCD выключен" : ""}.` };
      if (!A.sent && !D.sent) return { tone: "none", text: `Обе нажаты — не уходит ни одна${game.socd === "neutral" ? " (нейтраль)" : ""}.` };
      const why = game.socd === "deep" ? ": она нажата глубже" : game.socd === "last" ? ": она нажата позже" : "";
      return { tone: A.sent ? "a" : "d", text: `Обе нажаты — уходит только ${A.sent ? la : ld}${why}.` };
    }

    /* точка срабатывания (первого нажатия) клавиши по `cfg json`, как во вкладке «Настройки» */
    function actOf(cfg, name) {
      const k = cfg && cfg.keys && cfg.keys.find((x) => x[0] === name);
      const def = (cfg && cfg.def) || 2000;
      if (!k) return { um: def, rapid: false };
      if (k[9] && (cfg.game === undefined || cfg.game & 1)) return { um: cfg.first || 1000, rapid: true, game: true };
      if (k[2]) return { um: k[1] || 1000, rapid: true };
      return { um: k[1] || def, rapid: false };
    }

    /* кривая хода стока (docs/07-analog.md): доля изменения показания -> доля глубины; для демо */
    const CURVE = [[0, 0], [1 / 64, 0.19], [1 / 16, 0.66], [1 / 8, 1.14], [1 / 4, 1.77], [1 / 2, 2.61], [3 / 4, 3.13], [1, 3.6]];
    function umFromFrac(f) {
      if (f <= 0) return 0;
      if (f >= 1) return TRAVEL;
      for (let i = 1; i < CURVE.length; i++)
        if (f <= CURVE[i][0]) {
          const [x0, y0] = CURVE[i - 1], [x1, y1] = CURVE[i];
          return Math.round((y0 + (y1 - y0) * (f - x0) / (x1 - x0)) * 1000);
        }
      return TRAVEL;
    }

    const mm = (um, d = 2) => (um / 1000).toFixed(d).replace(".", ",");
    function plural(n, a, b, c) { const m = n % 10, h = n % 100; return m === 1 && h !== 11 ? a : m >= 2 && m <= 4 && (h < 10 || h >= 20) ? b : c; }

    return { TRAVEL, WIN_LO, WIN_HI, DONE, DONE_WIN, OUTLIER, TOUCHED, calKey, parseCalJson, calSummary, calApplied,
             parseL, liveCmd, canWatch, gameState, SOCD_BITS, parseGameReply, socdCode, socdTimeline, socdVerdict, actOf,
             umFromFrac, mm, plural };
  })();

  if (typeof module === "object" && module.exports) module.exports = C;
  if (typeof window === "undefined" || !window.keytrace) return;

  /* ======================= вкладка ======================= */
  const K = window.keytrace;
  K.tester = C;
  const { mm, plural } = C;
  const sec = K.addTab("tester", "Тест");
  sec.classList.add("ts");
  const NAMES = K.ROWS.flat().map((r) => r[0]);
  const ALL = NAMES.length;
  const lbl = (n) => (K.LEGEND[n] ? K.LEGEND[n].en || n : n) || n;            /* короткая подпись: W, ←, Shift */
  const SRC = ["по умолчанию", "заводская", "дообучена", "наша"];
  const SRC_SHORT = ["умолч.", "зав.", "дообуч.", "наша"];
  const PAIRS = [["A", "D", "A / D"], ["W", "S", "W / S"], ["Left", "Right", "← / →"], ["Up", "Down", "↑ / ↓"]];
  const MODES = [["last", "Последняя"], ["deep", "Глубже"], ["neutral", "Нейтраль"], ["off", "Выкл"]];

  sec.innerHTML = `
    <div class="ts-bar">
      <div class="seg ts-nav" id="ts-nav">
        <button data-v="cal" class="on">Калибровка</button>
        <button data-v="keys">Тест клавиш</button>
        <button data-v="socd">Тест SOCD</button>
      </div>
      <span class="ts-conn" id="ts-conn"></span>
    </div>

    <div class="ts-sec" data-sec="cal">
      <div class="panel">
        <div class="panel-head">
          <div class="ts-title">
            <h2>Калибровка хода</h2>
            <p class="hint">Сейчас клавиатура меряет глубину по заводской калибровке: на заводе для каждой клавиши записали,
              насколько падает показание датчика, когда она нажата до дна. Мастер измерит это на твоей клавиатуре заново —
              нажми каждую клавишу один раз до упора, плотно. Порядок любой, по одной; на этой странице нажатия никуда не печатаются.</p>
          </div>
          <span class="ts-badge" id="cal-src"></span>
        </div>
        <div class="ts-note" id="cal-note" hidden></div>
        <div class="ts-ask" id="cal-ask" hidden></div>
        <ol class="ts-steps" id="cal-steps">
          <li><b>Начать</b> — клавиатура запоминает самое глубокое нажатие каждой клавиши.</li>
          <li><b>Нажми каждую до упора.</b> Клавиша на схеме заполняется и зеленеет, когда дошла до дна.</li>
          <li><b>Применить</b> — новые «дна» сохранятся во флеш. «Вернуть заводскую» откатит в любой момент.</li>
        </ol>
        <div class="cards ts-cards" id="cal-cards" hidden>
          <div class="card"><div class="k">Пройдено</div><div class="v" id="cal-done">0<small> из ${ALL}</small></div>
            <div class="ts-meter"><div id="cal-bar"></div></div></div>
          <div class="card"><div class="k">Изменятся сильнее</div><div class="v" id="cal-out">0</div><div class="s" id="cal-out-s">больше чем на 8 %</div></div>
          <div class="card"><div class="k">Не до упора</div><div class="v" id="cal-short">0</div><div class="s" id="cal-short-s">попадут как есть — дожми</div></div>
          <div class="card"><div class="k">Нажата сейчас</div><div class="v ts-now" id="cal-now">—</div><div class="s" id="cal-now-s">глубина по нынешней калибровке</div></div>
        </div>
        <div class="kb ts-kb" id="cal-kb"></div>
        <div class="legend ts-legend" id="cal-legend"></div>
        <div class="ts-warn" id="cal-warn" hidden></div>
        <div class="actions ts-actions">
          <button class="btn primary" id="cal-start">Начать</button>
          <button class="btn primary" id="cal-apply" hidden>Применить</button>
          <button class="btn" id="cal-cancel" hidden>Отмена</button>
          <span class="ts-spacer"></span>
          <button class="btn ghost" id="cal-clear">Вернуть заводскую</button>
          <span class="ts-confirm" id="cal-confirm" hidden>Стереть свою калибровку на всех клавишах?
            <button class="btn danger" id="cal-clear-yes">Вернуть заводскую</button><button class="btn ghost" id="cal-clear-no">Нет</button></span>
        </div>
        <div class="ts-result" id="cal-result" hidden></div>
      </div>
    </div>

    <div class="ts-sec" data-sec="keys" hidden>
      <div class="panel">
        <div class="panel-head">
          <div class="ts-title">
            <h2>Тест клавиш</h2>
            <p class="hint">Нажимай клавиши: каждая загорится, на колпачке — сколько раз нажата и как глубоко в последний раз (мм).
              Щёлкни клавишу на схеме — её ход появится справа в реальном времени, до четырёх сразу.</p>
          </div>
          <button class="btn ghost" id="kt-reset">Сбросить</button>
        </div>
        <div class="ts-note" id="kt-note" hidden></div>
        <div class="ts-progress">
          <span>Все клавиши: <b id="kt-count">0 из ${ALL}</b></span>
          <div class="ts-meter"><div id="kt-bar"></div></div>
          <span class="ts-left" id="kt-left"></span>
        </div>
        <div class="kb ts-kb ts-kt" id="kt-kb"></div>
        <div class="ts-grid">
          <div class="ts-box">
            <div class="ts-box-head">Последнее нажатие</div>
            <div class="ts-last" id="kt-last"><span class="hint">Нажми любую клавишу.</span></div>
            <div class="ts-mini">
              <div><span>Нажатий</span><b id="kt-total">0</b></div>
              <div><span>В упор</span><b id="kt-bottom">—</b></div>
              <div><span>Удержание</span><b id="kt-hold">—</b></div>
            </div>
          </div>
          <div class="ts-box">
            <div class="ts-box-head">Глубина в реальном времени
              <span class="ts-picks"><button class="ts-link" id="kt-wasd">WASD</button><button class="ts-link" id="kt-clear">убрать все</button></span></div>
            <div class="ts-bars" id="kt-bars"></div>
          </div>
        </div>
      </div>
    </div>

    <div class="ts-sec" data-sec="socd" hidden>
      <div class="panel">
        <div class="panel-head">
          <div class="ts-title sd-title">
            <h2>Тест SOCD</h2>
            <p class="hint">SOCD решает, что уходит в компьютер, когда зажаты обе противоположные клавиши пары. Зажимай их
              по-разному и смотри: «нажата» — что видит клавиатура, «уходит» — что получает игра.</p>
          </div>
          <div class="seg" id="sd-pair">${PAIRS.map((p, i) => `<button data-i="${i}"${i ? "" : " class=\"on\""}>${p[2]}</button>`).join("")}</div>
        </div>
        <div class="ts-note" id="sd-note" hidden></div>
        <div class="ts-game" id="sd-game" hidden>
          <span><b>Игровой режим выключен</b> — SOCD работает только в нём (Fn+G), сейчас обе клавиши уходят как есть.
            Игровой режим заодно включает rapid trigger на WASD, пробеле и стрелках.</span>
          <button class="btn primary" id="sd-game-on">Включить игровой режим</button>
        </div>
        <div class="sd-modes">
          <div class="sd-mode-row"><span class="ts-lbl">Режим SOCD</span>
            <div class="seg" id="sd-mode">${MODES.map(([m, t]) => `<button data-m="${m}">${t}</button>`).join("")}</div>
            <span class="ts-save" id="sd-state"></span></div>
          <ul class="sd-desc" id="sd-desc">
            <li data-m="last"><b>Последняя побеждает</b> — уходит нажатая позже; отпустил её — снова уходит первая (Snap Tap).</li>
            <li data-m="deep"><b>Глубже побеждает</b> — уходит та, что нажата глубже (Rappy Snappy у Wooting, Snap Click у Keychron).</li>
            <li data-m="neutral"><b>Нейтраль</b> — обе нажаты: не уходит ни одна, персонаж стоит.</li>
            <li data-m="off"><b>Выкл</b> — уходят обе, как на обычной клавиатуре.</li>
          </ul>
          <p class="ts-ban">В некоторых играх SOCD запрещён: в CS2 Valve выкидывает из матчей на своих серверах за snap tap
            и подобную автоматику. Там ставь «Выкл».</p>
        </div>
        <div class="sd-stage">
          <div class="sd-pair" id="sd-bars"></div>
          <div class="sd-side">
            <div class="sd-now" id="sd-now"></div>
            <div class="ts-mini sd-stats">
              <div><span>Обе вместе</span><b id="sd-both">0</b></div>
              <div><span>SOCD сняла</span><b id="sd-drop">0</b></div>
            </div>
          </div>
        </div>
        <div class="sd-timeline">
          <canvas id="sd-canvas" height="104"></canvas>
          <div class="legend sd-legend" id="sd-legend"></div>
        </div>
      </div>
    </div>`;

  const $ = (id) => sec.querySelector("#" + id);
  const connected = () => !!(K.board && K.board.connected);
  const live_ok = () => K.demo || connected();
  const air = () => !K.demo && K.board && K.board.air;
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", "\"": "&quot;" }[c]));
  const UPDATE = (what) => `Обнови прошивку: эта прошивка не знает ${what}. <button class="ts-link" data-go="flash">Открыть «Прошивку»</button>`;
  function note(id, html, tone) {
    const el = $(id);
    el.hidden = !html;
    el.innerHTML = html || "";
    el.className = "ts-note" + (tone ? " " + tone : "");
  }
  /* почему команда не прошла: error … — старая прошивка; ничего — клавиатура не ответила */
  const failText = (r, what) => (r && r.error ? UPDATE(what) : "Клавиатура не ответила — попробуй ещё раз.");
  sec.addEventListener("click", (ev) => {
    const b = ev.target.closest("[data-go]");
    if (!b) return;
    const t = document.querySelector(`.tabs .tab[data-view="${b.dataset.go}"]`);
    if (t) t.click();
  });

  /* ---------- общее: что включено вкладкой ---------- */
  let active = false, view = "cal";
  let streaming = false;
  async function setStream(on) {
    if (on === streaming) return;
    streaming = on;
    if (on) await K.streamOn(); else await K.streamOff();
  }

  /* live: одна команда на всю клавиатуру. Ставим с задержкой (другая вкладка, уходя, шлёт `live off`), снимаем сразу;
   * сторож переотправляет, если 4 с не было ни одной L-строки (на каждую `live` прошивка сразу шлёт текущее состояние) */
  let liveWant = [], liveOn = null, liveTimer = 0, lastL = 0, liveBroken = false;
  function wantLive(names, delay) {
    liveWant = names.slice();
    clearTimeout(liveTimer);
    if (delay) liveTimer = setTimeout(syncLive, delay); else syncLive();
  }
  async function syncLive() {
    const cmd = liveWant.length ? C.liveCmd(liveWant, K.board && K.board.liveHz) : null;
    if (cmd === liveOn) return;
    const was = liveOn;
    if (K.demo) { liveOn = cmd; return; }
    if (!connected()) { liveOn = null; return; } /* подключится — onState поставит заново */
    if (cmd && liveBroken) { liveBrokenNote(); return; }
    liveOn = cmd;
    if (!cmd) { if (was) await K.board.cmd("live off"); return; }
    lastL = performance.now();
    const r = await K.board.cmd(cmd);
    if (r.error && liveOn === cmd) {
      liveBroken = true;
      liveOn = null;
      liveBrokenNote();
    }
  }
  function liveBrokenNote() {
    if (view === "keys" || view === "socd") note(view === "socd" ? "sd-note" : "kt-note", UPDATE("<code>live</code> на несколько клавиш"), "warn");
  }
  setInterval(() => {
    if (!active || !liveOn || K.demo || !connected() || liveBroken) return;
    if (performance.now() - lastL > 4000) { lastL = performance.now(); K.board.cmd(liveOn); }
  }, 1000);

  let cfg = null;
  async function loadCfg() {
    if (K.demo) { cfg = cfg || demoCfg(); return cfg; }
    if (!connected()) return null;
    const r = await K.board.cmd("cfg json");
    const j = r.lines.find((l) => l.startsWith("{"));
    if (!j) return null;
    try { cfg = JSON.parse(j); } catch (e) { return null; }
    return cfg;
  }

  function paintConn() {
    const el = $("ts-conn");
    el.className = "ts-conn" + (K.demo ? " demo" : connected() ? " on" : "");
    el.textContent = K.demo ? "демо: клавиши нажимает виртуальный палец" : connected()
      ? (air() ? `${K.board.transport === "ble" ? "по Bluetooth" : "через свисток 2.4 ГГц"}: обновление раз в секунду` : "клавиатура подключена")
      : "клавиатура не подключена";
  }

  /* ---------- переходы между частями и вкладками ---------- */
  function show(v) {
    sec.querySelectorAll(".ts-sec").forEach((s) => (s.hidden = s.dataset.sec !== v));
    sec.querySelectorAll("#ts-nav button").forEach((b) => b.classList.toggle("on", b.dataset.v === v));
  }
  function enter(v) {
    view = v;
    show(v);
    paintConn();
    if (v === "cal") calEnter();
    if (v === "keys") ktEnter();
    if (v === "socd") sdEnter();
    demoStart();
  }
  function leave(v) {
    demoStop();
    if (v === "cal") calLeave();
    if (v === "keys") ktLeave();
    if (v === "socd") sdLeave();
  }
  sec.querySelectorAll("#ts-nav button").forEach((b) => b.onclick = () => {
    if (b.dataset.v === view || b.disabled) return;
    leave(view);
    enter(b.dataset.v);
  });
  K.onTab((v) => {
    if (v === "tester") { if (!active) { active = true; enter(view); } }
    else if (active) { active = false; leave(view); }
  });
  /* уйти с вкладки, пока мастер идёт и что-то уже нажато: сначала спросить здесь же */
  let passTab = false;
  document.addEventListener("click", (ev) => {
    const t = ev.target.closest && ev.target.closest(".tabs .tab");
    if (!t || passTab || !active || t.dataset.view === "tester") return;
    if (!cal.running || !cal.keys || C.calSummary(cal.keys).touched === 0) return;
    ev.stopPropagation();
    ev.preventDefault();
    askLeave(t);
  }, true);
  window.addEventListener("pagehide", () => { /* закрыли страницу: не оставлять мастер и live включёнными */
    if (K.demo || !connected()) return;
    if (cal.running) K.board.cmd("cal stop");
    if (liveOn) K.board.cmd("live off");
  });
  K.onState((s) => {
    paintConn();
    liveOn = null; /* новая плата (или переподключение): live там выключен */
    if (!s) {
      if (cal.running) { cal.running = false; cal.lost = true; calPollStop(); paintCal(); }
      return;
    }
    liveBroken = false;
    cfg = null;
    if (active) enter(view); /* поток K app.js включит сам (stream.users > 0); live, cfg и cal json — заново */
  });

  /* страница не должна реагировать на нажатия, пока их ловим: пробел не листает, Tab не уводит фокус, Enter не жмёт кнопку */
  function swallowKeys() { return active && (cal.running || view === "keys"); }
  function onKeyEv(e) {
    if (!swallowKeys()) return;
    if (e.target && e.target.closest && e.target.closest("input, select, textarea")) return;
    const mod = /^(Shift|Control|Alt|Meta)/.test(e.code);
    if ((e.metaKey || e.ctrlKey) && !mod) return; /* сочетания браузера (⌘R, ⌘W) не трогаем */
    e.preventDefault();
    if (view === "keys" && !K.demo && !connected()) browserKey(e);
  }
  document.addEventListener("keydown", onKeyEv, true);
  document.addEventListener("keyup", onKeyEv, true);

  /* ======================= 1. калибровка ======================= */
  const cal = { keys: null, running: false, busy: false, lost: false, supported: null, result: null };
  const calKb = K.buildKeyboard($("cal-kb"));
  for (const el of Object.values(calKb)) el.insertAdjacentHTML("afterbegin", "<i class=\"ts-fill\"></i>");
  let calTimer = 0, calGen = 0;
  const calEvery = () => (air() ? 1000 : 400);
  function calPollStart() {
    calPollStop();
    const gen = ++calGen;
    const loop = async () => {
      if (gen !== calGen) return;
      await calFetch();
      if (gen !== calGen || !cal.running) return;
      calTimer = setTimeout(loop, calEvery());
    };
    calTimer = setTimeout(loop, calEvery());
  }
  function calPollStop() { calGen++; clearTimeout(calTimer); }

  async function calFetch() {
    let r;
    if (K.demo) r = demoCal.json();
    else if (connected()) r = await K.board.cmd("cal json");
    else { cal.supported = null; paintCal(); return false; }
    const d = C.parseCalJson(r.lines);
    if (!d) {
      if (r.error || r.ok) cal.supported = false; /* ответила, но без JSON: прошивка без мастера */
      note("cal-note", r.error || r.ok ? UPDATE("мастер калибровки (<code>cal json</code>)") : "Клавиатура не ответила на <code>cal json</code> — попробую ещё.", "warn");
      paintCal();
      return false;
    }
    cal.supported = true;
    if (d.running) cal.lost = false;
    if (!cal.lost) note("cal-note", "");
    cal.keys = d.keys;
    if (d.running && !cal.running) { cal.running = true; cal.result = null; } /* мастер уже шёл (страницу перезагрузили) */
    if (!d.running && cal.running) cal.running = false;
    paintCal();
    return true;
  }
  async function calEnter() {
    $("cal-ask").hidden = true;
    await calFetch();
    if (cal.running && view === "cal" && active) calPollStart();
  }
  function calLeave() {
    calPollStop();
    $("cal-ask").hidden = true;
    $("cal-confirm").hidden = true;
    if (cal.running) calCancel(true);
  }

  async function calStart() {
    if (cal.busy || !cal.supported) return;
    cal.busy = true;
    cal.result = null;
    cal.lost = false;
    $("cal-confirm").hidden = true;
    note("cal-note", "");
    const r = K.demo ? demoCal.start() : await K.board.cmd("cal start");
    cal.busy = false;
    if (!r.ok) { note("cal-note", failText(r, "<code>cal start</code>"), "warn"); return; }
    cal.running = true;
    for (const k of cal.keys || []) k.seen = 0;
    if (document.activeElement && document.activeElement.blur) document.activeElement.blur(); /* Enter не нажмёт кнопку */
    paintCal();
    calPollStart();
  }
  async function calCancel(quiet) {
    calPollStop();
    $("cal-ask").hidden = true;
    const r = K.demo ? demoCal.stop() : connected() ? await K.board.cmd("cal stop") : { ok: true, lines: [] };
    cal.running = false;
    if (!quiet) {
      cal.result = r.ok ? { tone: "", html: "Калибровка отменена — ничего не изменилось." } : { tone: "warn", html: failText(r, "<code>cal stop</code>") };
      await calFetch();
    }
    paintCal();
  }
  async function calApply() {
    if (cal.busy || !cal.running) return;
    cal.busy = true;
    calPollStop();
    paintCal();
    $("cal-apply").textContent = "Сохраняю…";
    /* ответ "N keys calibrated" + "ok saved": плата ждёт ровно "ok", поэтому может вернуть пустой ответ по тишине —
     * правду берём из `cal json`: у взятых клавиш span == seen и источник 3 */
    const r = K.demo ? demoCal.apply() : await K.board.cmd("cal apply", air() ? 2500 : 1200);
    const lines = r.lines || [];
    const err = r.error || (lines.find((l) => l.startsWith("error")) || "").replace(/^error\s*/, "");
    const said = lines.map((l) => /^(\d+) keys calibrated/.exec(l)).find(Boolean);
    const ok = await calFetch();
    cal.busy = false;
    $("cal-apply").textContent = "Применить";
    if (err) cal.result = { tone: "bad", html: `Клавиатура не сохранила: ${esc(err)}.` };
    else if (!ok || cal.running) {
      cal.result = { tone: "warn", html: "Клавиатура не подтвердила — нажми «Применить» ещё раз." };
      if (cal.running && active && view === "cal") calPollStart();
    }
    else {
      const n = said ? +said[1] : C.calApplied(cal.keys);
      const s = C.calSummary(cal.keys), stay = ALL - n;
      cal.result = n ? { tone: "good", html: `Готово: ${n} ${plural(n, "клавиша откалибрована", "клавиши откалиброваны", "клавиш откалибровано")}
        и сохранено во флеш.${stay > 0 ? ` Остальные ${stay} — на прежней калибровке.` : ""}${s.src[3] > n ? ` Своя калибровка теперь у ${s.src[3]} из ${ALL}.` : ""}` }
        : { tone: "warn", html: "Ни одна клавиша не дошла до дна — калибровка не изменилась." };
    }
    paintCal();
  }
  async function calClear() {
    $("cal-confirm").hidden = true;
    if (cal.busy) return;
    cal.busy = true;
    paintCal();
    const r = K.demo ? demoCal.clear() : await K.board.cmd("cal clear", air() ? 2500 : 1200);
    const err = r.error || ((r.lines || []).find((l) => l.startsWith("error")) || "").replace(/^error\s*/, "");
    await calFetch();
    cal.busy = false;
    const left = cal.keys ? cal.keys.filter((k) => k.src === 3 || k.src === 2).length : 0;
    cal.result = err ? { tone: "bad", html: `Клавиатура не сохранила: ${esc(err)}.` }
      : left ? { tone: "warn", html: "Клавиатура не подтвердила — попробуй ещё раз." }
      : { tone: "good", html: "Вернул заводскую калибровку на всех клавишах." };
    paintCal();
  }
  function askLeave(tab) {
    const s = C.calSummary(cal.keys);
    const el = $("cal-ask");
    el.hidden = false;
    el.innerHTML = `<span><b>Калибровка не применена</b> — пройдено ${s.done} из ${ALL}. Уйти с вкладки?</span>
      <span class="ts-ask-btns">${s.done ? "<button class=\"btn primary\" data-a=\"apply\">Применить и перейти</button>" : ""}
      <button class="btn" data-a="drop">Отменить калибровку</button><button class="btn ghost" data-a="stay">Остаться</button></span>`;
    el.onclick = async (ev) => {
      const b = ev.target.closest("[data-a]");
      if (!b) return;
      el.hidden = true;
      if (b.dataset.a === "stay") return;
      if (b.dataset.a === "apply") await calApply(); else await calCancel(true);
      passTab = true;
      tab.click();
      passTab = false;
    };
    el.scrollIntoView({ block: "nearest", behavior: "smooth" });
  }

  function paintCal() {
    const keys = cal.keys, run = cal.running;
    const byName = {};
    for (const k of keys || []) byName[k.name] = k;
    const s = keys ? C.calSummary(keys) : null;
    for (const name of NAMES) {
      const el = calKb[name], k = byName[name];
      el.className = "key";
      const fill = el.querySelector(".ts-fill"), num = el.querySelector(".num");
      if (!k) { fill.style.height = "0"; num.textContent = ""; el.title = ""; continue; }
      const pct = (q) => K.fmt(q / 655.36, 1);
      if (!run) {
        el.classList.add("ts-src" + k.src);
        fill.style.height = "0";
        num.textContent = SRC_SHORT[k.src] || "";
        el.title = `${K.label(name)}: ${SRC[k.src] || "?"} калибровка, до дна показание падает на ${pct(k.span)} %`;
        continue;
      }
      const c = C.calKey(k.span, k.seen);
      if (c.state === "short" && k.um >= 150) c.state = "partial";
      el.classList.add("ts-" + c.state);
      if (c.outlier) el.classList.add("ts-out");
      const now = k.um >= 150;
      if (now) el.classList.add("ts-now");
      fill.style.height = `${Math.min(100, c.fill * 100)}%`;
      num.textContent = now ? mm(k.um) : c.state === "done" || c.state === "reject" ? (c.outlier ? `${c.change > 0 ? "+" : "−"}${Math.round(Math.abs(c.change) * 100)} %` : "✓")
        : c.state === "idle" ? "" : `${Math.round(c.fill * 100)} %`;
      el.title = `${K.label(name)}: ${SRC[k.src]} калибровка — до дна ${pct(k.span)} %; нажата до ${pct(k.seen)} %` +
        (c.state === "idle" ? "" : ` (${c.change >= 0 ? "+" : "−"}${K.fmt(Math.abs(c.change) * 100, 1)} %)`) +
        (c.state === "short" ? " — не до упора, но прошивка возьмёт её как есть" : c.state === "reject" ? " — вне окна 20–60 %, прошивка её не возьмёт" : "");
    }
    /* шапка: откуда калибровка сейчас */
    const badge = $("cal-src");
    if (s) {
      const parts = [];
      if (s.src[1]) parts.push(`заводская — ${s.src[1]}`);
      if (s.src[3]) parts.push(`наша — ${s.src[3]}`);
      if (s.src[2]) parts.push(`дообучена — ${s.src[2]}`);
      if (s.src[0]) parts.push(`по умолчанию — ${s.src[0]}`);
      badge.textContent = parts.join(" · ");
      badge.hidden = false;
    } else badge.hidden = true;
    $("cal-steps").hidden = run;
    $("cal-cards").hidden = !run;
    if (run && s) {
      $("cal-done").innerHTML = `${s.done}<small> из ${ALL}</small>`;
      $("cal-bar").style.width = `${s.done * 100 / ALL}%`;
      $("cal-out").textContent = s.outliers.length;
      $("cal-out-s").textContent = s.outliers.length ? s.outliers.slice(0, 4).map((o) => `${lbl(o.name)} ${o.change > 0 ? "+" : "−"}${Math.round(Math.abs(o.change) * 100)} %`).join(", ") : "больше чем на 8 %";
      $("cal-short").textContent = s.short.length;
      $("cal-short").parentElement.classList.toggle("ts-alert", s.short.length > 0);
      $("cal-short-s").textContent = s.short.length ? `дожми: ${s.short.slice(0, 6).map(lbl).join(", ")}` : "попадут как есть — дожми";
      const p = s.pressed[0];
      $("cal-now").innerHTML = p ? `${esc(lbl(p.name))} <span>${mm(p.um)}</span><small> мм</small>` : "—";
      $("cal-now-s").textContent = s.pressed.length > 1 ? `и ещё ${s.pressed.slice(1, 4).map((x) => lbl(x.name)).join(", ")}` : "глубина по нынешней калибровке";
    }
    /* что будет, если применить сейчас */
    const warn = $("cal-warn");
    if (run && s && s.touched) {
      const msgs = [];
      if (s.short.length)
        msgs.push(`<b>${s.short.length} ${plural(s.short.length, "клавиша нажата", "клавиши нажаты", "клавиш нажаты")} не до упора</b>, но прошивка всё равно возьмёт их глубину,
          и они будут «доставать дна» раньше: дожми ${s.short.slice(0, 8).map((n) => `<span class="kk">${esc(lbl(n))}</span>`).join(" ")}${s.short.length > 8 ? "…" : ""} или нажми «Отмена».`);
      if (s.outliers.length) {
        const why = [];
        if (s.outliers.some((o) => o.change > 0)) why.push("«+» — клавиша проседает глубже, чем записано на заводе, и сейчас показывает дно раньше настоящего");
        if (s.outliers.some((o) => o.change < 0)) why.push("«−» — мельче: сейчас она не доходит до 3,6 мм (если нажимал не до конца — дожми ещё раз)");
        msgs.push(`Сильнее всего изменится глубина у ${s.outliers.slice(0, 6).map((o) => `<span class="kk out">${esc(lbl(o.name))} ${o.change > 0 ? "+" : "−"}${Math.round(Math.abs(o.change) * 100)} %</span>`).join(" ")}:
          ${why.join("; ")}.`);
      }
      if (s.done && s.done < ALL) {
        const stay = s.stay.length;
        const prev = s.stay.some((n) => byName[n].src === 3) ? "на прежней калибровке" : "на заводской";
        if (stay) msgs.push(`Пройдено ${s.done} из ${ALL}: непройденные ${stay} останутся ${prev}.`);
      }
      if (s.reject.length)
        msgs.push(`${s.reject.map((n) => `<span class="kk">${esc(lbl(n))}</span>`).join(" ")} — показание вне разумных 20–60 %: прошивка их не возьмёт (магнит рядом или датчик?).`);
      warn.innerHTML = msgs.map((m) => `<p>${m}</p>`).join("");
      warn.hidden = !msgs.length;
    } else warn.hidden = true;
    /* кнопки */
    const can = cal.supported && live_ok();
    $("cal-start").hidden = run;
    $("cal-start").disabled = !can || cal.busy;
    $("cal-apply").hidden = !run;
    $("cal-apply").disabled = cal.busy || !s || s.done === 0;
    $("cal-apply").title = s && s.done ? "" : "сначала нажми хотя бы одну клавишу до упора";
    $("cal-cancel").hidden = !run;
    $("cal-cancel").disabled = cal.busy;
    const own = s ? s.src[3] + s.src[2] : 0;
    $("cal-clear").hidden = run || !$("cal-confirm").hidden;
    $("cal-clear").disabled = !can || cal.busy || !own;
    $("cal-clear").title = own ? "" : "своей калибровки нет — и так заводская";
    sec.querySelectorAll("#ts-nav button").forEach((b) => {
      b.disabled = run && b.dataset.v !== "cal";
      b.title = b.disabled ? "сначала примени или отмени калибровку" : "";
    });
    const res = $("cal-result");
    res.hidden = !cal.result || run;
    if (cal.result) { res.className = "ts-result " + cal.result.tone; res.innerHTML = cal.result.html; }
    if (cal.lost) note("cal-note", "Клавиатура отключилась — калибровка прервана, ничего не сохранено.", "warn");
    else if (!K.demo && !connected()) note("cal-note", "Подключи клавиатуру кнопкой «Кабель», «Bluetooth» или «2.4 ГГц» вверху — или открой страницу с <code>?demo</code>.", "");
    /* легенда */
    $("cal-legend").innerHTML = run
      ? `<span class="ts-chip idle"></span>не нажата <span class="ts-chip partial"></span>нажимается <span class="ts-chip done"></span>до упора
         <span class="ts-chip short"></span>не до упора — возьмётся как есть <span class="ts-chip out"></span>изменится больше чем на 8 %`
      : `<span class="ts-chip src1"></span>заводская <span class="ts-chip src3"></span>наша (мастер) <span class="ts-chip src2"></span>дообучена
         <span class="ts-chip src0"></span>по умолчанию — заводской нет`;
  }
  $("cal-start").onclick = calStart;
  $("cal-apply").onclick = calApply;
  $("cal-cancel").onclick = () => calCancel(false);
  $("cal-clear").onclick = () => { $("cal-confirm").hidden = false; paintCal(); };
  $("cal-clear-no").onclick = () => { $("cal-confirm").hidden = true; paintCal(); };
  $("cal-clear-yes").onclick = calClear;

  /* ======================= 2. тест клавиш ======================= */
  const kt = { stat: {}, total: 0, bottom: 0, hold: 0, last: null, watch: [], live: {}, down: {} };
  const ktKb = K.buildKeyboard($("kt-kb"));
  for (const [name, el] of Object.entries(ktKb)) {
    el.insertAdjacentHTML("beforeend", "<b class=\"ts-cnt\"></b>");
    if (!C.canWatch(name)) el.classList.add("ts-nowatch");
    el.title = C.canWatch(name) ? "щёлкни — смотреть глубину" : "запятую прошивка в live не принимает: это разделитель";
  }
  function ktEnter() {
    note("kt-note", K.demo || connected() ? "" : "Клавиатура не подключена: тест идёт по нажатиям, которые видит браузер, — без глубины, без Fn и без клавиш, которые забирает система.");
    if (K.demo && !kt.watch.length && !kt.touchedWatch) kt.watch = ["W", "A", "S", "D"];
    if (live_ok()) setStream(true);
    loadCfg().then(paintBars);
    wantLive(kt.watch, 250);
    paintKt();
    paintBars();
  }
  function ktLeave() {
    setStream(false);
    wantLive([]);
  }
  function ktPress(e) {
    const s = kt.stat[e.k] || (kt.stat[e.k] = { n: 0 });
    s.n++;
    s.p = e.p;
    s.h = e.h;
    kt.total++;
    if (e.p != null) { kt.bottom += e.p >= 3300 ? 1 : 0; kt.withDepth = (kt.withDepth || 0) + 1; }
    kt.hold += e.h || 0;
    kt.last = e;
    const el = ktKb[e.k];
    if (el) {
      el.classList.remove("ts-flash");
      void el.offsetWidth; /* перезапуск вспышки */
      el.classList.add("ts-flash");
    }
    paintKey(e.k);
    paintKtSummary();
  }
  function paintKey(name) {
    const el = ktKb[name], s = kt.stat[name];
    if (!el) return;
    el.classList.toggle("ts-hit", !!s);
    el.classList.toggle("ts-watch", kt.watch.includes(name));
    el.querySelector(".ts-cnt").textContent = s ? (s.n > 999 ? "999+" : s.n) : "";
    el.querySelector(".num").textContent = s && s.p != null ? mm(s.p, 1) : "";
  }
  function paintKt() { for (const n of NAMES) paintKey(n); paintKtSummary(); }
  function paintKtSummary() {
    const hit = NAMES.filter((n) => kt.stat[n]).length;
    $("kt-count").textContent = `${hit} из ${ALL}`;
    $("kt-bar").style.width = `${hit * 100 / ALL}%`;
    $("kt-bar").classList.toggle("full", hit === ALL);
    const left = NAMES.filter((n) => !kt.stat[n]);
    $("kt-left").innerHTML = hit === ALL ? "<b class=\"ts-good\">все клавиши работают</b>"
      : hit && left.length <= 14 ? `осталось: ${left.map((n) => `<span class="kk">${esc(lbl(n) || n)}</span>`).join(" ")}` : "";
    $("kt-total").textContent = K.fmt(kt.total);
    $("kt-bottom").textContent = kt.withDepth ? `${Math.round(kt.bottom * 100 / kt.withDepth)} %` : "—";
    $("kt-hold").textContent = kt.total ? `${Math.round(kt.hold / kt.total)} мс` : "—";
    const e = kt.last;
    $("kt-last").innerHTML = !e ? "<span class=\"hint\">Нажми любую клавишу.</span>"
      : `<span class="kk big">${esc(K.label(e.k))}</span>
         <span class="ts-last-v">${e.p != null ? `до <b>${mm(e.p)}</b> мм` : "глубина — с подключённой клавиатурой"}${e.p >= 3300 ? " <i class=\"ts-tag\">в упор</i>" : ""}</span>
         ${e.a ? `<span class="ts-last-v">сработала на <b>${mm(e.a)}</b></span>` : ""}
         <span class="ts-last-v">держал <b>${K.fmt(e.h || 0)}</b> мс</span>`;
  }
  $("kt-reset").onclick = () => {
    Object.assign(kt, { stat: {}, total: 0, bottom: 0, hold: 0, last: null, withDepth: 0 });
    paintKt();
  };
  K.onKey((e) => { if (active && view === "keys" && !K.demo) ktPress(e); });
  /* без подключения — события браузера: по коду клавиши, удержание keydown -> keyup */
  const CODES = { Escape: "Esc", Minus: "-", Equal: "=", BracketLeft: "[", BracketRight: "]", Backslash: "\\",
    Semicolon: ";", Quote: "'", Comma: ",", Period: ".", Slash: "/", ShiftLeft: "LShift", ShiftRight: "RShift",
    ControlLeft: "LCtrl", ControlRight: "RCtrl", MetaLeft: "LGui", AltLeft: "LAlt", AltRight: "RAlt",
    ArrowUp: "Up", ArrowDown: "Down", ArrowLeft: "Left", ArrowRight: "Right" };
  function browserKey(e) {
    const name = CODES[e.code] || (/^Key[A-Z]$/.test(e.code) ? e.code[3] : /^Digit\d$/.test(e.code) ? e.code[5] : e.code);
    if (!ktKb[name]) return;
    if (e.type === "keydown") { if (!kt.down[name]) kt.down[name] = performance.now(); return; }
    const t0 = kt.down[name];
    delete kt.down[name];
    ktPress({ k: name, p: null, a: null, h: t0 ? Math.round(performance.now() - t0) : 0 });
  }

  /* глубина в реальном времени: до 4 клавиш, щелчок по схеме добавляет/убирает */
  $("kt-kb").addEventListener("click", (ev) => {
    const el = ev.target.closest(".key");
    if (!el) return;
    const name = Object.keys(ktKb).find((n) => ktKb[n] === el);
    if (!name || !C.canWatch(name)) return;
    kt.touchedWatch = true;
    if (kt.watch.includes(name)) kt.watch = kt.watch.filter((n) => n !== name);
    else kt.watch = [...kt.watch, name].slice(-4);
    setWatch();
  });
  $("kt-wasd").onclick = () => { kt.touchedWatch = true; kt.watch = ["W", "A", "S", "D"]; setWatch(); };
  $("kt-clear").onclick = () => { kt.touchedWatch = true; kt.watch = []; setWatch(); };
  function setWatch() {
    for (const n of NAMES) ktKb[n].classList.toggle("ts-watch", kt.watch.includes(n));
    for (const n of Object.keys(kt.live)) if (!kt.watch.includes(n)) delete kt.live[n];
    paintBars();
    wantLive(kt.watch, 120);
  }
  function barHtml(name, big, color) {
    return `<div class="ts-dbar${big ? " big" : ""}" data-k="${esc(name)}"${color ? ` style="--bar:${color}"` : ""}>
      <div class="ts-dbar-top"><b>${esc(lbl(name))}</b>${big ? "" : `<button class="ts-x" title="убрать">×</button>`}</div>
      <div class="ts-dbar-mm"><span>—</span> мм</div>
      <div class="ts-shaft"><div class="ts-dfill"></div><div class="ts-act"><span></span></div><div class="ts-peak"></div></div>
      <div class="ts-pills"><span class="ts-pill held">нажата</span><span class="ts-pill sent">уходит</span></div>
    </div>`;
  }
  function paintBars() {
    const box = $("kt-bars");
    if (!kt.watch.length) {
      box.innerHTML = `<div class="ts-empty">Щёлкни клавишу на схеме — здесь появится, как глубоко она нажата прямо сейчас,
        где срабатывает (пунктир) и уходит ли в компьютер.</div>`;
      return;
    }
    box.innerHTML = kt.watch.map((n) => barHtml(n, false)).join("");
    box.querySelectorAll(".ts-x").forEach((b) => b.onclick = () => {
      const n = b.closest(".ts-dbar").dataset.k;
      kt.touchedWatch = true;
      kt.watch = kt.watch.filter((x) => x !== n);
      setWatch();
    });
    for (const n of kt.watch) paintBar(box, n, kt.live[n]);
  }
  function paintBar(box, name, v) {
    const el = [...box.querySelectorAll(".ts-dbar")].find((x) => x.dataset.k === name);
    if (!el) return;
    const act = C.actOf(cfg, name);
    const y = (um) => `${Math.min(100, Math.max(0, um / C.TRAVEL * 100))}%`;
    el.querySelector(".ts-act").style.top = y(act.um);
    el.querySelector(".ts-act span").textContent = `${mm(act.um, 1)}${act.rapid ? " RT" : ""}`;
    el.querySelector(".ts-dfill").style.height = y(v ? v.um : 0);
    el.querySelector(".ts-dbar-mm span").textContent = v ? mm(v.um) : "—";
    const pk = v && (v.peak || v.lastPeak);
    el.querySelector(".ts-peak").style.top = y(pk || 0);
    el.querySelector(".ts-peak").hidden = !pk;
    el.classList.toggle("on", !!(v && v.held));
    el.querySelector(".ts-pill.held").classList.toggle("on", !!(v && v.held));
    const sent = el.querySelector(".ts-pill.sent");
    sent.classList.toggle("on", !!(v && v.sent));
    sent.classList.toggle("drop", !!(v && v.held && !v.sent));
    sent.textContent = v && v.held && !v.sent ? "не уходит" : "уходит";
  }
  /* одна L-строка: глубина, пик текущего нажатия, нажата/уходит */
  function foldLive(map, ev) {
    const v = map[ev.name] || (map[ev.name] = { um: 0, held: false, sent: false, peak: 0, lastPeak: 0 });
    v.um = ev.um;
    v.held = ev.held;
    v.sent = ev.sent;
    if (ev.um >= 150) v.peak = Math.max(v.peak, ev.um);
    else if (v.peak) { v.lastPeak = v.peak; v.peak = 0; }
    return v;
  }
  let barRaf = 0;
  function onL(ev) {
    if (!active) return;
    if (view === "keys" && kt.watch.includes(ev.name)) {
      lastL = performance.now();
      foldLive(kt.live, ev);
      if (!barRaf) barRaf = requestAnimationFrame(() => { barRaf = 0; for (const n of kt.watch) paintBar($("kt-bars"), n, kt.live[n]); });
    } else if (view === "socd" && (ev.name === sd.a || ev.name === sd.d)) {
      lastL = performance.now();
      sdFold(ev);
    }
  }
  K.onLine((line) => {
    if (K.demo || !line.startsWith("L ")) return;
    const ev = C.parseL(line);
    if (ev) onL(ev);
  });

  /* ======================= 3. SOCD ======================= */
  const sd = { pair: 0, a: "A", d: "D", live: {}, samples: [], both: 0, drop: 0, wasBoth: false, dropped: false, game: null, raf: 0 };
  const SD_COLORS = { A: "#4f8cff", D: "#ff7a3d", both: "#b48cff" };
  function sdEnter() {
    note("sd-note", K.demo || connected() ? "" : "Подключи клавиатуру кнопкой «Кабель», «Bluetooth» или «2.4 ГГц» вверху — или открой страницу с <code>?demo</code>.");
    sdPair(sd.pair, true);
    sdLoadGame();
    sdLoop();
  }
  function sdLeave() {
    cancelAnimationFrame(sd.raf);
    sd.raf = 0;
    wantLive([]);
  }
  async function sdLoadGame() {
    const c = await loadCfg();
    if (!active || view !== "socd") return;
    if (c) sd.game = C.gameState(c.game);
    else if (!K.demo && connected()) note("sd-note", UPDATE("<code>cfg json</code>"), "warn");
    paintSdMode();
    paintSd();
  }
  function sdPair(i, entering) {
    sd.pair = i;
    [sd.a, sd.d] = PAIRS[i];
    sd.live = {};
    sd.samples = [];
    sd.both = sd.drop = 0;
    sd.wasBoth = sd.dropped = false;
    sec.querySelectorAll("#sd-pair button").forEach((b) => b.classList.toggle("on", +b.dataset.i === i));
    $("sd-bars").innerHTML = barHtml(sd.a, true, SD_COLORS.A) + barHtml(sd.d, true, SD_COLORS.D);
    $("sd-legend").innerHTML = `<span class="ts-chip" style="background:${SD_COLORS.A}"></span>${esc(lbl(sd.a))}
      <span class="ts-chip" style="background:${SD_COLORS.D}"></span>${esc(lbl(sd.d))}
      <span class="ts-chip" style="background:${SD_COLORS.both}"></span>обе <span class="ts-chip idle"></span>ни одной
      <span class="sd-leg-note">последние 4 секунды: сверху — что нажато, снизу — что ушло в компьютер</span>`;
    wantLive([sd.a, sd.d], entering ? 250 : 0);
    paintSd();
  }
  function sdFold(ev) {
    foldLive(sd.live, ev);
    const A = sd.live[sd.a] || {}, D = sd.live[sd.d] || {};
    const t = performance.now();
    sd.samples.push({ t, heldA: !!A.held, sentA: !!A.sent, heldD: !!D.held, sentD: !!D.sent });
    let cut = 0; /* держим 6 с и одну точку до окна: с неё начинается первый отрезок */
    while (cut + 1 < sd.samples.length && t - sd.samples[cut + 1].t > 6000) cut++;
    if (cut) sd.samples.splice(0, cut);
    const both = !!(A.held && D.held);
    if (both && !sd.wasBoth) { sd.both++; sd.dropped = false; }
    if (both && !sd.dropped && (!A.sent || !D.sent)) { sd.drop++; sd.dropped = true; }
    sd.wasBoth = both;
    paintSd();
  }
  function paintSdMode() {
    const g = sd.game;
    sec.querySelectorAll("#sd-mode button").forEach((b) => b.classList.toggle("on", !!g && b.dataset.m === g.socd));
    sec.querySelectorAll("#sd-desc li").forEach((li) => li.classList.toggle("on", !!g && li.dataset.m === g.socd));
    $("sd-game").hidden = !g || g.on;
  }
  function paintSd() {
    const box = $("sd-bars");
    paintBar(box, sd.a, sd.live[sd.a]);
    paintBar(box, sd.d, sd.live[sd.d]);
    const A = sd.live[sd.a] || { held: false, sent: false }, D = sd.live[sd.d] || { held: false, sent: false };
    const v = C.socdVerdict(A, D, lbl(sd.a), lbl(sd.d), sd.game || { on: true, socd: "last" });
    const el = $("sd-now");
    el.className = "sd-now " + v.tone;
    el.textContent = v.text;
    $("sd-both").textContent = sd.both;
    $("sd-drop").textContent = sd.drop;
  }
  function sdLoop() {
    cancelAnimationFrame(sd.raf);
    const tick = () => {
      if (!active || view !== "socd") { sd.raf = 0; return; }
      drawTimeline();
      sd.raf = requestAnimationFrame(tick);
    };
    sd.raf = requestAnimationFrame(tick);
  }
  function drawTimeline() {
    const cv = $("sd-canvas"), w = cv.clientWidth || 800, h = 104, dpr = window.devicePixelRatio || 1;
    if (cv.width !== Math.round(w * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); }
    const g = cv.getContext("2d");
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, w, h);
    const now = performance.now(), span = 4000, from = now - span, gut = 66;
    const x = (t) => gut + (t - from) / span * (w - gut);
    const tl = C.socdTimeline(sd.samples, from, now);
    const rows = [["нажаты", tl.held, 8], ["уходит", tl.sent, 46]], rh = 30;
    g.font = "12px -apple-system, system-ui, sans-serif";
    g.textBaseline = "middle";
    for (const [name, segs, y] of rows) {
      g.fillStyle = "#11151c";
      g.fillRect(gut, y, w - gut, rh);
      g.fillStyle = "#8b95a5";
      g.fillText(name, 4, y + rh / 2);
      for (const s of segs) {
        if (s.v === "none") continue;
        g.fillStyle = SD_COLORS[s.v];
        const x0 = x(s.t0), x1 = Math.max(x0 + 1.5, x(s.t1));
        g.fillRect(x0, y + 3, x1 - x0, rh - 6);
      }
    }
    g.strokeStyle = "#262c37";
    g.fillStyle = "#66708a";
    g.font = "11px -apple-system, system-ui, sans-serif";
    g.textBaseline = "alphabetic";
    for (let s = 0; s <= 4; s++) { /* метки секунд: −4 с … сейчас */
      const xx = gut + (w - gut) * (1 - s / 4);
      g.beginPath();
      g.moveTo(xx + 0.5, 6);
      g.lineTo(xx + 0.5, 80);
      g.stroke();
      const t = s ? `−${s} с` : "сейчас";
      g.textAlign = s ? (s === 4 ? "left" : "center") : "right";
      g.fillText(t, xx, 98);
    }
    g.textAlign = "left";
  }
  sec.querySelectorAll("#sd-pair button").forEach((b) => b.onclick = () => { if (+b.dataset.i !== sd.pair) sdPair(+b.dataset.i, false); });
  sec.querySelectorAll("#sd-mode button").forEach((b) => b.onclick = () => sdSet(`socd ${b.dataset.m}`, b.dataset.m));
  $("sd-game-on").onclick = () => sdSet("on");
  async function sdSet(arg, mode) {
    if (sd.busy || !live_ok()) return;
    sd.busy = true;
    $("sd-state").textContent = "сохраняю…";
    const wasOn = !!(sd.game && sd.game.on);
    let r;
    if (K.demo) {
      const g = Object.assign({ on: true, socd: "last" }, sd.game);
      if (arg === "on") g.on = true; else g.socd = mode;
      demoGame = (g.on ? 1 : 0) | C.SOCD_BITS[g.socd];
      if (cfg) cfg.game = demoGame;
      r = { ok: true, lines: [`game mode ${g.on ? "on" : "off"}: …; SOCD ${{ last: "last wins", deep: "the deeper wins", neutral: "neutral", off: "off" }[g.socd]}`] };
    } else r = await K.board.cmd(`game ${arg}`);
    sd.busy = false;
    const g = C.parseGameReply(r.lines);
    if (r.error || !g) {
      $("sd-state").textContent = "";
      note("sd-note", r.error ? UPDATE(mode === "deep" ? "режим «глубже побеждает» (<code>game socd deep</code>)" : `<code>game ${esc(arg)}</code>`)
        : "Клавиатура не ответила — попробуй ещё раз.", "warn");
      return;
    }
    note("sd-note", "");
    sd.game = { on: g.on, socd: g.socd || (sd.game ? sd.game.socd : "last") };
    if (cfg) cfg.game = (sd.game.on ? 1 : 0) | C.SOCD_BITS[sd.game.socd];
    if (g.on !== wasOn) { cfg = null; loadCfg().then(paintSd); } /* игровой режим меняет точки срабатывания WASD и стрелок */
    $("sd-state").textContent = arg === "on" ? "игровой режим включён" : "сохранено";
    setTimeout(() => { $("sd-state").textContent = ""; }, 2500);
    paintSdMode();
    paintSd();
  }
  window.addEventListener("resize", () => { if (active && view === "socd") drawTimeline(); });

  /* ======================= демо: виртуальный палец ======================= */
  let demoGame = 0; /* демо начинает с выключенного игрового режима: видно и подсказку, и что без него уходят обе */
  function demoCfg() {
    const set = ["W", "A", "S", "D", "Space", "Up", "Down", "Left", "Right"]; /* как game_rapid: только в игровом режиме */
    const keys = NAMES.map((n) => [n, 0, 0, 0, 0, 0, 0, 0, 0, demoGame & 1 && set.includes(n) ? 1 : 0]);
    return { v: 1, game: demoGame, first: 0, rt: 0, dz: 0, def: 2000, keys };
  }
  let seed = 7;
  const rnd = () => ((seed = (seed * 16807) % 2147483647) / 2147483647);
  const demoCal = {
    keys: null, running: false, order: [], redo: [], idx: 0, t0: 0, plan: {}, second: false,
    init() {
      this.keys = NAMES.map((n) => ({ name: n, src: 1, stock: Math.round((0.34 + rnd() * 0.1) * 65536), span: 0, seen: 0, um: 0 }));
      for (const k of this.keys) k.span = k.stock;
    },
    json() {
      if (!this.keys) this.init();
      return { ok: true, lines: [JSON.stringify({ running: this.running ? 1 : 0, keys: this.keys.map((k) => [k.name, k.src, k.span, k.seen, k.um]) })] };
    },
    start() {
      if (!this.keys) this.init();
      for (const k of this.keys) { k.seen = 0; k.um = 0; }
      this.order = NAMES.slice().sort(() => rnd() - 0.5);
      this.plan = {};
      this.order.forEach((n, i) => { /* почти все до дна; трое глубже заводской, одна мельче, две не до упора */
        this.plan[n] = i === 5 || i === 23 || i === 41 ? 1.1 + rnd() * 0.05 : i === 30 ? 0.905 : i === 12 || i === 50 ? 0.72 : 0.965 + rnd() * 0.07;
      });
      this.idx = 0;
      this.second = false;
      this.t0 = performance.now();
      this.running = true;
      return { ok: true, lines: [] };
    },
    stop() { this.running = false; for (const k of this.keys || []) k.um = 0; return { ok: true, lines: [] }; },
    apply() {
      let n = 0;
      for (const k of this.keys) if (k.seen >= C.WIN_LO && k.seen <= C.WIN_HI) { k.span = k.seen; k.src = 3; n++; }
      this.stop();
      return { ok: true, lines: [`${n} keys calibrated`, "ok saved"] };
    },
    clear() { for (const k of this.keys || []) { k.span = k.stock; k.src = 1; } return { ok: true, lines: ["ok saved"] }; },
    tick(now) { /* одна клавиша за 300 мс: вниз, у дна, вверх */
      if (!this.running) return;
      const list = this.second ? this.redo : this.order;
      if (this.idx >= list.length) {
        if (!this.second && now - this.t0 > 2500) { /* пауза — и палец дожимает те, что не до упора */
          this.second = true;
          this.idx = 0;
          this.redo = this.order.filter((n) => this.plan[n] < 0.9);
          for (const n of this.redo) this.plan[n] = 1.0;
          this.t0 = now;
        }
        return;
      }
      const ph = (now - this.t0) / 300;
      const k = this.keys.find((x) => x.name === list[this.idx]);
      if (ph >= 1) {
        k.um = 0;
        this.idx++;
        this.t0 = now;
        return;
      }
      const f = (ph < 0.35 ? ph / 0.35 : ph < 0.65 ? 1 : (1 - ph) / 0.35) * this.plan[k.name];
      k.seen = Math.max(k.seen, Math.round(f * k.span));
      k.um = C.umFromFrac(f);
    },
  };
  const demo = { timer: 0, nextKey: 0 };
  function demoStart() {
    demoStop();
    if (!K.demo) return;
    demo.timer = setInterval(() => {
      const now = performance.now();
      if (!active) return;
      if (view === "cal") demoCal.tick(now);
      if (view === "keys") demoKeys(now);
      if (view === "socd") demoSocd(now);
    }, 33);
  }
  function demoStop() { clearInterval(demo.timer); demo.timer = 0; }
  const LETTERS = NAMES.filter((n) => /^[A-Z]$/.test(n)).concat(["Space", "Space", "Backspace", "Enter", "LShift"]);
  function demoKeys(now) {
    if (now >= demo.nextKey) { /* палец печатает: чаще буквы, иногда ещё не нажатые */
      demo.nextKey = now + 160 + rnd() * 320;
      const left = NAMES.filter((n) => !kt.stat[n]);
      const k = left.length && rnd() < 0.35 ? left[Math.floor(rnd() * left.length)] : LETTERS[Math.floor(rnd() * LETTERS.length)];
      const a = C.actOf(cfg, k).um;
      ktPress({ k, c: 0, p: Math.round(2300 + rnd() * 1300), a, h: Math.round(45 + rnd() * 130), t: Math.round(now) });
    }
    kt.watch.forEach((n, i) => { /* смотрим глубину: каждая клавиша нажимается в своём ритме */
      const per = 1300 + i * 270, ph = ((now + i * 410) % per) / per, deep = Math.floor((now + i * 410) / per) % 3 === 2 ? 3600 : 2500 + i * 200;
      const um = Math.round(ph < 0.2 ? deep * Math.sin(ph / 0.2 * Math.PI / 2) : ph < 0.4 ? deep : ph < 0.6 ? deep * Math.cos((ph - 0.4) / 0.2 * Math.PI / 2) : 0);
      const v = kt.live[n], act = C.actOf(cfg, n).um;
      const held = um >= act || (!!(v && v.held) && um > act - 400);
      onL({ name: n, um, held, sent: held });
    });
  }
  /* SOCD: сценарий 6,4 с — A, потом D поверх A, отпустить A, отпустить D; затем D глубоко и A мельче, A глубже */
  const SOCD_SCRIPT = [ /* [начало, конец, клавиша, глубина мм] */
    [0, 2.2, 0, 3.0], [1.1, 2.9, 1, 2.6], [3.3, 5.6, 1, 3.4], [3.8, 5.4, 0, 2.2], [4.5, 5.4, 0, 3.55],
  ];
  const demoSd = { down: [0, 0], held: [false, false] };
  function demoSocd(now) {
    const T = (now % 6400) / 1000;
    const um = [0, 0];
    for (const [t0, t1, k, d] of SOCD_SCRIPT) {
      if (T < t0 || T > t1) continue;
      const rise = Math.min(1, (T - t0) / 0.12), fall = Math.min(1, (t1 - T) / 0.12);
      um[k] = Math.max(um[k], Math.round(d * 1000 * Math.min(rise, fall)));
    }
    const g = sd.game || C.gameState(demoGame);
    const held = um.map((u, i) => {
      const act = C.actOf(cfg, i ? sd.d : sd.a).um;
      const h = u >= act || (demoSd.held[i] && u > act - 200);
      if (h && !demoSd.held[i]) demoSd.down[i] = now;
      demoSd.held[i] = h;
      return h;
    });
    let sent = held.slice();
    if (g.on && g.socd !== "off" && held[0] && held[1]) {
      if (g.socd === "neutral") sent = [false, false];
      else if (g.socd === "deep") sent = um[0] >= um[1] ? [true, false] : [false, true];
      else sent = demoSd.down[0] > demoSd.down[1] ? [true, false] : [false, true];
    }
    const prev = [sd.live[sd.a], sd.live[sd.d]];
    [sd.a, sd.d].forEach((n, i) => {
      const p = prev[i];
      if (p && Math.abs(p.um - um[i]) < 10 && p.held === held[i] && p.sent === sent[i]) return; /* как прошивка: только изменения */
      onL({ name: n, um: um[i], held: held[i], sent: sent[i] });
    });
  }

  paintCal();
  paintKt();
  paintBars();
  paintConn();
})();
