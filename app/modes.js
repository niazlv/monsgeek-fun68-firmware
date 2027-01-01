/* keytrace module "modes" — вкладка «Режимы»: пять режимов, которые по умолчанию выключены (docs/19-cheats.md).
 * Консоль: cheat [json] | off | layout|clip|dqd|tachyon|back on|off | layout caps|ralt|switch | key NAME |
 * clip|dqd MM | tachyon 80|70|50 | forget | words clear | stats reset; назначение на клавиши: act KEY [fn] NAME|default,
 * layout json; wait MS | probe N | host en|ru — самопроверка раскладки компьютера, см. sync(). */
"use strict";
(function () {
  const K = window.keytrace;
  const HOW = {
    caps: ["Mac · файл раскладки", "Один раз поставь на Mac файл раскладки и выбери «FUN68» источником ввода. Русские буквы в нём лежат под Caps Lock, и клавиатура сама держит его в нужном положении. Обычные сочетания с Command и Control остаются латинскими."],
    ralt: ["Свой файл · правый Alt", "Для раскладки, где русские буквы лежат на третьем уровне (правый Alt, AltGr). Готовых файлов для Windows и Linux пока нет."],
    switch: ["Без файла", "Клавиатура сама нажимает системное переключение раскладки. При включении эта вкладка проверит, что оно работает и какая раскладка стоит сейчас. Если потом переключишь раскладку мышью, клавиатура поймёт это, когда ты дважды подряд нажмёшь «Не тот язык»."],
  };
  const SWITCH = { "ctrl+space": "Ctrl + Пробел", caps: "Caps Lock", "alt+shift": "Alt + Shift", "win+space": "Win (Command) + Пробел", "ctrl+shift": "Ctrl + Shift" };
  const MODES = [
    { id: "layout", act: "mode_layout", title: "Без переключения раскладки",
      lead: "Печатай по-русски и по-английски подряд. Клавиатура сама понимает, на каком языке слово, и перебирает его, если ошиблась.",
      more: "Решает по буквам слова, по соседним словам и по тому, что ты исправлял раньше. Если слово вышло не на том языке, нажми клавишу «Не тот язык»: она перевернёт последнее слово и запомнит его." },
    { id: "clip", act: "mode_clip", title: "IDCLIP · раньше точки",
      lead: "Клавиши, которые вероятно будут следующими, срабатывают почти сразу, как палец пошёл вниз.",
      more: "Если палец передумал и вернулся, не дойдя до обычной точки, буква стирается." },
    { id: "dqd", act: "mode_dqd", title: "IDDQD · защита от промаха",
      lead: "Если задел клавишу рядом с той, которую явно хотел нажать, она не сработает, пока не нажмёшь глубже.",
      more: "Работает только для маловероятной буквы по соседству с вероятной. Нарочно нажать её всё равно можно." },
    { id: "tachyon", act: "mode_tachyon", title: "Tachyon · буква раньше пальца",
      lead: "Когда следующая буква почти очевидна, она появляется до нажатия.",
      more: "Не угадал — буква стирается. Чем ниже уверенность, тем чаще угадывает и тем чаще стирает." },
    { id: "back", act: "text_back", title: "Верни, что я потерял",
      lead: "Клавиатура помнит последние 4000 символов и по одной клавише набирает последний кусок текста заново.",
      more: "Ещё одно нажатие добавляет кусок раньше. Enter никогда не нажимает. Текст лежит только в памяти клавиатуры, наружу не выводится и пропадает без питания или через полчаса простоя. Пароли она тоже запоминает, поэтому на чужом столе режим лучше выключить." },
  ];
  const ACTS = { text_fix: "Не тот язык: перевернуть слово", text_back: "Вернуть потерянный текст", mode_layout: "Вкл/выкл: без раскладки", mode_clip: "Вкл/выкл: IDCLIP",
    mode_dqd: "Вкл/выкл: IDDQD", mode_tachyon: "Вкл/выкл: Tachyon", mode_all: "Вкл/выкл: все режимы" };

  const sec = K.addTab("modes", "Режимы");
  sec.innerHTML = `
    <div class="panel md-head">
      <div><h2>Режимы</h2><p class="fk-small">Всё выключено, пока не включишь. Режимы живут в самой клавиатуре: программа нужна только для настройки, дальше они работают без неё. В игровом режиме они сами отключаются.</p></div>
      <button class="btn ghost" id="md-off">Выключить все</button>
    </div>
    <div class="panel md-mute" id="md-mute" hidden></div>
    <div class="md-list" id="md-list"></div>
    <div class="panel">
      <h2>Проба</h2>
      <p class="fk-small" id="md-sync">Напечатай здесь что-нибудь на двух языках подряд, не переключая раскладку.</p>
      <textarea id="md-try" rows="3" spellcheck="false" autocomplete="off" aria-label="Поле для пробы" placeholder="привет world как дела"></textarea>
    </div>
    <div class="panel">
      <h2>На клавиши</h2>
      <p class="fk-small">Любой режим можно включать с клавиатуры. По умолчанию не назначено ничего.</p>
      <div class="fk-chips" id="md-bound"></div>
      <div class="fk-row">
        <select class="fk-sel" id="md-act" aria-label="Действие">${Object.entries(ACTS).map(([a, t]) => `<option value="${a}">${t}</option>`).join("")}</select>
        <select class="fk-sel" id="md-key" aria-label="Клавиша"></select>
        <select class="fk-sel" id="md-layer" aria-label="Слой"><option value="fn">вместе с Fn</option><option value="main">просто нажатие</option></select>
        <button class="btn" id="md-bind">Назначить</button>
      </div>
      <p class="fk-state" id="md-state" role="status"></p>
    </div>`;
  const $ = (id) => document.getElementById(id);
  const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  const num = (v) => Number(v || 0).toLocaleString("ru-RU");
  const mm = (um) => (um / 1000).toFixed(2).replace(/0$/, "").replace(".", ",");
  $("md-key").innerHTML = K.ROWS.flat().filter(([n]) => n !== "Fn").map(([n]) => `<option value="${esc(n)}">${esc(K.label(n) || "Пробел")}</option>`).join("");

  let st = null, bound = [], busy = false, open = false, syncing = false;

  /* the demo: the same answers a keyboard gives */
  const demo = { cheats: { layout: 0, clip: 0, dqd: 0, tachyon: 0, back: 0 }, how: "caps", key: "ctrl+space", sure: 80, clip_um: 500, dqd_um: 3000, lang: "ru",
    words: 0, flips: 0, fixes: 0, known: 0, ahead: 0, hit: 0, lead_ms: 0, early: 0, cancelled: 0, early_us: 0, brushed: 0, passed: 0, kept: 0, wait: 40, host: "en", mute: "", act: [] };
  function demoCmd(line) {
    const [c, a, b, d] = line.split(" "), ok = (...lines) => ({ ok: true, lines: [...lines, "ok"] });
    if (c === "layout") return ok(JSON.stringify({ keys: demo.act.map(([k, l, n]) => [k, 0, l ? 0 : n, 0, l ? n : 0, "", ""]), actions: Object.keys(ACTS) }));
    if (c === "act") {
      const fn = b === "fn", name = fn ? d : b;
      demo.act = demo.act.filter(([k, l]) => k !== a || l !== +fn);
      if (name !== "default") demo.act.push([a, +fn, Object.keys(ACTS).indexOf(name) + 1]);
      return ok();
    }
    if (a === "json") return ok(JSON.stringify(demo));
    if (a === "off") for (const k in demo.cheats) demo.cheats[k] = 0;
    else if (b === "on" || b === "off") demo.cheats[a] = +(b === "on");
    else if (a === "layout") demo.how = b;
    else if (a === "key") demo.key = b;
    else if (a === "tachyon") demo.sure = +b;
    else if (a === "clip" || a === "dqd") demo[a + "_um"] = Math.round(+b * 1000);
    return ok();
  }
  async function cmd(line) {
    const r = K.demo ? demoCmd(line) : await K.board.cmd(line);
    if (!r || !r.ok) throw new Error((r && r.lines && r.lines.slice(-1)[0]) || line);
    return r.lines;
  }
  const json = async (line) => JSON.parse((await cmd(line)).find((l) => l.startsWith("{")) || "{}");
  const say = (t, bad) => { $("md-state").textContent = t; $("md-state").className = "fk-state" + (bad ? " bad" : ""); };

  /* Без файла раскладки клавиатура не видит, что стоит на компьютере, а страница видит: по букве, которая пришла.
   * Клавиатура печатает F, жмёт переключение, снова F... Буквы должны чередоваться. Заодно узнаём, сколько ждать. */
  const sleep = (t) => new Promise((r) => setTimeout(r, t));
  async function hear(n, wait) { /* 0 латинская, 1 русская, -1 другая; одна буква и ещё n после переключений */
    const got = [], on = (e) => {
      e.preventDefault();
      e.stopPropagation();
      if (e.code === "KeyF" && !e.repeat && !e.ctrlKey && !e.metaKey && !e.altKey) got.push(/^[а-яё]$/i.test(e.key) ? 1 : /^[a-z]$/i.test(e.key) ? 0 : -1);
    };
    $("md-try").focus({ preventScroll: true });
    window.addEventListener("keydown", on, true);
    try {
      await cmd(`cheat probe ${n}`);
      const end = Date.now() + 700 + n * (wait + 30);
      while (got.length <= n && Date.now() < end && document.hasFocus()) await sleep(10);
      await sleep(80);
    } finally { window.removeEventListener("keydown", on, true); }
    return got;
  }
  async function sync() {
    const note = (t, bad) => { $("md-sync").textContent = t; $("md-sync").classList.toggle("bad", !!bad); };
    if (K.demo || !st || st.wait === undefined || st.how !== "switch" || !st.cheats.layout || syncing) return;
    syncing = true;
    try {
      note("Проверяю переключение раскладки, не печатай пару секунд…");
      await sleep(150); /* the click is over, the field has the focus */
      let good = 0, heard = 0, other = false;
      for (const w of [40, 80, 130, 200]) {
        await cmd(`cheat wait ${w}`);
        const got = await hear(6, w);
        heard += got.length;
        other = got.includes(-1);
        if (!got.length || other) break;
        if (got.length === 7 && got.every((x, i) => !i || x !== got[i - 1])) { good = w; break; }
        await sleep(250);
      }
      if (!document.hasFocus()) return note("Проверка прервана: окно потеряло фокус. Нажми «Проверить ещё раз».", true);
      if (!heard) return note("Буквы от клавиатуры сюда не пришли: похоже, она сейчас печатает на другой компьютер. Проверку можно пройти только на нём.", true);
      if (other) return note("Нужны две раскладки: английская и русская. Сейчас переключение попадает на какую-то третью.", true);
      if (good) await cmd(`cheat wait ${Math.min(250, Math.round(good * 1.5))}`);
      await sleep(250);
      const last = (await hear(0, 0))[0];
      if (last === 0 || last === 1) await cmd(`cheat host ${last ? "ru" : "en"}`);
      if (!good) return note(`${SWITCH[st.key]} на этом компьютере раскладку не переключает. Выбери выше то сочетание, которым переключаешь её сам.`, true);
      note(`Проверено: ${SWITCH[st.key]} работает, сейчас стоит ${last ? "русская" : "английская"} раскладка. Можно печатать здесь на двух языках подряд.`);
    } catch (e) { note(e.message, true); } finally { syncing = false; await refresh(); }
  }

  function stats(id) {
    const s = st;
    if (id === "layout") return s.words ? `Слов: ${num(s.words)}. Сама сменила язык ${num(s.flips)} раз, ты поправил ${num(s.fixes)}. Помнит исправленных слов: ${num(s.known)}.` : `Помнит исправленных слов: ${num(s.known)}.`;
    if (id === "clip") return s.early ? `Раньше обычного: ${num(s.early - s.cancelled)}, в среднем на ${(s.early_us / 1000).toFixed(1).replace(".", ",")} мс. Стёрто касаний: ${num(s.cancelled)}.` : "";
    if (id === "dqd") return s.brushed ? `Задето соседних: ${num(s.brushed)}. Из них нажаты глубже нарочно: ${num(s.passed)}.` : "";
    if (id === "tachyon") return s.ahead ? `Набрано заранее: ${num(s.ahead)}, угадано ${Math.round((100 * s.hit) / s.ahead)} %, в среднем за ${num(s.lead_ms)} мс до пальца.` : "";
    return s.cheats.back ? `Сейчас помнит символов: ${num(s.kept)}.` : "";
  }
  function options(id) {
    if (id === "layout") return `
      <div class="md-opt"><span>Как русская буква попадает в компьютер</span>
        <div class="seg">${Object.entries(HOW).map(([h, [t]]) => `<button data-cmd="cheat layout ${h}" class="${st.how === h ? "on" : ""}">${t}</button>`).join("")}</div></div>
      <p class="fk-small">${HOW[st.how][1]}</p>
      <div class="md-row">
        ${st.how === "caps" ? `<a class="btn" href="FUN68.keylayout" download>Скачать раскладку для Mac</a>
        <span class="fk-small">Положи файл в «Библиотеки → Keyboard Layouts», выйди из системы и войди снова, затем добавь «FUN68» в Настройках → Клавиатура → Источники ввода.</span>` : ""}
        ${st.how === "switch" ? `<label class="md-inline">Переключение на компьютере <select class="fk-sel" data-switch>${Object.entries(SWITCH).map(([k, t]) => `<option value="${k}" ${st.key === k ? "selected" : ""}>${t}</option>`).join("")}</select></label>` : ""}
        ${st.how === "switch" && st.cheats.layout && st.wait !== undefined ? `<button class="btn ghost" data-sync>Проверить ещё раз</button>` : ""}
        ${st.known ? `<button class="btn ghost" data-cmd="cheat words clear">Забыть исправленные слова</button>` : ""}
      </div>
      ${st.cheats.layout && !bound.some((b) => b.act === "text_fix") ? `<p class="fk-small md-tip">Клавиша «Не тот язык» пока не назначена. Без неё ошибку придётся стирать руками: выбери ей место внизу, в «На клавиши».</p>` : ""}`;
    if (id === "clip" || id === "dqd") {
      const um = st[id + "_um"], [a, b] = id === "clip" ? [300, 1500] : [2000, 3400];
      return `<label class="md-opt"><span>${id === "clip" ? "Срабатывает с" : "Нарочно — глубже"} <b data-out>${mm(um)} мм</b></span>
        <input type="range" min="${a}" max="${b}" step="20" value="${um}" data-range="${id}"></label>`;
    }
    if (id === "tachyon") return `<div class="md-opt"><span>Набирать заранее при уверенности</span>
      <div class="seg">${[80, 70, 50].map((v) => `<button data-cmd="cheat tachyon ${v}" class="${st.sure === v ? "on" : ""}">${v} %</button>`).join("")}</div></div>`;
    return st.kept ? `<div class="md-row"><button class="btn ghost" data-cmd="cheat forget">Забыть текст сейчас</button></div>` : "";
  }
  function paint() {
    const mute = st && Object.values(st.cheats).some(Boolean) ? st.mute : "";
    $("md-mute").hidden = !mute;
    $("md-mute").innerHTML = mute === "game" ? `<p>Включён <b>игровой режим</b>, поэтому сейчас ни один режим не работает.</p><button class="btn" data-cmd="game off">Выключить игровой режим</button>`
      : mute ? `<p>Клавиатура в <b>безопасном режиме</b>, поэтому сейчас ни один режим не работает.</p><button class="btn" data-cmd="safe off">Выйти из безопасного режима</button>` : "";
    $("md-list").innerHTML = MODES.map((m) => {
      const on = !!(st && st.cheats[m.id]);
      return `<section class="panel md-card ${on ? "on" : ""}" data-id="${m.id}">
        <div class="md-top"><h2>${m.title}</h2>
          <label class="lt-switch"><input type="checkbox" data-mode="${m.id}" ${on ? "checked" : ""} ${st ? "" : "disabled"} aria-label="${m.title}"><span></span></label></div>
        <p class="md-lead">${m.lead}</p>
        <p class="fk-small">${m.more}</p>
        ${st ? `<div class="md-opts">${options(m.id)}</div><p class="md-stat">${stats(m.id)}</p>` : ""}
      </section>`;
    }).join("");
    $("md-bound").innerHTML = bound.map((b) => `<span class="fk-chip">${b.fn ? "Fn+" : ""}${esc(K.label(b.key) || "Пробел")} · ${ACTS[b.act]} <button data-unbind="${esc(b.key)}" data-fn="${b.fn ? 1 : 0}" aria-label="Снять">×</button></span>`).join("");
    $("md-off").disabled = $("md-bind").disabled = !st;
  }
  async function refresh() {
    if (!K.demo && (!K.board || !K.board.connected)) { st = null; bound = []; paint(); say("Подключи клавиатуру, чтобы включать режимы."); return; }
    if (busy) return;
    busy = true;
    try {
      const s = await json("cheat json"), l = await json("layout json");
      st = s;
      const name = (i) => (i ? l.actions[i - 1] : "");
      bound = l.keys.flatMap((k) => [[k[2], false], [k[4], true]].filter(([a]) => ACTS[name(a)]).map(([a, fn]) => ({ key: k[0], fn, act: name(a) })));
      say("");
    } catch (e) { st = null; bound = []; say("Режимов в этой прошивке нет: обнови её на вкладке прошивки.", true); }
    busy = false;
    paint();
  }
  async function run(line, done) {
    if (syncing) return void refresh(); /* the check types letters: nothing in between */
    try { await cmd(line); await refresh(); if (done) say(done); } catch (e) { await refresh(); say(e.message, true); }
  }
  sec.addEventListener("click", (e) => {
    const b = e.target.closest("button");
    if (!b) return;
    if (b.dataset.sync !== undefined) return void sync();
    if (b.dataset.cmd) return void run(b.dataset.cmd).then(() => { if (b.dataset.cmd === "cheat layout switch") sync(); });
    if (b.id === "md-off") return void run("cheat off", "Все режимы выключены.");
    if (b.dataset.unbind) return void run(`act ${b.dataset.unbind} ${b.dataset.fn === "1" ? "fn " : ""}default`, "Снято: клавиша снова обычная.");
    if (b.id === "md-bind") {
      const key = $("md-key").value, fn = $("md-layer").value === "fn", act = $("md-act").value;
      run(`act ${key} ${fn ? "fn " : ""}${act}`, `${fn ? "Fn+" : ""}${K.label(key) || "Пробел"}: ${ACTS[act]}.`);
    }
  });
  sec.addEventListener("input", (e) => { if (e.target.dataset.range) e.target.closest(".md-opt").querySelector("[data-out]").textContent = mm(+e.target.value) + " мм"; });
  sec.addEventListener("change", (e) => {
    const t = e.target;
    if (t.dataset.mode) run(`cheat ${t.dataset.mode} ${t.checked ? "on" : "off"}`).then(() => { if (t.dataset.mode === "layout") sync(); });
    else if (t.dataset.range) run(`cheat ${t.dataset.range} ${(+t.value / 1000).toFixed(2)}`);
    else if (t.dataset.switch !== undefined) run(`cheat key ${t.value}`).then(sync);
  });
  K.onTab((id) => { open = id === "modes"; if (open) refresh(); });
  K.onState(() => { if (open) refresh(); });
  setInterval(() => { /* the numbers grow while the user types elsewhere */
    if (open && st && !document.hidden && !K.demo && !syncing && !$("md-list").contains(document.activeElement)) refresh();
  }, 4000);
  paint();
})();
