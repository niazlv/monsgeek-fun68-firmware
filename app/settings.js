/* keytrace module "settings": per-key actuation (normal, rapid trigger, continuous rapid trigger), role (key / mouse /
 * off), deep press, advanced roles (Mod-Tap, Toggle, four-point DKS) and the game mode. Reads `cfg json`, `adv json`,
 * `profile json`; writes with `key NAME ...`, `adv NAME ...`, `game ...` (docs/11-settings.md, docs/15-advanced-keys.md).
 * Demo (?demo): the same console commands go to a small model of the firmware below; ?demo&oldfw models an old one. */
"use strict";
(function () {
  const K = window.keytrace;
  const sec = K.addTab("settings", "Настройки");
  const DEF_ACT = 2000, DEF_FIRST = 1000, DEF_RT = 200, DEF_DZ = 400, TRAVEL = 3600;
  const UNIT = 20, ACT_HYST = 400;                                  /* actuation.h: KEY_UNIT_UM, ACT_HYST_UM */
  const DKS_D1 = 1000, DKS_D2 = 3300, DKS_HYST = 200, MT_MS = 200;  /* adv.c: defaults, DKS_HYST_UM, MT_MS_DEFAULT */
  const GAME_SET = ["W", "A", "S", "D", "Space", "Up", "Down", "Left", "Right"];
  const AMBER = "#f5c542";
  const MOUSE = [["up", "курсор вверх"], ["down", "курсор вниз"], ["left", "курсор влево"], ["right", "курсор вправо"],
                 ["lclick", "левая кнопка"], ["rclick", "правая кнопка"], ["wheelup", "колесо вверх"], ["wheeldown", "колесо вниз"]];
  const MODS = [[0xE1, "Shift"], [0xE0, "Ctrl"], [0xE2, "Alt"], [0xE3, "Cmd / Win"]];
  const MODS_ALL = [[0xE0, "Ctrl"], [0xE1, "Shift"], [0xE2, "Alt"], [0xE3, "Cmd / Win"],
                    [0xE4, "Ctrl справа"], [0xE5, "Shift справа"], [0xE6, "Alt справа"], [0xE7, "Cmd справа"]];
  /* HID usage codes of the keys on the board */
  const HID = { Esc: 0x29, "1": 0x1E, "2": 0x1F, "3": 0x20, "4": 0x21, "5": 0x22, "6": 0x23, "7": 0x24, "8": 0x25,
    "9": 0x26, "0": 0x27, "-": 0x2D, "=": 0x2E, Backspace: 0x2A, Home: 0x4A, Tab: 0x2B, "[": 0x2F, "]": 0x30, "\\": 0x31,
    Delete: 0x4C, CapsLock: 0x39, ";": 0x33, "'": 0x34, Enter: 0x28, PageUp: 0x4B, ",": 0x36, ".": 0x37, "/": 0x38,
    Up: 0x52, PageDown: 0x4E, Space: 0x2C, Left: 0x50, Down: 0x51, Right: 0x4F,
    LCtrl: 0xE0, LShift: 0xE1, LAlt: 0xE2, LGui: 0xE3, RCtrl: 0xE4, RShift: 0xE5, RAlt: 0xE6 };
  for (let i = 0; i < 26; i++) HID[String.fromCharCode(65 + i)] = 0x04 + i;
  const EXTRA = []; /* not on the board: F1..F12, End, Print Screen */
  for (let i = 1; i <= 12; i++) EXTRA.push([0x39 + i, "F" + i]);
  EXTRA.push([0x4D, "End"], [0x46, "Print Screen"], [0x35, "` (тильда)"]);
  const BOARD = K.ROWS.flat().filter(([n]) => HID[n] !== undefined && HID[n] < 0xE0).map(([n]) => [HID[n], K.label(n)]);
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const optHtml = (list) => list.map(([c, t]) => `<option value="${c}">${esc(t)}</option>`).join("");
  const CODE_OPTS = `<optgroup label="Модификаторы">${optHtml(MODS_ALL)}</optgroup><optgroup label="Клавиши">${optHtml(BOARD)}</optgroup>` +
    `<optgroup label="Нет на клавиатуре">${optHtml(EXTRA)}</optgroup>`;
  const codeName = (c) => {
    if (!c) return "—";
    const m = MODS_ALL.find((x) => x[0] === c) || EXTRA.find((x) => x[0] === c);
    if (m) return m[1];
    const n = Object.keys(HID).find((k) => HID[k] === c);
    return n ? K.label(n) : "0x" + c.toString(16).toUpperCase();
  };
  const mm = (um) => (um / 1000).toFixed(2).replace(".", ",");
  const mm1 = (um) => mm(um).replace(/0$/, "");   /* 2,00 -> 2,0; 1,25 stays */
  const mmArg = (um) => (um / 1000).toFixed(2);
  const hx = (n) => "0x" + (n >>> 0).toString(16).toUpperCase().padStart(2, "0");
  const releaseOf = (act) => (act > ACT_HYST + UNIT ? act - ACT_HYST : act / 2); /* actuation.c: actuation_decide */
  /* DKS mask bits (adv.h): tap at point p (1..4) = bit 2(p-1), hold between p and p+1 (1..3) = bit 2(p-1)+1 */
  const dksBit = (kind, p) => 1 << (2 * (p - 1) + (kind === "hold" ? 1 : 0));
  const HOLD_BIT = [0, dksBit("hold", 1), dksBit("hold", 2), dksBit("hold", 3)]; /* by DKS phase 0..3 */
  const ADV_NAME = { 1: "Mod-Tap", 2: "Toggle", 3: "DKS" };

  sec.innerHTML = `
    <div class="panel">
      <div class="panel-head">
        <div class="st-head-l">
          <h2>Клавиши</h2>
          <button class="st-prof" id="st-prof" hidden title="Профили переключаются на вкладке «Профили» или Fn+Z / X / C / V на клавиатуре">
            <span class="st-prof-n" id="st-prof-n">1</span><b id="st-prof-name">—</b><span class="st-prof-note" id="st-prof-note"></span></button>
        </div>
        <div class="controls">
          <label class="st-switch" title="Нажатая на клавиатуре клавиша добавляется к выбору"><input type="checkbox" id="st-pp"><span></span>Выбор нажатием</label>
          <div class="seg" id="st-pick">
            <button data-pick="letters">Буквы</button>
            <button data-pick="game">WASD и стрелки</button>
            <button data-pick="all">Все</button>
            <button data-pick="none">Снять</button>
          </div>
        </div>
      </div>
      <p class="hint">Нажми на клавишу на схеме, чтобы её настроить; с Shift или ⌘ — добавить к выбору. На клавише сверху — где она
        срабатывает, снизу — где отпускается (↑), а у rapid trigger — шаги вниз и вверх, мм.
        <span class="st-tag rt">RT</span> rapid trigger, <span class="st-tag rt">CRT</span> непрерывный, <span class="st-tag g">G</span> — в игровом режиме,
        <span class="st-tag dks">D</span> глубокое нажатие, <span class="st-tag adv">A</span> Mod-Tap / Toggle / DKS, <span class="st-tag ms">↑</span> мышь.</p>
      <p class="hint st-pp-hint" id="st-pp-hint" hidden>Жми клавиши на самой клавиатуре: каждая добавится к выбору, когда её отпустишь.
        Пока включено, нажатия на этой странице ничего не делают. «Снять» — очистить выбор. <b id="st-pp-n"></b></p>
      <div class="kb" id="st-kb"></div>
    </div>
    <div class="st-grid">
      <div class="panel" id="st-edit">
        <div class="panel-head"><h2 id="st-title">Ничего не выбрано</h2><span class="st-save-state" id="st-state"></span></div>
        <div id="st-body" class="st-body st-disabled">
          <div class="st-cols">
            <div class="st-travel"><svg id="st-svg" viewBox="0 0 120 300" aria-label="ход клавиши"></svg>
              <div class="st-last" id="st-last">Нажми выбранную клавишу — здесь появится, как глубоко и где она сработала.</div></div>
            <div class="st-form">
              <div class="st-sec" id="st-act-sec">
                <div class="st-row"><span class="st-lbl">Срабатывание</span>
                  <div class="seg" id="st-mode"><button data-mode="0">Обычное</button><button data-mode="1">Rapid trigger</button><button data-mode="2">Непрерывный RT</button></div></div>
                <label class="st-slider"><span id="st-act-lbl">Срабатывает на</span><input type="range" id="st-act" min="100" max="3400" step="20"><b id="st-act-v"></b></label>
                <p class="hint" id="st-rel-hint"></p>
                <div id="st-rt-box">
                  <label class="st-slider"><span>Шаг вниз</span><input type="range" id="st-rtd" min="20" max="2000" step="20"><b id="st-rtd-v"></b></label>
                  <label class="st-slider"><span>Шаг вверх</span><input type="range" id="st-rtu" min="20" max="2000" step="20"><b id="st-rtu-v"></b></label>
                  <p class="hint" id="st-rt-hint"></p>
                </div>
                <p class="hint st-dim-note" id="st-act-dks">У DKS свои точки D1 и D2 (ниже) — точка срабатывания на него не влияет.</p>
              </div>
              <div class="st-sec">
                <div class="st-row"><span class="st-lbl">Что делает</span>
                  <div class="seg" id="st-role"><button data-role="0">Клавиша</button><button data-role="4">Мышь</button><button data-role="3">Выключена</button></div></div>
                <div id="st-mouse-box" class="st-row"><span class="st-lbl"></span><select id="st-mouse"></select></div>
                <p class="hint" id="st-role-note"></p>
              </div>
              <div class="st-sec" id="st-adv-sec">
                <div class="st-row"><span class="st-lbl">Продвинутая роль</span>
                  <div class="seg" id="st-adv"><button data-adv="none">Нет</button><button data-adv="mt">Mod-Tap</button><button data-adv="toggle">Toggle</button><button data-adv="dks">DKS</button></div></div>
                <p class="hint" id="st-adv-note"></p>
                <div id="st-mt-box">
                  <div class="st-row"><span class="st-lbl">Коротко нажал</span><select id="st-mt-tap"></select></div>
                  <div class="st-row"><span class="st-lbl">Держишь</span><select id="st-mt-hold"></select></div>
                  <label class="st-slider"><span>Держать дольше</span><input type="range" id="st-mt-ms" min="100" max="1000" step="10"><b id="st-mt-ms-v"></b></label>
                  <p class="hint">Отпустил быстрее и ничего не нажал между — первое; держишь дольше или нажал другую клавишу — второе (CapsLock: коротко Esc, держишь — Ctrl).</p>
                </div>
                <div id="st-tg-box">
                  <div class="st-row"><span class="st-lbl">Залипает</span><select id="st-tg-code"></select></div>
                  <p class="hint">Каждое нажатие переключает: код остаётся зажатым до следующего нажатия (бег, прицел, Shift без удержания).</p>
                </div>
                <div id="st-dk-box">
                  <label class="st-slider"><span>D1 — первая точка</span><input type="range" id="st-dk1" min="300" max="3200" step="20"><b id="st-dk1-v"></b></label>
                  <label class="st-slider"><span>D2 — у дна</span><input type="range" id="st-dk2" min="620" max="3540" step="20"><b id="st-dk2-v"></b></label>
                  <div class="dk-grid" id="st-dk-grid"></div>
                  <p class="hint">Кружок — тап (нажать и сразу отпустить) в этой точке, полоска — держать код между точками. Вверх точки
                    срабатывают на 0,2 мм выше; не дожал до D2 — сразу 1 → 4. Что сработает — видно на графике проверки ниже.</p>
                  <p class="hint st-warn" id="st-dk-warn"></p>
                </div>
              </div>
              <div class="st-sec">
                <div class="st-row"><span class="st-lbl">Глубокое нажатие</span>
                  <label class="st-switch"><input type="checkbox" id="st-dks"><span></span>вкл</label></div>
                <div id="st-dks-box">
                  <label class="st-slider"><span>Глубже чем</span><input type="range" id="st-dksd" min="1000" max="3500" step="20"><b id="st-dksd-v"></b></label>
                  <div class="st-row"><span class="st-lbl">Нажимает</span><select id="st-dksc"></select></div>
                  <p class="hint">Модификатор добавляется к самой клавише (W глубже 3 мм = Shift+W — бег в играх), другая клавиша — вместо неё.
                    Это одна точка; четыре точки и несколько кодов — DKS в «Продвинутой роли».</p>
                </div>
              </div>
              <div class="actions">
                <button class="btn primary" id="st-apply">Сохранить в клавиатуру</button>
                <button class="btn ghost" id="st-default">По умолчанию</button>
              </div>
            </div>
          </div>
          <div class="st-live">
            <div class="st-live-head">
              <span class="st-lbl">Проверка нажатием</span>
              <span class="st-live-v"><b id="lv-mm">—</b> мм</span>
              <span class="st-live-v"><b id="lv-gf">—</b> гс</span>
              <span class="st-live-state" id="lv-state">отпущена</span>
              <span class="hint st-live-hint" id="lv-hint">график последних 4 с · пунктир — где срабатывает и отпускается, глубокое нажатие</span>
            </div>
            <canvas id="lv-chart" height="130"></canvas>
            <div class="st-dks-out" id="lv-dks" hidden></div>
          </div>
        </div>
      </div>
      <div class="panel" id="st-game">
        <div class="panel-head"><h2>Игровой режим</h2><label class="st-switch"><input type="checkbox" id="g-on"><span></span>Fn+G</label></div>
        <p class="hint">W A S D, пробел и стрелки: rapid trigger и SOCD. Клавиша со своей настройкой игровым режимом не меняется.</p>
        <label class="st-slider"><span>Первое нажатие</span><input type="range" id="g-first" min="300" max="3400" step="20"><b id="g-first-v"></b></label>
        <label class="st-slider"><span>Шаг rapid trigger</span><input type="range" id="g-rt" min="20" max="2000" step="20"><b id="g-rt-v"></b></label>
        <label class="st-slider"><span>Мёртвая зона у дна</span><input type="range" id="g-dz" min="20" max="1000" step="20"><b id="g-dz-v"></b></label>
        <p class="hint">Мёртвая зона: в последних N мм хода rapid trigger не отпускает клавишу — там она отскакивает от дна.</p>
        <div class="st-row"><span class="st-lbl">SOCD</span>
          <div class="seg" id="g-socd"><button data-socd="last">Последняя</button><button data-socd="deep">Глубже</button><button data-socd="neutral">Нейтраль</button><button data-socd="off">Выкл</button></div></div>
        <p class="hint" id="g-socd-hint"></p>
        <div class="actions">
          <button class="btn primary" id="g-apply">Сохранить</button>
          <button class="btn ghost" id="g-default">1,0 / 0,20 / 0,40</button>
        </div>
      </div>
    </div>`;

  const $ = (id) => sec.querySelector("#" + id);
  const kb = K.buildKeyboard($("st-kb"));
  for (const el of Object.values(kb)) {
    const t = document.createElement("span");
    t.className = "st-tags";
    el.appendChild(t);
  }
  let cfg = null, adv = {}, advOk = false, prof = null, profOk = true, sel = [], last = {}, busy = false, ed = null;
  let pressPick = false;

  /* ---- the console: the keyboard, or the demo model ---- */
  const cmd = (text) => (K.demo ? Promise.resolve(demoCmd(text)) : K.board.cmd(text));
  const jsonOf = (r) => {
    const l = r && (r.lines || []).find((x) => x.startsWith("{"));
    try { return l ? JSON.parse(l) : null; } catch (e) { return null; }
  };
  function stateMsg(text, bad) {
    const el = $("st-state");
    el.textContent = text || "";
    el.classList.toggle("bad", !!bad);
  }

  /* ---- reading ---- */
  async function load() {
    if (!K.demo && (!K.board || !K.board.connected)) return;
    const j = jsonOf(await cmd("cfg json"));
    if (!j || !Array.isArray(j.keys)) { stateMsg("прошивка не знает cfg json — обнови прошивку", true); return; }
    cfg = j;
    const ja = jsonOf(await cmd("adv json"));
    advOk = !!(ja && Array.isArray(ja.adv));
    adv = {};
    if (advOk) for (const a of ja.adv) adv[a[0]] = a;
    await loadProfile();
    paint();
  }
  async function loadProfile() {
    const p = jsonOf(await cmd("profile json"));
    profOk = !!(p && Array.isArray(p.profiles));
    prof = profOk ? { active: p.active, name: (p.profiles[p.active] || {}).name || `Профиль ${p.active + 1}` } : null;
    paintProfile();
  }
  const byName = (n) => cfg && cfg.keys.find((k) => k[0] === n);
  const advType = (k) => (adv[k[0]] ? adv[k[0]][1] : k[12] || 0);
  const ownCode = (name) => { const k = byName(name); return (k && k[13]) || HID[name] || 0; };
  function eff(k) { /* what the key really does now: [mode 0/1/2, act_um, rtd, rtu] */
    if (k[9]) return [1, cfg.first || DEF_FIRST, cfg.rt || DEF_RT, cfg.rt || DEF_RT];
    if (k[2]) return [k[2], k[1] || DEF_FIRST, k[3] || DEF_RT, k[4] || DEF_RT];
    return [0, k[1] || DEF_ACT, 0, 0];
  }
  function advTitle(name) {
    const a = adv[name];
    if (!a) return "продвинутая роль";
    if (a[1] === 1) return `Mod-Tap: коротко — ${codeName(a[2])}, держишь — ${codeName(a[3])} (${a[4] ? a[4] * 10 : MT_MS} мс)`;
    if (a[1] === 2) return `Toggle: ${a[2] ? codeName(a[2]) : "сама клавиша"}`;
    const codes = [5, 6, 7, 8].filter((i) => a[i]).map((i) => codeName(a[i]));
    return `DKS ${mm(a[2] ? a[2] * UNIT : DKS_D1)} / ${mm(a[3] ? a[3] * UNIT : DKS_D2)} мм: ${codes.join(", ")}`;
  }

  /* ---- painting ---- */
  function capNums(k) { /* top: where it presses (first point); bottom: where it lets go, or the rapid trigger steps */
    if (k[5] === 3) return "выкл";
    if (k[5] === 4 || k[5] === 1 || k[5] === 2) return "";
    const a = adv[k[0]];
    if (a && a[1] === 3)
      return `<b class="adv"><span class="st-pfx">D1 </span>${mm1(a[2] ? a[2] * UNIT : DKS_D1)}</b><i class="adv"><span class="st-pfx">D2 </span>${mm1(a[3] ? a[3] * UNIT : DKS_D2)}</i>`;
    const [mode, act, rtd, rtu] = eff(k);
    return mode ? `<b>${mm1(act)}</b><i class="rt st-step">↓${mm1(rtd)}</i><i class="rt st-step">↑${mm1(rtu)}</i>` : `<b>${mm1(act)}</b><i>↑${mm1(releaseOf(act))}</i>`;
  }
  function capTitle(k) { /* the whole story on hover: small keycaps show only part of it */
    const name = K.label(k[0]), a = adv[k[0]], at = advType(k), parts = [];
    if (k[5] === 3) parts.push("выключена");
    else if (k[5] === 4) parts.push("мышь: " + (MOUSE[k[6]] || ["", "?"])[1]);
    else if (k[5] === 1 || k[5] === 2) parts.push(k[5] === 1 ? "ось геймпада" : "нота MIDI");
    else if (at === 3) parts.push(a ? advTitle(k[0]) : "DKS");
    else {
      const [mode, act, rtd, rtu] = eff(k);
      parts.push(mode ? `${k[9] ? "игровой режим, " : ""}${mode === 2 ? "непрерывный " : ""}rapid trigger: первое нажатие ${mm(act)} мм, шаг вниз ${mm(rtd)}, вверх ${mm(rtu)}`
        : `срабатывает на ${mm(act)} мм, отпускается на ${mm(releaseOf(act))}`);
    }
    if (k[7]) parts.push(`глубже ${mm(k[7])} — ${codeName(k[8])}`);
    if (at && at !== 3) parts.push(a ? advTitle(k[0]) : ADV_NAME[at] || "продвинутая роль");
    return `${name}: ${parts.join("; ")}`;
  }
  function paint() {
    if (!cfg) return;
    for (const k of cfg.keys) {
      const el = kb[k[0]];
      if (!el) continue;
      const [mode, act] = eff(k);
      const t = Math.min(1, Math.max(0, (act - 100) / 3300));
      el.style.background = K.rgb(K.mix([28, 48, 92], [36, 40, 52], t));
      el.querySelector(".num").innerHTML = capNums(k);
      el.title = capTitle(k);
      const tags = [], at = advType(k);
      if (mode) tags.push(k[9] ? `<i class="st-tag g" title="игровой режим: rapid trigger">G</i>` :
        mode === 2 ? `<i class="st-tag rt" title="непрерывный rapid trigger">CRT</i>` : `<i class="st-tag rt" title="rapid trigger">RT</i>`);
      if (k[7]) tags.push(`<i class="st-tag dks" title="глубокое нажатие: глубже ${mm(k[7])} мм — ${esc(codeName(k[8]))}">D</i>`);
      if (at) tags.push(`<i class="st-tag adv" title="${esc(advTitle(k[0]))}">A</i>`);
      if (k[5] === 4) tags.push(`<i class="st-tag ms" title="мышь: ${(MOUSE[k[6]] || ["", ""])[1]}">${["↑", "↓", "←", "→", "Л", "П", "⇡", "⇣"][k[6]] || "M"}</i>`);
      if (k[5] === 1 || k[5] === 2) tags.push(`<i class="st-tag ms">${k[5] === 1 ? "pad" : "midi"}</i>`);
      const tg = el.querySelector(".st-tags");
      tg.innerHTML = tags.join("");
      tg.classList.toggle("st-many", tags.length > 2);
      el.classList.toggle("st-sel", sel.includes(k[0]));
      el.classList.toggle("st-off", k[5] === 3);
    }
    const g = cfg;
    $("g-on").checked = !!(g.game & 1);
    setSlider("g-first", g.first || DEF_FIRST);
    setSlider("g-rt", g.rt || DEF_RT);
    setSlider("g-dz", g.dz || DEF_DZ);
    segOn("g-socd", g.game & 4 ? "off" : g.game & 2 ? "neutral" : g.game & 8 ? "deep" : "last");
    syncGame();
    paintPick();
    paintProfile();
    fillForm();
  }
  function paintProfile() {
    const el = $("st-prof");
    if (!cfg && !prof) { el.hidden = true; return; }
    el.hidden = false;
    const n = prof ? prof.active : cfg && cfg.profile !== undefined ? cfg.profile : null;
    $("st-prof-n").textContent = n === null ? "?" : String(n + 1);
    $("st-prof-name").textContent = prof ? prof.name : n === null ? "профиль" : `Профиль ${n + 1}`;
    $("st-prof-note").textContent = prof ? "сменить — вкладка «Профили» или Fn+Z/X/C/V" : "профили — обнови прошивку";
  }
  function paintPick() {
    $("st-pp-hint").hidden = !pressPick;
    $("st-pp-n").textContent = sel.length ? `Выбрано: ${sel.length}.` : "Пока ничего не выбрано.";
  }
  function setSlider(id, v) { $(id).value = v; $(id + "-v").textContent = mm(+v) + " мм"; }
  function segOn(id, val) {
    sec.querySelectorAll(`#${id} button`).forEach((b) => b.classList.toggle("on", Object.values(b.dataset)[0] === String(val)));
  }
  const segVal = (id) => { const b = sec.querySelector(`#${id} button.on`); return b ? Object.values(b.dataset)[0] : null; };
  function setCode(el, code) { /* a select of key codes: pick `code`, adding it if it is not in the list */
    el.value = String(code);
    if (el.value !== String(code)) { el.add(new Option(codeName(code), code)); el.value = String(code); }
  }

  function fillForm() {
    const body = $("st-body");
    if (!sel.length || !cfg) {
      $("st-title").textContent = "Ничего не выбрано";
      body.classList.add("st-disabled");
      ed = null;
      drawTravel(null);
      return;
    }
    body.classList.remove("st-disabled");
    $("st-title").textContent = sel.length === 1 ? `Клавиша ${K.label(sel[0])}` :
      `${sel.length} ${plural(sel.length, "клавиша", "клавиши", "клавиш")}: ${sel.slice(0, 8).map(K.label).join(", ")}${sel.length > 8 ? "…" : ""}`;
    const k = byName(sel[0]);
    const [mode, act, rtd, rtu] = k[9] ? [0, k[1] || DEF_ACT, DEF_RT, DEF_RT] : eff(k);
    segOn("st-mode", mode);
    setSlider("st-act", act);
    setSlider("st-rtd", rtd || DEF_RT);
    setSlider("st-rtu", rtu || DEF_RT);
    segOn("st-role", k[5] === 4 ? 4 : k[5] === 3 ? 3 : 0);
    const ms = $("st-mouse");
    if (!ms.options.length) for (const [v, t] of MOUSE) ms.add(new Option(t, v));
    ms.selectedIndex = k[5] === 4 ? k[6] : 0;
    $("st-dks").checked = !!k[7];
    setSlider("st-dksd", k[7] || 3000);
    const dc = $("st-dksc");
    if (!dc.options.length) {
      const og = (label, list) => { const g = document.createElement("optgroup"); g.label = label; for (const [c, t] of list) g.appendChild(new Option(t, c)); dc.appendChild(g); };
      og("Вместе с клавишей", MODS);
      og("Вместо неё", BOARD);
      og("Нет на клавиатуре", EXTRA);
    }
    setCode(dc, k[8] || 0xE1);
    const at = advType(k);
    $("st-role-note").textContent = at && sel.length === 1 ? `Сейчас у клавиши продвинутая роль (${ADV_NAME[at] || "?"}): свой код ${K.label(sel[0])} она не шлёт.` :
      k[5] === 1 || k[5] === 2 ? "Сейчас это ось геймпада или нота MIDI (настраивается в консоли); «Клавиша» вернёт обычную." :
      k[9] ? "В игровом режиме эта клавиша работает по настройкам блока «Игровой режим», пока ей не задать свою." : "";
    /* advanced role: one key at a time */
    ed = sel.length === 1 && advOk && sel[0] !== "Fn" ? edFromAdv(sel[0], adv[sel[0]]) : null;
    resetDksSim();
    fillAdv();
    sync();
  }
  function fillAdv() {
    const tap = $("st-mt-tap"), hold = $("st-mt-hold"), tg = $("st-tg-code");
    if (!tap.options.length) {
      tap.innerHTML = CODE_OPTS;
      hold.innerHTML = CODE_OPTS;
      tg.innerHTML = `<option value="0">сама клавиша</option>` + CODE_OPTS;
    }
    if (!ed) return;
    tg.options[0].textContent = `сама клавиша (${K.label(sel[0])})`;
    segOn("st-adv", ed.type);
    setCode(tap, ed.tap);
    setCode(hold, ed.hold);
    setCode(tg, ed.code);
    $("st-mt-ms").value = ed.ms;
    $("st-dk1").value = ed.d1;
    $("st-dk2").value = ed.d2;
    renderDks();
  }
  function plural(n, a, b, c) { const m = n % 10, h = n % 100; return m === 1 && h !== 11 ? a : m >= 2 && m <= 4 && (h < 10 || h >= 20) ? b : c; }
  function sync() { /* show/hide parts after a control changed, redraw the travel */
    const mode = +segVal("st-mode"), rapid = mode >= 1, act = +$("st-act").value;
    $("st-rt-box").style.display = rapid ? "" : "none";
    $("st-act").min = rapid ? 300 : 100;
    $("st-act-lbl").textContent = rapid ? "Первое нажатие" : "Срабатывает на";
    $("st-rel-hint").textContent = rapid ? "" : `Отпускается на ${mm(releaseOf(act))} мм — на 0,4 мм выше, чтобы не дребезжала${act <= ACT_HYST + UNIT ? " (у такой мелкой точки — на половине)" : ""}.`;
    $("st-rel-hint").style.display = rapid ? "none" : "";
    $("st-rt-hint").textContent = mode === 2
      ? "Непрерывный: после первого нажатия rapid trigger работает до самого верха — клавиша снова нажимается, пройдя вниз «шаг вниз», где бы ни была, пока не вернётся наверх (выше 0,15 мм). Обычный rapid trigger выключается, когда клавиша поднялась выше первой точки."
      : "Rapid trigger: после первого нажатия клавиша отпускается, как только палец пошёл вверх на «шаг вверх», и снова нажимается, пройдя вниз «шаг вниз», — где бы она ни была (пока не поднялась выше первой точки).";
    $("st-mouse-box").style.display = segVal("st-role") === "4" ? "" : "none";
    $("st-dks-box").style.display = $("st-dks").checked ? "" : "none";
    for (const id of ["st-act", "st-rtd", "st-rtu", "st-dksd"]) $(id + "-v").textContent = mm(+$(id).value) + " мм";
    syncAdv();
    drawTravel(sel[0]);
  }
  function syncAdv() {
    const box = $("st-adv-sec"), note = $("st-adv-note");
    const type = ed ? ed.type : "none";
    box.classList.toggle("st-locked", !ed);
    for (const [id, t] of [["st-mt-box", "mt"], ["st-tg-box", "toggle"], ["st-dk-box", "dks"]]) $(id).style.display = type === t ? "" : "none";
    $("st-act-sec").classList.toggle("st-dim", type === "dks");
    if (!ed) {
      segOn("st-adv", sel.length === 1 && advOk ? "none" : "");
      note.textContent = sel.length > 1 ? "Только для одной клавиши — выбери одну." : !advOk ? "Прошивка не знает продвинутые клавиши — обнови прошивку." :
        sel[0] === "Fn" ? "У Fn нет своего кода — продвинутая роль для неё недоступна." : "";
      return;
    }
    note.textContent = type === "none" ? "Mod-Tap — разное на «коротко» и «держишь», Toggle — залипание, DKS — до четырёх кодов по глубине нажатия."
      : `С продвинутой ролью клавиша свой код (${K.label(sel[0])}) не шлёт — только то, что задано здесь.`;
    $("st-mt-ms-v").textContent = `${ed.ms} мс`;
    $("st-dk1-v").textContent = mm(ed.d1) + " мм";
    $("st-dk2-v").textContent = mm(ed.d2) + " мм";
    const empty = ed.rows.filter((r) => !r.mask).length, valid = ed.rows.filter((r) => r.mask).length;
    $("st-dk-warn").textContent = !valid ? "Отметь хотя бы одну точку или полоску — иначе DKS не сохранится." :
      empty ? `${empty === 1 ? "Строка" : "Строки"} без отметок не сохранится.` : "";
  }
  function syncGame() {
    const s = segVal("g-socd");
    $("g-socd-hint").textContent = "A и D вместе (W/S, ←/→, ↑/↓): " + ({ last: "побеждает нажатая позже.", deep: "из пары побеждает нажатая глубже.",
      neutral: "ни одна — стоишь на месте.", off: "обе нажаты, как есть." }[s] || "");
  }

  /* ---- the advanced role editor: Mod-Tap, Toggle, DKS (adv json: [name,type,a,b,ms10,c0..c3,m0..m3]) ---- */
  function edFromAdv(name, a) {
    const own = ownCode(name);
    const e = { type: "none", tap: own || 0x29, hold: 0xE0, ms: MT_MS, code: 0, d1: DKS_D1, d2: DKS_D2,
                rows: [{ code: own || 0x04, mask: dksBit("hold", 1) }] };
    if (!a || !a[1]) return e;
    if (a[1] === 1) Object.assign(e, { type: "mt", tap: a[2], hold: a[3], ms: a[4] ? a[4] * 10 : MT_MS });
    if (a[1] === 2) Object.assign(e, { type: "toggle", code: a[2] });
    if (a[1] === 3) Object.assign(e, { type: "dks", d1: a[2] ? a[2] * UNIT : DKS_D1, d2: a[3] ? a[3] * UNIT : DKS_D2,
      rows: [0, 1, 2, 3].filter((i) => a[5 + i]).map((i) => ({ code: a[5 + i], mask: a[9 + i] })) });
    return e;
  }
  function advCmd(name, e) { /* the one console command for the editor state; null = nothing valid to send */
    if (!e || e.type === "none") return `adv ${name} off`;
    if (e.type === "mt") return `adv ${name} mt ${hx(e.tap)} ${hx(e.hold)} ${e.ms}`;
    if (e.type === "toggle") return e.code ? `adv ${name} toggle ${hx(e.code)}` : `adv ${name} toggle`;
    const rows = e.rows.filter((r) => r.code > 0 && r.mask > 0 && r.mask < 128).slice(0, 4);
    if (!rows.length) return null;
    return `adv ${name} dks ${mmArg(e.d1)} ${mmArg(e.d2)} ` + rows.map((r) => `${hx(r.code)}:${hx(r.mask)}`).join(" ");
  }
  function renderDks() {
    if (!ed) return;
    const pts = [["1", "↓ " + mm(ed.d1)], ["2", "дно " + mm(ed.d2)], ["3", "↑ " + mm(ed.d2 - DKS_HYST)], ["4", "↑ " + mm(Math.max(0, ed.d1 - DKS_HYST))]];
    let s = `<div class="dk-row dk-head"><span class="dk-h">Код</span><div class="dk-track">` +
      pts.map(([n, t], i) => `<span class="dk-pl"><b>${n}</b>${t}</span>${i < 3 ? "<i></i>" : ""}`).join("") + `</div><span></span></div>`;
    ed.rows.forEach((r, ri) => {
      s += `<div class="dk-row${r.mask ? "" : " dk-empty"}" title="маска ${hx(r.mask)}"><select class="dk-code" data-row="${ri}">${CODE_OPTS}</select><div class="dk-track">`;
      for (let b = 0; b < 7; b++) {
        const on = r.mask & (1 << b) ? " on" : "";
        s += b % 2 === 0 ? `<button class="dk-dot${on}" data-row="${ri}" data-bit="${b}" title="тап в точке ${b / 2 + 1}"></button>`
          : `<button class="dk-bar${on}" data-row="${ri}" data-bit="${b}" title="держать между точками ${(b + 1) / 2} и ${(b + 3) / 2}"></button>`;
      }
      s += `</div><button class="dk-del" data-row="${ri}" title="убрать код">×</button></div>`;
    });
    if (ed.rows.length < 4) s += `<button class="dk-add" data-add="1">+ код</button>`;
    const g = $("st-dk-grid");
    g.innerHTML = s;
    g.querySelectorAll("select.dk-code").forEach((el) => setCode(el, ed.rows[+el.dataset.row].code));
  }
  $("st-dk-grid").addEventListener("click", (ev) => {
    const t = ev.target.closest("button");
    if (!t || !ed) return;
    if (t.dataset.bit !== undefined) {
      const r = ed.rows[+t.dataset.row];
      r.mask ^= 1 << +t.dataset.bit;
      t.classList.toggle("on", !!(r.mask & (1 << +t.dataset.bit)));
      t.closest(".dk-row").classList.toggle("dk-empty", !r.mask);
      t.closest(".dk-row").title = "маска " + hx(r.mask);
    } else if (t.classList.contains("dk-del")) {
      ed.rows.splice(+t.dataset.row, 1);
      renderDks();
    } else if (t.dataset.add) {
      const used = ed.rows.map((r) => r.code), code = [0xE1, 0xE0, 0xE2, ownCode(sel[0]) || 0x2C].find((c) => !used.includes(c)) || 0xE1;
      ed.rows.push({ code, mask: dksBit("hold", 2) });
      renderDks();
    }
    syncAdv();
  });
  $("st-dk-grid").addEventListener("change", (ev) => {
    const s = ev.target.closest("select.dk-code");
    if (s && ed) { ed.rows[+s.dataset.row].code = +s.value; syncAdv(); }
  });
  function advInput(ev) {
    if (!ed) return;
    const id = ev.target.id;
    if (id === "st-mt-tap") ed.tap = +ev.target.value;
    if (id === "st-mt-hold") ed.hold = +ev.target.value;
    if (id === "st-tg-code") ed.code = +ev.target.value;
    if (id === "st-mt-ms") ed.ms = +ev.target.value;
    if (id === "st-dk1" || id === "st-dk2") { /* D2 > D1 + 0,3 (the firmware refuses less): the other one moves */
      let d1 = +$("st-dk1").value, d2 = +$("st-dk2").value;
      if (d2 < d1 + 320) { if (id === "st-dk1") d2 = Math.min(3540, d1 + 320); else d1 = Math.max(300, d2 - 320); }
      $("st-dk1").value = d1;
      $("st-dk2").value = d2;
      ed.d1 = +$("st-dk1").value;
      ed.d2 = +$("st-dk2").value;
      resetDksSim();
      renderDks();
    }
    syncAdv();
    drawTravel(sel[0]);
  }
  for (const id of ["st-mt-tap", "st-mt-hold", "st-tg-code", "st-mt-ms", "st-dk1", "st-dk2"]) $(id).addEventListener("input", advInput);

  /* the key's travel, top to bottom: actuation and release, rapid trigger steps, deep press, DKS points, dead zone,
   * the last real press */
  function drawTravel(name) {
    const svg = $("st-svg"), H = 260, top = 20, y = (um) => top + um / TRAVEL * H;
    let s = `<rect x="38" y="${top}" width="44" height="${H}" rx="8" class="st-shaft"/>`;
    for (let um = 0; um <= TRAVEL; um += 400)
      s += `<line x1="84" x2="90" y1="${y(um)}" y2="${y(um)}" class="st-tick"/><text x="94" y="${y(um) + 3.5}" class="st-tickt">${(um / 1000).toFixed(1).replace(".", ",")}</text>`;
    if (name && cfg) {
      const mode = +segVal("st-mode"), rapid = mode >= 1, act = +$("st-act").value, dks = ed && ed.type === "dks";
      if (dks) { /* the DKS points take over: down through D1 and D2, up 0,2 mm higher */
        s += `<rect x="38" y="${y(ed.d1)}" width="44" height="${(ed.d2 - ed.d1) / TRAVEL * H}" class="st-dk-zone"/>`;
        for (const [d, n] of [[ed.d1, "D1"], [ed.d2, "D2"]])
          s += `<line x1="30" x2="90" y1="${y(d)}" y2="${y(d)}" class="st-dkl"/><text x="2" y="${y(d) - 2}" class="st-dkt">${n}</text><text x="2" y="${y(d) + 9}" class="st-dkt">${mm(d)}</text>`;
      } else {
        s += `<rect x="38" y="${y(act)}" width="44" height="${H - act / TRAVEL * H}" rx="0" class="st-pressed"/>`;
        if (mode === 2) s += `<rect x="38" y="${y(150)}" width="44" height="${(act - 150) / TRAVEL * H}" class="st-cont"/>`;
        s += `<line x1="30" x2="90" y1="${y(act)}" y2="${y(act)}" class="st-act"/><text x="4" y="${y(act) + 4}" class="st-actt">${mm(act)}</text>`;
        if (!rapid) {
          const rel = releaseOf(act);
          s += `<line x1="34" x2="86" y1="${y(rel)}" y2="${y(rel)}" class="st-rel"/><text x="4" y="${y(rel) + (act - rel < 300 ? -3 : 4)}" class="st-relt">↑${mm(rel)}</text>`;
        }
      }
      if (rapid && !dks) {
        const dz = cfg.dz || DEF_DZ;
        s += `<rect x="38" y="${y(TRAVEL - dz)}" width="44" height="${dz / TRAVEL * H}" class="st-dz"/>`;
        const d = +$("st-rtd").value, u = +$("st-rtu").value, mid = Math.min(TRAVEL - 200, act + 900);
        s += `<path d="M 60 ${y(mid)} L 60 ${y(mid - u)}" class="st-up"/><path d="M 60 ${y(mid)} L 60 ${y(mid + d)}" class="st-down"/>`;
        s += `<circle cx="60" cy="${y(mid)}" r="3" class="st-mid"/>`;
      }
      if ($("st-dks").checked) {
        const dd = +$("st-dksd").value;
        s += `<line x1="30" x2="90" y1="${y(dd)}" y2="${y(dd)}" class="st-dksl"/><text x="4" y="${y(dd) + 4}" class="st-dkst">${mm(dd)}</text>`;
      }
      if (live.um !== null && liveKey === name) { /* the key right now: the cap goes down the shaft */
        s += `<rect x="40" y="${top + 2}" width="40" height="${Math.max(3, live.um / TRAVEL * H - 2)}" rx="6" class="st-live-fill${live.held ? " on" : ""}"/>`;
        s += `<line x1="34" x2="86" y1="${y(live.um)}" y2="${y(live.um)}" class="st-live-line${live.held ? " on" : ""}"/>`;
      }
      const e = last[name];
      if (e) {
        s += `<circle cx="60" cy="${y(e.p)}" r="5" class="st-peak"/>`;
        if (e.a) s += `<circle cx="60" cy="${y(e.a)}" r="3.5" class="st-at"/>`;
      }
    }
    s += `<text x="60" y="13" class="st-cap">верх</text><text x="60" y="${top + H + 14}" class="st-cap">дно 3,6</text>`;
    svg.innerHTML = s;
    const e = name && last[name];
    $("st-last").innerHTML = e ? `Последнее нажатие: до <b>${mm(e.p)} мм</b>, сработала на <b>${mm(e.a)}</b>, держал <b>${e.h} мс</b>${e.p >= 3300 ? " — в упор" : ""}.`
      : "Нажми выбранную клавишу — здесь появится, как глубоко и где она сработала.";
  }

  /* ---- writing: only what differs, `key all` when everything is selected ---- */
  function want() {
    const mode = +segVal("st-mode");
    return { mode, rapid: mode >= 1, act: +$("st-act").value, rtd: +$("st-rtd").value, rtu: +$("st-rtu").value, role: +segVal("st-role"),
             mouse: $("st-mouse").selectedIndex, dks: $("st-dks").checked, dksd: +$("st-dksd").value, dksc: +$("st-dksc").value,
             adv: ed ? JSON.parse(JSON.stringify(ed)) : undefined };
  }
  /* (name, wanted, current cfg tuple or null, current adv json entry) -> console commands. `wanted`: mode 0 normal /
   * 1 rapid / 2 continuous (or the old rapid: bool), act, rtd, rtu (um), role 0/3/4, mouse, dks, dksd, dksc, and adv =
   * {type: none|mt|toggle|dks, tap, hold, ms, code, d1, d2, rows: [{code, mask}]} for one key (undefined = leave it). */
  function cmdsFor(name, wanted, k, a) {
    const w = Object.assign({ act: DEF_ACT, rtd: DEF_RT, rtu: DEF_RT, role: 0, mouse: 0, dks: false, dksd: 3000, dksc: 0xE1 }, wanted);
    const out = [], q = (s) => out.push(`key ${name} ${s}`);
    const mode = w.mode !== undefined && w.mode !== null ? +w.mode : w.rapid ? 1 : 0, cur = k ? k[2] : -1;
    if (mode >= 1) {
      /* `rt` and `first` both switch the key to plain rapid trigger; `cont` keeps the steps and the first point, so it
       * goes last (key_apply in examples/08_wireless/main.c) */
      let sent = false;
      if (!k || !cur || (k[3] || DEF_RT) !== w.rtd || (k[4] || DEF_RT) !== w.rtu) { q(`rt ${mmArg(w.rtd)} ${mmArg(w.rtu)}`); sent = true; }
      if (!k || !cur || (k[1] || DEF_FIRST) !== w.act || (mode === 1 && cur === 2 && !sent)) { q(`first ${mmArg(w.act)}`); sent = true; }
      if (mode === 2 && (sent || cur !== 2)) q("cont");
    } else if (w.act === DEF_ACT) {
      if (!k || cur || k[1]) q("normal"); /* act 0 keeps the key in the game mode set */
    } else if (!k || cur || k[1] !== w.act) {
      q(`act ${mmArg(w.act)}`);
    }
    const role = w.role === 4 ? `mouse ${MOUSE[w.mouse][0]}` : w.role === 3 ? "off" : "hid";
    if (!k || k[5] !== w.role || (w.role === 4 && k[6] !== w.mouse)) q(role);
    if (w.dks && (!k || k[7] !== w.dksd || k[8] !== w.dksc)) q(`dks ${mmArg(w.dksd)} 0x${w.dksc.toString(16)}`);
    if (!w.dks && (!k || k[7])) q("dks off");
    if (w.adv && name !== "all") {
      const want = advCmd(name, w.adv);
      const have = a ? advCmd(name, edFromAdv(name, a)) : k && k[12] ? null : `adv ${name} off`;
      if (want && want !== have) out.push(want);
    }
    return out;
  }
  async function send(list) { /* -> null when all went, or the message why not */
    for (let i = 0; i < list.length; i++) {
      stateMsg(`сохраняю ${i + 1} из ${list.length}…`);
      const r = await cmd(list[i]);
      if (r.ok || (r.lines || []).some((l) => /^ok\b/.test(l))) continue;
      if (typeof r.error === "string") /* an old firmware does not know the command */
        return `клавиатура не приняла «${list[i]}» — ${/flash/.test(r.error) ? "не записалось во флеш" : "обнови прошивку"}`;
      if (!K.demo && !K.board.connected) return "клавиатура отключилась";
      /* no answer in time (`ok saved` replies): carry on, load() shows what the keyboard really has */
    }
    return null;
  }
  async function profileStill() { /* Fn+Z/X/C/V switched the profile under us: the screen is stale, do not diff */
    if (K.demo || !profOk) return true;
    const before = prof && prof.active;
    await loadProfile();
    if (!prof || prof.active === before) return true;
    await load();
    stateMsg(`на клавиатуре сменился профиль — теперь «${prof.name}», настройки перечитаны; проверь и сохрани ещё раз`, true);
    return false;
  }
  function isDefault(n) { const k = byName(n); return k && k.slice(1, 9).every((v) => !v) && !advType(k); }
  async function apply(reset) {
    if (busy || !sel.length || !cfg) return;
    const w = want(), all = sel.length === cfg.keys.length;
    if (!reset && w.adv && w.adv.type === "dks" && !advCmd(sel[0], w.adv)) { stateMsg("DKS: отметь хотя бы одну точку или полоску", true); return; }
    busy = true;
    try {
      if (!(await profileStill())) return;
      let list = [];
      if (reset) {
        list = all ? ["key all default"] : sel.map((n) => `key ${n} default`);
        if (advOk) for (const n of sel) if (advType(byName(n))) list.push(`adv ${n} off`);
      } else if (all) list = cmdsFor("all", w, null);
      else for (const n of sel) list.push(...cmdsFor(n, w, byName(n), adv[n]));
      if (!list.length) { stateMsg("ничего не изменилось"); return; }
      const why = await send(list);
      const keep = [...sel];
      await load();
      if (why) return stateMsg(why, true);
      const left = reset ? keep.filter((n) => !isDefault(n)) :
        keep.flatMap((n) => cmdsFor(n, all ? Object.assign({}, w, { adv: undefined }) : w, byName(n), adv[n]));
      if (left.length) stateMsg(`клавиатура не подтвердила: ${reset ? left.join(", ") : "«" + left[0] + "»"}${left.length > 1 && !reset ? " и ещё " + (left.length - 1) : ""}`, true);
      else stateMsg(K.demo ? "демо: сохранено бы в клавиатуру" : "сохранено во флеш");
    } finally {
      busy = false;
    }
  }
  async function applyGame(reset) {
    if (busy || !cfg) return;
    busy = true;
    try {
      const f = reset ? DEF_FIRST : +$("g-first").value, r = reset ? DEF_RT : +$("g-rt").value, z = reset ? DEF_DZ : +$("g-dz").value;
      const socd = segVal("g-socd"), on = $("g-on").checked;
      const list = [`game first ${mmArg(f)}`, `game rt ${mmArg(r)}`, `game dz ${mmArg(z)}`, `game socd ${socd}`, on ? "game on" : "game off"];
      const why = await send(list);
      await load();
      if (why) return stateMsg(why, true);
      const bits = { last: 0, neutral: 2, off: 4, deep: 8 }[socd];
      const got = (cfg.game & 1) === (on ? 1 : 0) && (cfg.game & 14) === bits && (cfg.first || DEF_FIRST) === f && (cfg.rt || DEF_RT) === r && (cfg.dz || DEF_DZ) === z;
      stateMsg(got ? (K.demo ? "демо: игровой режим сохранён бы" : "игровой режим сохранён") : "клавиатура не подтвердила игровой режим", !got);
    } finally {
      busy = false;
    }
  }

  /* ---- events ---- */
  $("st-kb").addEventListener("click", (ev) => {
    const el = ev.target.closest(".key");
    if (!el || !cfg) return;
    const name = Object.keys(kb).find((n) => kb[n] === el);
    if (ev.shiftKey || ev.metaKey || ev.ctrlKey) sel = sel.includes(name) ? sel.filter((n) => n !== name) : [...sel, name];
    else sel = [name];
    stateMsg("");
    paint();
    liveFollow();
  });
  sec.querySelectorAll("#st-pick button").forEach((b) => b.onclick = () => {
    if (!cfg) return;
    const p = b.dataset.pick, names = cfg.keys.map((k) => k[0]);
    sel = p === "none" ? [] : p === "all" ? names : p === "game" ? [...GAME_SET]
      : names.filter((n) => /^[A-Z]$/.test(n) || "[];',./".includes(n) && n.length === 1);
    stateMsg("");
    paint();
    liveFollow();
  });
  for (const id of ["st-mode", "st-role", "g-socd", "st-adv"])
    sec.querySelectorAll(`#${id} button`).forEach((b) => b.onclick = () => {
      if (id === "st-adv" && !ed) return;
      sec.querySelectorAll(`#${id} button`).forEach((x) => x.classList.toggle("on", x === b));
      if (id === "st-mode") setSlider("st-act", b.dataset.mode !== "0" ? Math.max(+$("st-act").value, 300) : +$("st-act").value);
      if (id === "st-adv") { ed.type = b.dataset.adv; resetDksSim(); }
      if (id === "g-socd") syncGame();
      else sync();
    });
  for (const id of ["st-act", "st-rtd", "st-rtu", "st-dksd", "st-dks", "st-mouse", "st-dksc"]) $(id).addEventListener("input", sync);
  for (const id of ["g-first", "g-rt", "g-dz"]) $(id).addEventListener("input", () => setSlider(id, $(id).value));
  $("st-apply").onclick = () => apply(false);
  $("st-default").onclick = () => apply(true);
  $("g-apply").onclick = () => applyGame(false);
  $("g-default").onclick = () => applyGame(true);
  $("st-prof").onclick = () => { /* read-only here: it opens the profiles tab, if there is one */
    const t = document.querySelector('.tab[data-view="profiles"]') || [...document.querySelectorAll(".tab")].find((b) => /^Профил/.test(b.textContent));
    if (t) t.click();
  };

  /* select by pressing: every K event (sent when a key is released) adds that key */
  $("st-pp").addEventListener("change", () => {
    pressPick = $("st-pp").checked;
    if (pressPick && document.activeElement && document.activeElement !== document.body) document.activeElement.blur();
    paintPick();
  });
  function pickByPress(name) {
    if (!pressPick || !active || !cfg || !byName(name)) return;
    if (!sel.includes(name)) {
      sel = [...sel, name];
      stateMsg("");
      paint();
      liveFollow();
    }
  }
  const DEMO_CODES = { Escape: "Esc", Minus: "-", Equal: "=", BracketLeft: "[", BracketRight: "]", Backslash: "\\", Semicolon: ";",
    Quote: "'", Comma: ",", Period: ".", Slash: "/", ShiftLeft: "LShift", ShiftRight: "RShift", ControlLeft: "LCtrl", ControlRight: "RCtrl",
    AltLeft: "LAlt", AltRight: "RAlt", MetaLeft: "LGui", ArrowUp: "Up", ArrowDown: "Down", ArrowLeft: "Left", ArrowRight: "Right" };
  function pressGuard(ev) { /* while picking by press, the keys pressed for it must not click buttons or move sliders */
    if (!pressPick || !active || ev.metaKey || ev.ctrlKey) return;
    ev.preventDefault();
    ev.stopPropagation();
    if (K.demo && ev.type === "keyup") { /* demo: the computer's own keyboard stands in for the K events */
      const c = ev.code, n = DEMO_CODES[c] || (/^Key[A-Z]$/.test(c) ? c.slice(3) : /^Digit\d$/.test(c) ? c.slice(5) : c);
      pickByPress(n);
    }
  }
  document.addEventListener("keydown", pressGuard, true);
  document.addEventListener("keyup", pressGuard, true);

  /* live: the last press of each key, while this tab is open */
  let active = false;
  K.onTab(async (v) => {
    if (v === "settings" && !active) { active = true; await load(); await K.streamOn(); liveFollow(); }
    else if (v !== "settings" && active) { active = false; await K.streamOff(); liveFollow(); }
  });
  setInterval(async () => { /* Fn+Z/X/C/V on the keyboard: notice the new profile and read its settings */
    if (!active || busy || K.demo || !profOk || !K.board || !K.board.connected || !cfg) return;
    const before = prof && prof.active;
    await loadProfile();
    if (prof && prof.active !== before && !busy) { await load(); stateMsg(`профиль сменился на «${prof.name}» — настройки перечитаны`); }
  }, 6000);

  /* ---- the selected key live: `live NAME HZ` -> L <name> <um> <held> <sent> lines, force from the spring ---- */
  const live = { um: null, held: false };
  let liveKey = null, liveHist = [], liveRaf = 0;
  const dk = { ph: 0, ev: [] };                       /* the DKS preview: the firmware's phases on the live depth */
  function resetDksSim() { dk.ph = 0; dk.ev = []; }
  async function liveFollow() {
    const name = active && sel.length ? sel[0] : null;
    if (name === liveKey) return;
    liveKey = name;
    live.um = null;
    liveHist = [];
    resetDksSim();
    paintLive();
    if (K.demo || !K.board || !K.board.connected) return;
    /* `live A,D` takes several keys, so the comma key itself cannot be followed */
    await K.board.cmd(name && name !== "," ? `live ${name} ${K.board.liveHz}` : "live off");
  }
  function dksStep(um, t) { /* adv.c adv_key: 0 above d1, 1 between, 2 at the bottom, 3 coming up */
    if (!ed || ed.type !== "dks") return;
    for (let i = 0; i < 3; i++) { /* the firmware looks every scan; live lines can skip a point */
      let p = 0;
      if (dk.ph === 0) { if (um >= ed.d1) { p = 1; dk.ph = 1; } }
      else if (dk.ph === 1 || dk.ph === 3) { if (um >= ed.d2) { p = 2; dk.ph = 2; } else if (um + DKS_HYST < ed.d1) { p = 4; dk.ph = 0; } }
      else if (um + DKS_HYST < ed.d2) { p = 3; dk.ph = 3; }
      if (!p) break;
      dk.ev.push({ t, p });
    }
    while (dk.ev.length && t - dk.ev[0].t > 4500) dk.ev.shift();
  }
  function onLive(um, held) {
    live.um = um;
    live.held = held;
    const t = performance.now();
    dksStep(um, t);
    liveHist.push({ t, um, held, ph: dk.ph });
    while (liveHist.length && t - liveHist[0].t > 4500) liveHist.shift();
    if (!liveRaf) liveRaf = requestAnimationFrame(() => { liveRaf = 0; paintLive(); if (liveKey) drawTravel(liveKey); });
  }
  K.onLine((line) => {
    if (!line.startsWith("L ") || !liveKey) return;
    const [, name, a, b] = line.split(" "); /* L <name> <um> <held> <sent> */
    if (name === liveKey) onLive(+a, b === "1");
  });
  function force(um) { return ((cfg && cfg.pre || 25000) + (cfg && cfg.k || 7500) * um / 1000) / 1000; }
  const tapsAt = (p) => (ed ? ed.rows.filter((r) => r.code && r.mask & dksBit("tap", p)).map((r) => r.code) : []);
  const heldIn = (ph) => (ed && HOLD_BIT[ph] ? ed.rows.filter((r) => r.code && r.mask & HOLD_BIT[ph]).map((r) => r.code) : []);
  function paintLive() {
    const ok = live.um !== null, dksOn = !!(liveKey && ed && ed.type === "dks");
    $("lv-mm").textContent = ok ? mm(live.um) : "—";
    $("lv-gf").textContent = ok ? K.fmt(force(live.um), 1) : "—";
    const st = $("lv-state");
    st.textContent = !liveKey ? "выбери клавишу" : liveKey === "," && !K.demo ? "для «,» проверки нет" : !ok ? "нажми её" : live.held ? "нажата" : "отпущена";
    st.classList.toggle("on", ok && live.held);
    $("lv-hint").textContent = dksOn ? "график последних 4 с · пунктир — D1 и D2, кружки — точки DKS (закрашен — там тап), жёлтым — что держится"
      : "график последних 4 с · пунктир — где срабатывает и отпускается, глубокое нажатие";
    const cv = $("lv-chart"), w = cv.clientWidth || 600, h = 130, dpr = devicePixelRatio || 1;
    if (cv.width !== Math.round(w * dpr)) { cv.width = Math.round(w * dpr); cv.height = Math.round(h * dpr); }
    const g = cv.getContext("2d");
    g.setTransform(dpr, 0, 0, dpr, 0, 0);
    g.clearRect(0, 0, w, h);
    const yy = (um) => 8 + um / TRAVEL * (h - 16), now = performance.now(), xx = (t) => w - (now - t) / 4000 * w;
    g.strokeStyle = "#262c37"; g.lineWidth = 1;
    for (let um = 0; um <= TRAVEL; um += 1200) { g.beginPath(); g.moveTo(0, yy(um)); g.lineTo(w, yy(um)); g.stroke(); }
    const dash = (um, color, label) => {
      g.save(); g.setLineDash([5, 4]); g.strokeStyle = color; g.beginPath(); g.moveTo(0, yy(um)); g.lineTo(w, yy(um)); g.stroke(); g.restore();
      if (label) { g.fillStyle = color; g.font = "600 10px -apple-system, system-ui, sans-serif"; g.fillText(label, w - 22, yy(um) - 3); }
    };
    if (liveKey && cfg) {
      if (dksOn) {
        dash(ed.d1, AMBER, "D1");
        dash(ed.d2, AMBER, "D2");
      } else {
        const act = +$("st-act").value;
        dash(act, "#4f8cff");
        if (segVal("st-mode") === "0") dash(releaseOf(act), "rgba(79,140,255,0.45)");
        if ($("st-dks").checked) dash(+$("st-dksd").value, "#ff7a3d");
      }
    }
    for (let i = 1; i < liveHist.length; i++) { /* held stretches shaded: the key's own state, or what DKS holds */
      const a = liveHist[i - 1], b = liveHist[i];
      const on = dksOn ? heldIn(a.ph).length > 0 : a.held;
      if (on) { g.fillStyle = dksOn ? "rgba(245,197,66,0.13)" : "rgba(79,140,255,0.12)"; g.fillRect(xx(a.t), 0, Math.max(1, xx(b.t) - xx(a.t)), h); }
    }
    if (liveHist.length) {
      const lastP = liveHist[liveHist.length - 1];
      if (dksOn && heldIn(lastP.ph).length) { g.fillStyle = "rgba(245,197,66,0.13)"; g.fillRect(xx(lastP.t), 0, w - xx(lastP.t), h); }
      g.strokeStyle = "#e8ecf2"; g.lineWidth = 2; g.beginPath();
      liveHist.forEach((p, i) => (i ? g.lineTo(xx(p.t), yy(p.um)) : g.moveTo(xx(p.t), yy(p.um))));
      g.lineTo(w, yy(lastP.um));
      g.stroke();
    }
    if (dksOn) for (const e of dk.ev) { /* the points that fired, where they fired */
      const x = xx(e.t), um = e.p === 1 ? ed.d1 : e.p === 2 ? ed.d2 : e.p === 3 ? ed.d2 - DKS_HYST : ed.d1 - DKS_HYST;
      if (x < -10) continue;
      const tap = tapsAt(e.p).length > 0;
      g.beginPath(); g.arc(x, yy(um), 7, 0, Math.PI * 2);
      g.fillStyle = tap ? AMBER : "#161a21"; g.fill();
      g.lineWidth = 1.5; g.strokeStyle = AMBER; g.stroke();
      g.fillStyle = tap ? "#161a21" : AMBER; g.font = "700 9.5px -apple-system, system-ui, sans-serif"; g.textAlign = "center";
      g.fillText(String(e.p), x, yy(um) + 3.4);
      g.textAlign = "start";
    }
    g.fillStyle = "#66708a"; g.font = "10px ui-monospace, Menlo, monospace";
    g.fillText("0", 4, 12); g.fillText("3,6 мм", 4, h - 4);
    const out = $("lv-dks");
    out.hidden = !dksOn;
    if (dksOn) {
      const held = heldIn(dk.ph), le = dk.ev[dk.ev.length - 1], taps = le ? tapsAt(le.p) : [];
      out.innerHTML = `<span>Сейчас держит: <b>${held.length ? held.map((c) => esc(codeName(c))).join(" + ") : "ничего"}</b></span>` +
        (le ? `<span>последняя точка <b>${le.p}</b>: ${taps.length ? "тап " + taps.map((c) => esc(codeName(c))).join(", ") : "без тапа"}</span>` : "") +
        `<span class="hint">по значениям редактора${K.demo ? "" : "; клавиатура до сохранения работает по старым"}</span>`;
    }
  }
  setInterval(() => { if (active && liveHist.length) paintLive(); }, 100); /* the graph keeps scrolling */
  if (K.demo) setInterval(() => { /* demo: a finger presses the selected key every 1.6 s, sometimes to the bottom */
    if (!active || !liveKey) return;
    const ph = (performance.now() % 1600) / 1600, deep = Math.floor(performance.now() / 1600) % 3 === 2 ? 3600 : 2600;
    const um = ph < 0.25 ? deep * Math.sin(ph / 0.25 * Math.PI / 2) : ph < 0.45 ? deep : ph < 0.65 ? deep * Math.cos((ph - 0.45) / 0.2 * Math.PI / 2) : 0;
    const act = +$("st-act").value;
    onLive(Math.round(um), um >= act || (live.held && um > releaseOf(act)));
  }, 30);
  K.onKey((e) => {
    last[e.k] = e;
    pickByPress(e.k);
    if (active && sel[0] === e.k) drawTravel(sel[0]);
    const el = kb[e.k];
    if (active && el) { el.classList.add("press"); setTimeout(() => el.classList.remove("press"), 90); }
  });
  K.onState((st) => { if (st && active) load(); });

  /* ---- demo: a model of the firmware console (key_apply, `adv`, `game` in examples/08_wireless/main.c) ---- */
  const OLD_FW = K.demo && new URLSearchParams(location.search).has("oldfw");
  const qz = (um) => Math.floor((um + UNIT / 2) / UNIT) * UNIT;        /* stored in 20 um units, rounded */
  const pmm = (s) => (/^\d+([.,]\d+)?$/.test(s || "") ? Math.round(parseFloat(s.replace(",", ".")) * 1000) : null);
  let dm = null;
  function demoInit() {
    const keys = [];
    for (const row of K.ROWS) for (const [name] of row) keys.push([name, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, HID[name] || 0]);
    const set = (n, v) => Object.assign(keys.find((k) => k[0] === n), v);
    set("W", { 7: 3000, 8: 0xE1 });
    set("Q", { 1: 1200 });
    set("P", { 2: 1, 3: 100, 4: 100 });
    set("E", { 1: 800, 2: 2, 3: 160, 4: 160 });
    set("Up", { 5: 4, 6: 0 });
    dm = { cfg: { v: 1, game: 1, first: 0, rt: 0, dz: 0, def: 2000, pre: 28250, k: 7500, profile: 0, keys },
           adv: { CapsLock: [1, 0x29, 0xE0, 0, 0, 0, 0, 0, 0, 0, 0, 0],             /* Mod-Tap: Esc / Ctrl */
                  R: [3, 0, 0, 0, 0x15, 0xE1, 0, 0, 0x02, 0x08, 0, 0],              /* the docs example */
                  Home: [2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] },                      /* Toggle itself */
           profiles: [{ name: "Печать", used: 1 }, { name: "Игры", used: 1 }, { name: "", used: 0 }, { name: "", used: 0 }], active: 0 };
    for (const k of keys) k[12] = dm.adv[k[0]] ? dm.adv[k[0]][0] : 0;
    demoGame();
  }
  function demoGame() { /* game.c: which keys the game mode takes */
    const c = dm.cfg;
    for (const k of c.keys) k[9] = c.game & 1 && GAME_SET.includes(k[0]) && !k[2] && !k[1] && !k[5] ? 1 : 0;
  }
  function demoCode(s) { /* code_of_name: 0x.. or decimal, else a key name */
    if (/^[0-9]./.test(s)) { const v = /^0x[0-9a-f]+$/i.test(s) ? parseInt(s, 16) : /^\d+$/.test(s) ? +s : -1; return v < 256 ? v : -1; }
    const n = Object.keys(HID).find((x) => x.toLowerCase() === String(s).toLowerCase());
    return n ? HID[n] : -1;
  }
  function demoKey(k, a) { /* key_apply */
    let m;
    if ((m = /^act (\S+)$/.exec(a))) { const u = pmm(m[1]); if (u === null || u < 100 || u > 3400) return false; k[2] = 0; k[1] = qz(u); }
    else if ((m = /^rt (\S+)(?: (\S+))?$/.exec(a))) {
      const d = pmm(m[1]), u = m[2] ? pmm(m[2]) : d;
      if (d === null || u === null || d < 20 || d > 2000 || u < 20 || u > 2000) return false;
      k[2] = 1; k[3] = qz(d); k[4] = qz(u);
    } else if (a === "normal") { k[2] = 0; k[1] = 0; }
    else if (a === "hid" || a === "key") k[5] = 0;
    else if (a === "off") k[5] = 3;
    else if ((m = /^first (\S+)$/.exec(a))) { const u = pmm(m[1]); if (u === null || u < 300 || u > 3400) return false; k[2] = 1; k[1] = qz(u); }
    else if (a === "cont") { if (OLD_FW) return false; if (!k[2]) { k[3] = k[3] || DEF_RT; k[4] = k[4] || DEF_RT; } k[2] = 2; }
    else if (a === "dks off") { k[7] = 0; k[8] = 0; }
    else if ((m = /^dks (\S+) (\S+)$/.exec(a))) { const u = pmm(m[1]), c = demoCode(m[2]); if (u === null || u < 1000 || u > 3500 || c <= 0) return false; k[7] = qz(u); k[8] = c; }
    else if ((m = /^mouse (\S+)$/.exec(a))) { const i = MOUSE.findIndex((x) => x[0] === m[1]); if (i < 0) return false; k[5] = 4; k[6] = i; }
    else if (a === "default") { for (let i = 1; i <= 8; i++) k[i] = 0; }
    else return false;
    return true;
  }
  function demoAdv(k, words) { /* `adv NAME ...` -> the stored entry (null = off), or false */
    const w = words.trim().split(/\s+/);
    if (w[0] === "off") return null;
    if (w[0] === "mt" && w.length >= 3) {
      const t = demoCode(w[1]), h = demoCode(w[2]), ms = w[3] ? parseInt(w[3], 10) || 0 : 0;
      return t > 0 && h > 0 && ms <= 2550 ? [1, t, h, Math.floor(ms / 10), 0, 0, 0, 0, 0, 0, 0, 0] : false;
    }
    if (w[0] === "toggle") { const t = w[1] ? demoCode(w[1]) : 0; return t >= 0 ? [2, t, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0] : false; }
    if (w[0] === "dks" && w.length >= 4) {
      const d1 = pmm(w[1]), d2 = pmm(w[2]);
      if (d1 === null || d2 === null || d1 < 300 || d2 <= d1 + 300 || d2 > 3550) return false;
      const v = [3, qz(d1) / UNIT, qz(d2) / UNIT, 0, 0, 0, 0, 0, 0, 0, 0, 0];
      for (const [i, b] of w.slice(3, 7).entries()) {
        const [cs, ms] = b.split(":"), c = demoCode(cs);
        const m = ms === undefined ? -1 : /^0x[0-9a-f]+$/i.test(ms) ? parseInt(ms, 16) : /^\d+$/.test(ms) ? +ms : -1;
        if (!(c > 0 && m > 0 && m < 128)) return false;
        v[4 + i] = c;
        v[8 + i] = m;
      }
      return v;
    }
    return false;
  }
  function demoCmd(line) {
    const ok = (lines) => ({ ok: true, lines: lines || [], error: null });
    const bad = (e) => ({ ok: false, lines: [], error: e });
    const c = dm.cfg;
    let m;
    if (line === "cfg json") return ok([JSON.stringify(c)]);
    if (line === "adv json") return OLD_FW ? bad("commands: ...") : ok([JSON.stringify({ adv: c.keys.filter((k) => dm.adv[k[0]]).map((k) => [k[0], ...dm.adv[k[0]]]) })]);
    if (line === "profile json") return OLD_FW ? bad("commands: ...") : ok([JSON.stringify({ active: dm.active, profiles: dm.profiles })]);
    if (/^(live|stream) /.test(line)) return ok();
    if ((m = /^key (\S+) (.+)$/.exec(line))) {
      const list = m[1] === "all" ? c.keys : c.keys.filter((k) => k[0] === m[1]);
      if (!list.length) return bad("no such key");
      for (const k of list) if (!demoKey(k, m[2])) return bad("usage: key NAME|all act ...");
      demoGame();
      return ok(["ok saved"]);
    }
    if ((m = /^adv (\S+) (.+)$/.exec(line))) {
      const k = c.keys.find((x) => x[0] === m[1]);
      const v = OLD_FW || !k ? false : demoAdv(k, m[2]);
      if (v === false) return bad(OLD_FW ? "commands: ..." : "usage: adv NAME off | mt TAP HOLD [MS] | toggle [KEY] | dks D1 D2 KEY:MASK ..");
      if (v) dm.adv[k[0]] = v; else delete dm.adv[k[0]];
      k[12] = v ? v[0] : 0;
      return ok(["ok saved"]);
    }
    if ((m = /^game (.+)$/.exec(line))) {
      const a = m[1];
      let b = c.game;
      if (a === "on") b |= 1;
      else if (a === "off") b &= ~1;
      else if (a === "socd last") b &= ~14;
      else if (a === "socd deep" && !OLD_FW) b = (b & ~6) | 8;
      else if (a === "socd neutral") b = (b & ~12) | 2;
      else if (a === "socd off") b |= 4;
      else if ((m = /^(first|rt|dz) (\S+)$/.exec(a))) { const u = pmm(m[2]); if (u === null || u < 20 || u > 3400) return bad("usage: game first ..."); c[m[1]] = qz(u); }
      else return bad("usage: game [on|off|socd last|socd deep|socd neutral|socd off|reset|log]");
      c.game = b;
      demoGame();
      return ok();
    }
    return bad("commands: ...");
  }
  if (K.demo) demoInit();

  drawTravel(null);
  /* for tests: (name, wanted, current cfg tuple, current adv json entry) -> console commands */
  K.settingsCommands = Object.assign(cmdsFor, { advCmd, edFromAdv, dksBit, releaseOf, demoCmd: K.demo ? demoCmd : null });
})();
