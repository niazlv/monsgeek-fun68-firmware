/* keytrace module "fnkeys" — вкладка «Fn и макросы»: раскладка обоих слоёв (обычного и с зажатой Fn) с редактором —
 * на любую клавишу любого слоя код клавиши, Fn, макрос, встроенную функцию или «ничего»; обмен двух клавиш местами под
 * переставленные колпачки; сброс раскладки; безопасный режим; режим Windows / Mac и макросы. Без клавиатуры — карта
 * слоя Fn (тот же список, что docs/fn-layer.html, из кода прошивки); с ?demo — модель консоли в памяти (?demo&safe=1 —
 * с безопасным режимом).
 * Команды консоли: layout json | layout reset, remap KEY 0xHH|fn|default, fnmap KEY 0xHH|macro N|default,
 * act KEY [fn] NAME|off|default, safe | safe off, key KEY hid, adv KEY macro N [once|toggle|hold] | adv KEY off,
 * fx json (off, win, mac), profile json, cfg json, adv json, macro json, macro N text|clear|play, os win|mac.
 * Макросы: docs/18-macros.md. Первая часть без DOM (таблицы, разбор layout json, команды, модель консоли): тесты
 * грузят файл в Node — node tools/fnkeys_test.mjs. Коды HID и KeyboardEvent.code — из profiles.js (грузится раньше). */
"use strict";
(function () {
  /* ================= core: no DOM ================= */
  const P = typeof module !== "undefined" && module.exports ? require("./profiles.js")
    : window.keytrace && window.keytrace.profilesApi;
  if (!P) { console.warn("fnkeys: profiles.js must load first"); return; }
  const { USAGES, KEY_HID, capOf, nameOf, hidOfEvent } = P;

  const FN_CODE = 0xFE, MACRO_FN = 0xF0, MACROS = 16; /* remap 254 = this key is Fn; fnmap 0xF0+n = macro n */
  const OWN = "#ff7a3d", NONE = "#59606d";
  /* firmware key names in the order of the rows (app.js ROWS) */
  const NAMES = ("Esc 1 2 3 4 5 6 7 8 9 0 - = Backspace Home Tab Q W E R T Y U I O P [ ] \\ Delete " +
    "CapsLock A S D F G H J K L ; ' Enter PageUp LShift Z X C V B N M , . / RShift Up PageDown " +
    "LCtrl LGui LAlt Space RAlt Fn RCtrl Left Down Right").split(" ");
  const KEY_RU = { Space: "Пробел", LShift: "левый Shift", RShift: "правый Shift", LCtrl: "левый Ctrl", RCtrl: "правый Ctrl",
    LAlt: "левый Alt", RAlt: "правый Alt", LGui: "Win", CapsLock: "Caps Lock", PageUp: "PgUp", PageDown: "PgDn",
    Up: "↑", Down: "↓", Left: "←", Right: "→" };
  const keyName = (n) => KEY_RU[n] || n;
  const hex = (c) => "0x" + (c & 255).toString(16).padStart(2, "0");
  const hex2 = (c) => (c & 255).toString(16).toUpperCase().padStart(2, "0");

  const GROUPS = {
    conn: ["Связь", "#4d7cff"], prof: ["Профили", "#23c3d6"], bat: ["Батарея", "#f2c230"], light: ["Свет", "#e8e8e8"],
    react: ["Реакция на нажатия", "#2ab3e0"], menu: ["Меню и настройки", "#a35cff"], keys: ["Клавиши и режимы", "#ff5468"],
    demo: ["Демо на подсветке", "#c45ad4"], text: ["Режимы текста", "#3ecf8e"], media: ["Медиа и система", "#19c2b0"], fkey: ["Ряд F", "#8b95a5"],
    fn: ["Сама клавиша Fn", "#ffffff"],
  };
  /* firmware name -> [group, short, what it does]; the same as docs/fn-layer.html (main.c: fn_map, on_key) */
  const FN = {
    Fn: ["fn", "Fn", "Зажми одну Fn на полсекунды — клавиши загорятся этой картой. Любое Fn+клавиша прячет карту, чтобы было видно, что поменялось."],
    Tab: ["menu", "Точки", "Точка срабатывания — глубина, на которой нажатие засчитывается (0,1…3,4 мм): мельче — срабатывает от лёгкого касания, глубже — меньше случайных. Fn+Tab, нажми клавишу (белая), ↑ — выше, ↓ — глубже (по 0,1 мм), ←/→ — по 0,02 мм; цифровой ряд — шкала. Esc — сохранить."],
    Q: ["menu", "Макрос", "Запись макроса в память клавиатуры: Fn+Q — пишем (Q мигает красным), набираешь, Fn+Q — стоп (Q мигает белым), затем клавиша, на которую повесить (или Fn+клавиша — на слой Fn). Пустая запись снимает макрос, третий Fn+Q — отмена."],
    W: ["demo", "Весы", "Демо «весы»: положи предмет на клавишу — подсветка покажет граммы. Клавиши не печатают, выход — Esc."],
    E: ["conn", "BT 1", "Bluetooth 1. Нажать — переключиться, держать 3 с — спарить заново."],
    R: ["conn", "BT 2", "Bluetooth 2. Нажать — переключиться, держать 3 с — спарить заново."],
    T: ["conn", "BT 3", "Bluetooth 3. Нажать — переключиться, держать 3 с — спарить заново."],
    Y: ["conn", "2,4 ГГц", "Радио 2,4 ГГц через приёмник. Нажать — переключиться, держать 3 с — спарить приёмник."],
    U: ["conn", "USB", "Работа по проводу (только когда кабель вставлен)."],
    O: ["keys", "Win / Mac", "Держать Fn+O 3 с — режим Windows или Mac (O мигнёт: белая — Mac, синяя — Windows). В режиме Mac нижний ряд как у Mac: Control, Option, Command, и справа от пробела Command. То же — переключатель на этой вкладке."],
    P: ["light", "Подсказка", "Подсказка следующей клавиши поверх любого эффекта: синим — английский, оранжевым — русский. Загорается, когда печатаешь. Включил — P мигнёт синим, выключил — серым."],
    "[": ["light", "Медленнее", "Эффект медленнее (5 шагов, шкала на 1–5)."],
    "]": ["light", "Быстрее", "Эффект быстрее (5 шагов, шкала на 1–5)."],
    "\\": ["light", "Цвет", "Цвет по кругу: красный, зелёный, синий, оранжевый, пурпурный, жёлтый, белый, радуга."],
    Delete: ["light", "Эффект", "Следующий эффект подсветки."],
    S: ["demo", "Змейка", "Змейка на подсветке: стрелки или WASD, выход — Esc."],
    D: ["demo", "Глубина", "Глубиномер: клавиша светится так глубоко, как нажата. Печатать можно."],
    G: ["keys", "Игра", "Игровой режим: rapid trigger на игровых клавишах и SOCD (из A+D, W+S, стрелок идёт последняя нажатая). Запоминается."],
    H: ["demo", "Hello", "Встроенный макрос «Hello, world» — пока на Fn+H не назначено своё."],
    K: ["demo", "Тепло", "Тепловая карта набора; Fn+K ещё раз — карта ошибок, ещё раз — выкл."],
    L: ["light", "Свет", "Подсветка выкл./вкл. для всех профилей."],
    Enter: ["menu", "Меню света", "Все настройки подсветки (как во вкладке «Свет») прямо с клавиатуры: буква — что менять (E эффект, B яркость, S скорость, D вариант, C режим цвета, P палитра, V N M цвета, R F реакция, H X подсказка и ошибки), стрелки или цифры — значение, Esc — выход."],
    Z: ["prof", "П1", "Профиль 1: своя раскладка, точки срабатывания, продвинутые клавиши, игровой режим и свет."],
    X: ["prof", "П2", "Профиль 2."], C: ["prof", "П3", "Профиль 3."], V: ["prof", "П4", "Профиль 4."],
    B: ["bat", "Заряд", "Заряд на цифровом ряду на 3 с: 1…0 = 10…100 %."],
    N: ["demo", "Касание", "Тренажёр лёгкого касания: зелёная — прошла точку срабатывания, красная — у дна."],
    M: ["demo", "Магнит", "Магнитометр: поднеси магнит к клавиатуре. Выход — Esc."],
    "/": ["light", "Вариант", "Вариант эффекта по кругу (направление и т. п.)."],
    Up: ["light", "Ярче", "Яркость выше (5 шагов)."], Down: ["light", "Темнее", "Яркость ниже (5 шагов)."],
    LGui: ["keys", "Win-замок", "Блокировка Win: клавиша Win (Command) ничего не шлёт. Запоминается."],
    Space: ["bat", "Заряд", "Пока держишь Fn+Space, цифровой ряд показывает заряд."],
    Left: ["react", "Реакция ←", "Предыдущая реакция на нажатия поверх эффекта (свечение, рябь, волна, брызги, искры, лазер…)."],
    Right: ["react", "Реакция →", "Следующая реакция на нажатия поверх эффекта."],
  };
  "1234567890-=".split("").forEach((n, i) => { FN[n] = ["fkey", "F" + (i + 1), `Fn+${n} = F${i + 1} (своего ряда F на 68 клавишах нет).`]; });
  const FREE = "Свободно: можно повесить свою клавишу или макрос (ниже на этой вкладке, во вкладке «Профили» или Fn+Q → Fn+эта клавиша).";

  /* the firmware's built-in actions, in the order of `layout json` "actions" (id = index + 1, id 1 = "off"):
   * name, group, short label for a keycap, label for lists, home key (where the factory Fn layer has it), what it does
   * (default: the Fn map's text of the home key). The picker is built from the list the keyboard sends: a name missing
   * here still shows, as it is */
  const ACTIONS = [
    ["bt1", "conn", "BT 1", "Bluetooth 1 (нажать — переключиться, держать 3 с — спарить)", "E"],
    ["bt2", "conn", "BT 2", "Bluetooth 2 (нажать — переключиться, держать 3 с — спарить)", "R"],
    ["bt3", "conn", "BT 3", "Bluetooth 3 (нажать — переключиться, держать 3 с — спарить)", "T"],
    ["dongle", "conn", "2,4 ГГц", "2,4 ГГц", "Y"],
    ["usb", "conn", "USB", "USB", "U"],
    ["profile1", "prof", "П1", "Профиль 1", "Z"], ["profile2", "prof", "П2", "Профиль 2", "X"],
    ["profile3", "prof", "П3", "Профиль 3", "C"], ["profile4", "prof", "П4", "Профиль 4", "V"],
    ["battery", "bat", "Заряд", "Заряд на 3 с", "B"],
    ["battery_hold", "bat", "Заряд", "Заряд, пока держишь", "Space"],
    ["game", "keys", "Игра", "Игровой режим", "G"],
    ["tune", "menu", "Точки", "Точки срабатывания (настройка)", "Tab"],
    ["macro_rec", "menu", "Запись", "Запись макроса", "Q"],
    ["light_menu", "menu", "Меню света", "Меню света", "Enter"],
    ["winlock", "keys", "Win-замок", "Win-замок", "LGui"],
    ["os", "keys", "Win / Mac", "Windows / Mac (держать 3 с)", "O"],
    ["lights", "light", "Свет", "Свет вкл/выкл", "L"],
    ["effect_next", "light", "Эффект", "Следующий эффект", "Delete"],
    ["effect_prev", "light", "Эффект ←", "Предыдущий эффект", null, "Предыдущий эффект подсветки."],
    ["bright_up", "light", "Ярче", "Ярче", "Up"],
    ["bright_down", "light", "Темнее", "Темнее", "Down"],
    ["speed_down", "light", "Медленнее", "Эффект медленнее", "["],
    ["speed_up", "light", "Быстрее", "Эффект быстрее", "]"],
    ["color", "light", "Цвет", "Цвет эффекта", "\\"],
    ["variant", "light", "Вариант", "Вариант эффекта", "/"],
    ["react_prev", "react", "Реакция ←", "Реакция на нажатия ←", "Left"],
    ["react_next", "react", "Реакция →", "Реакция на нажатия →", "Right"],
    ["depth", "demo", "Глубина", "Демо: глубиномер", "D"],
    ["magnet", "demo", "Магнит", "Демо: магнитометр", "M"],
    ["scales", "demo", "Весы", "Демо: весы", "W"],
    ["snake", "demo", "Змейка", "Демо: змейка", "S"],
    ["predict", "light", "Подсказка", "Подсказка поверх подсветки: вкл/выкл", "P"],
    ["heat", "demo", "Тепло", "Демо: тепловая карта", "K"],
    ["soft", "demo", "Касание", "Демо: лёгкое касание", "N"],
    ["hello", "demo", "Hello", "Макрос «Hello, world»", "H"],
    ["text_fix", "text", "Др. язык", "Другой язык", null],
    ["text_back", "text", "Верни", "Верни, что я потерял", null],
    ["mode_layout", "text", "Раскладка", "Без переключения раскладки: вкл/выкл", null],
    ["mode_clip", "text", "IDCLIP", "IDCLIP: вкл/выкл", null],
    ["mode_dqd", "text", "IDDQD", "IDDQD: вкл/выкл", null],
    ["mode_tachyon", "text", "Tachyon", "Tachyon: вкл/выкл", null],
    ["mode_all", "text", "Все режимы", "Все режимы: вкл/выкл", null],
    ["screen_down", "media", "Экран −", "Яркость экрана −", null],
    ["screen_up", "media", "Экран +", "Яркость экрана +", null],
    ["mission", "media", "Mission", "Mission Control (все окна)", null],
    ["launchpad", "media", "Launchpad", "Launchpad (программы)", null],
    ["spotlight", "media", "Spotlight", "Spotlight (поиск)", null],
    ["dictation", "media", "Диктовка", "Диктовка", null],
    ["prev_track", "media", "⏮", "Предыдущий трек", null],
    ["play", "media", "⏯", "Пауза / воспроизведение", null],
    ["next_track", "media", "⏭", "Следующий трек", null],
    ["mute", "media", "Без звука", "Без звука", null],
    ["vol_down", "media", "Тише", "Тише", null],
    ["vol_up", "media", "Громче", "Громче", null],
    ["frow", "media", "F ↔ медиа", "Fn + цифры: F1–F12 ↔ управление", "Esc",
     "Переключает, что дают Fn + цифры: F1–F12 или управление как на клавиатуре Apple — яркость экрана, Mission Control, Spotlight, диктовка, F6, треки, звук. В профиле с Mac по умолчанию — управление."],
  ].map(([name, group, short, long, home, desc]) => ({ name, group, short, long, home,
    desc: desc || (home && FN[home] ? FN[home][2] : long + ".") }));
  const ACT = {};
  for (const a of ACTIONS) ACT[a.name] = a;
  const ACTION_IDS = ["off", ...ACTIONS.map((a) => a.name)];
  const CONN = ["bt1", "bt2", "bt3", "dongle", "usb"]; /* the keyboard always keeps one of each */
  const actInfo = (name) => ACT[name] || { name, group: null, short: name, long: name, home: null, desc: "" };
  const plainOf = (name) => actInfo(name).long.replace(/ \(.*\)$/, ""); /* "Bluetooth 1", without the how-to */
  /* the built-in function picker: the keyboard's own list ("off" aside) in our groups; unknown names in «Другое» */
  const PICK_ORDER = ["conn", "prof", "bat", "keys", "menu", "light", "react", "demo", "media", "text"];
  function actionGroups(actions) {
    const list = (actions || ACTION_IDS).filter((a) => a && a !== "off");
    const out = PICK_ORDER.map((g) => ({ label: GROUPS[g][0], names: list.filter((a) => ACT[a] && ACT[a].group === g) }));
    out.push({ label: "Другое", names: list.filter((a) => !ACT[a]) });
    return out.filter((g) => g.names.length);
  }
  /* the factory Fn layer by the code a key types (moved keycaps take their Fn+ along): code -> "sys:NAME" | "key:HH" */
  const BUILTIN = {};
  for (const a of ACTIONS) if (a.home) BUILTIN[KEY_HID[a.home]] = "sys:" + a.name;
  "1234567890-=".split("").forEach((k, i) => { BUILTIN[KEY_HID[k]] = "key:" + hex2(0x3A + i); });
  /* the media row (actions.c action_fn, settings.frow): Fn + 1..= as an Apple keyboard's top row; F6 stays F6 */
  const MEDIA_ROW = ["screen_down", "screen_up", "mission", "spotlight", "dictation", null, "prev_track", "play",
                     "next_track", "mute", "vol_down", "vol_up"];
  /* main-layer roles set in other tabs: short, what it is */
  const ROLES = { modtap: ["Mod-Tap", "Mod-Tap: коротко — одно, держишь — другое"], toggle: ["Toggle", "Toggle: залипает до следующего нажатия"],
    dks: ["DKS", "DKS: разные коды по глубине нажатия"], axis: ["Ось", "ось геймпада"], midi: ["MIDI", "нота MIDI"], mouse: ["Мышь", "мышь"] };
  const MODE = ["один раз", "вкл/выкл", "пока держишь"], MODE_ARG = ["once", "toggle", "hold"];

  /* HID usage -> name, for macros */
  const HN = { 0x28: "Enter", 0x29: "Esc", 0x2A: "Backspace", 0x2B: "Tab", 0x2C: "Пробел", 0x2D: "-", 0x2E: "=", 0x2F: "[",
    0x30: "]", 0x31: "\\", 0x33: ";", 0x34: "'", 0x35: "`", 0x36: ",", 0x37: ".", 0x38: "/", 0x39: "CapsLock", 0x46: "PrtSc",
    0x49: "Insert", 0x4A: "Home", 0x4B: "PgUp", 0x4C: "Delete", 0x4D: "End", 0x4E: "PgDn", 0x4F: "→", 0x50: "←", 0x51: "↓",
    0x52: "↑", 0xE0: "Ctrl", 0xE1: "Shift", 0xE2: "Alt", 0xE3: "Win", 0xE4: "Ctrl", 0xE5: "Shift", 0xE6: "Alt", 0xE7: "Win",
    0xF0: "левая кнопка мыши", 0xF1: "правая кнопка мыши", 0xF2: "средняя кнопка мыши", 0xF3: "кнопка «назад»", 0xF4: "кнопка «вперёд»" };
  for (let i = 0; i < 26; i++) HN[4 + i] = String.fromCharCode(65 + i);
  for (let i = 0; i < 10; i++) HN[0x1E + i] = String((i + 1) % 10);
  for (let i = 0; i < 12; i++) HN[0x3A + i] = "F" + (i + 1);
  const hname = (c) => HN[c] || "0x" + c.toString(16).toUpperCase();
  /* US layout for showing a typed macro as text: usage -> [plain, shifted] */
  const US = {};
  for (let i = 0; i < 26; i++) US[4 + i] = [String.fromCharCode(97 + i), String.fromCharCode(65 + i)];
  "1234567890".split("").forEach((d, i) => { US[0x1E + i] = [d, "!@#$%^&*()"[i]]; });
  [[0x2C, " ", " "], [0x2D, "-", "_"], [0x2E, "=", "+"], [0x2F, "[", "{"], [0x30, "]", "}"], [0x31, "\\", "|"], [0x33, ";", ":"],
   [0x34, "'", '"'], [0x35, "`", "~"], [0x36, ",", "<"], [0x37, ".", ">"], [0x38, "/", "?"]].forEach(([c, a, b]) => { US[c] = [a, b]; });
  const CHAR = {}; /* character -> [usage, shift] */
  for (const [c, [a, b]] of Object.entries(US)) { CHAR[a] = [+c, false]; if (b !== a) CHAR[b] = [+c, true]; }

  /* a macro's bytes (macro.h) -> events */
  function decode(hexText) {
    const b = (hexText.match(/../g) || []).map((h) => parseInt(h, 16));
    const ev = [];
    let p = 2;
    while (p + 1 < b.length && b[p]) {
      const code = b[p], f = b[p + 1];
      if (code === 0xF9) {
        const s8 = (v) => (v > 127 ? v - 256 : v);
        const d = f || (b[p + 4] | (b[p + 5] << 8));
        ev.push({ move: [s8(b[p + 2]), s8(b[p + 3])], d });
        p += f ? 4 : 6;
        continue;
      }
      const d = f & 0x7F || (b[p + 2] | (b[p + 3] << 8));
      ev.push({ code, down: (f & 0x80) !== 0, d });
      p += f & 0x7F ? 2 : 4;
    }
    return { times: (b[0] | (b[1] << 8)) || 1, ev };
  }
  /* events -> "Hi!" when it only types text, else "Ctrl+C · пауза 0,5 с · …" */
  function describe(ev) {
    let mods = 0, text = "", plain = true, ms = 0;
    const parts = [];
    for (const e of ev) {
      if (e.move) { parts.push(`мышь ${e.move[0]},${e.move[1]}`); plain = false; }
      else if (e.code >= 0xE0 && e.code <= 0xE7) mods = e.down ? mods | (1 << (e.code - 0xE0)) : mods & ~(1 << (e.code - 0xE0));
      else if (e.down) {
        const shift = (mods & 0x22) !== 0, other = mods & ~0x22;
        const m = [[0x11, "Ctrl"], [0x44, "Alt"], [0x88, "Win"], [0x22, "Shift"]].filter(([bit]) => mods & bit).map(([, t]) => t);
        parts.push([...m, hname(e.code)].join("+"));
        if (US[e.code] && !other) text += US[e.code][shift ? 1 : 0]; else plain = false;
      }
      if (e.d >= 400) { parts.push(`пауза ${(e.d / 1000).toFixed(1).replace(".", ",")} с`); plain = false; }
      ms += e.d;
    }
    return { text: plain && text ? text : "", keys: parts.join(" · "), ms };
  }
  /* text -> macro bytes the way `macro N text` stores them (US layout, Shift where needed, 5 ms an event) */
  function encodeText(text) {
    const b = [1, 0];
    const ev = (code, down) => b.push(code, (down ? 0x80 : 0) | 5);
    for (const ch of String(text)) {
      const k = CHAR[ch];
      if (!k) continue;
      if (k[1]) ev(0xE1, true);
      ev(k[0], true);
      ev(k[0], false);
      if (k[1]) ev(0xE1, false);
    }
    b.push(0);
    return b.map(hex2).join("");
  }

  /* ---------- layout json ---------- */
  /* "key:2A" | "macro:3" | "sys:bt1" | "fn" | "off" | "" | "modtap" ... -> {t, code | n | name} */
  function parseWhat(s) {
    s = s == null ? "" : String(s);
    let r;
    if (!s) return { t: "none" };
    if ((r = /^key:([0-9a-f]{1,2})$/i.exec(s))) return { t: "key", code: parseInt(r[1], 16) };
    if ((r = /^macro:(\d+)$/.exec(s))) return { t: "macro", n: +r[1] };
    if ((r = /^sys:(\S+)$/.exec(s))) return { t: "sys", name: r[1] };
    return { t: s };
  }
  /* the answer of `layout json` (lines, a line or the object) -> {safe, actions, rows, by} or null.
   * extra: {adv: adv json "adv", cfg: cfg json} - what lies under a main-layer override (advanced role, key role) */
  function parseLayout(x, extra) {
    let j = x;
    if (Array.isArray(x)) {
      j = x.find((l) => typeof l === "string" && l.startsWith("{"));
      if (!j) return null;
    }
    if (typeof j === "string") { try { j = JSON.parse(j); } catch (e) { return null; } }
    if (!j || typeof j !== "object" || !Array.isArray(j.keys)) return null;
    const actions = Array.isArray(j.actions) ? j.actions.map(String) : ACTION_IDS.slice();
    const sysOf = (id) => (id >= 2 && actions[id - 1]) || null;
    const num = (v) => (Number.isInteger(v) && v >= 0 && v < 256 ? v : 0);
    const adv = new Map(((extra && extra.adv) || []).filter(Array.isArray).map((a) => [a[0], a]));
    const cfg = new Map((((extra && extra.cfg) || {}).keys || []).filter(Array.isArray).map((t) => [t[0], t]));
    const rows = [], by = {};
    for (const t of j.keys) {
      if (!Array.isArray(t) || typeof t[0] !== "string" || !t[0] || by[t[0]]) continue;
      const a = adv.get(t[0]), c = cfg.get(t[0]), macro = !!a && a[1] === 4;
      const r = { name: t[0], remap: num(t[1]), act0: num(t[2]), fnmap: num(t[3]), act1: num(t[4]),
        main: typeof t[5] === "string" ? t[5] : "", fn: typeof t[6] === "string" ? t[6] : "",
        adv: a ? num(a[1]) : 0, advMacro: macro ? num(a[2]) : -1, advMode: macro ? num(a[3]) % 3 : 0, role: c ? num(c[5]) : 0 };
      r.sys0 = sysOf(r.act0);
      r.sys1 = sysOf(r.act1);
      rows.push(r);
      by[r.name] = r;
    }
    return rows.length ? { safe: j.safe ? 1 : 0, actions, rows, by } : null;
  }
  const printedOf = (name) => KEY_HID[name] || 0; /* the printed Fn has no code */
  const isFnRow = (r) => r.remap === FN_CODE || (r.name === "Fn" && r.remap === 0);
  /* what a key types on the main layer under any override: "fn" or the code (its remap or the printed one) */
  const codeOfRow = (r) => (isFnRow(r) ? "fn" : r.remap || printedOf(r.name));
  /* the factory Fn+key for display: by the code the key types (the firmware's built-ins follow moved keycaps) */
  const builtinOf = (r) => (isFnRow(r) ? "" : BUILTIN[r.remap || printedOf(r.name)] || "");
  const countOf = (L, what) => L.rows.reduce((s, r) => s + (r.main === what) + (r.fn === what), 0);

  /* `remap KEY ...` that makes a key type code (a number or "fn"); null when it already does */
  function remapCmd(name, code, cur) {
    const want = code === "fn" ? (name === "Fn" ? 0 : FN_CODE) : code === printedOf(name) ? 0 : code;
    if ((cur | 0) === want) return null;
    return `remap ${name} ${want === 0 ? "default" : want === FN_CODE ? "fn" : hex(want)}`;
  }
  /* the commands that give a key a new meaning on a layer. target: {kind: "key", code} | {kind: "fn"} |
   * {kind: "macro", n, mode} | {kind: "act", name} | {kind: "off"} | {kind: "default"} -> {cmds, error} */
  function mainCmds(r, t) {
    const n = r.name, out = [];
    const clear = () => { /* what sits over the code: the override, an advanced role, a key role from «Настройки» */
      if (r.act0) out.push(`act ${n} default`);
      if (r.adv) out.push(`adv ${n} off`);
      if (r.role) out.push(`key ${n} hid`);
    };
    const remap = (code) => { const c = remapCmd(n, code, r.remap); if (c) out.push(c); };
    switch (t.kind) {
      case "key":
        if (!(t.code >= 0x04 && t.code <= 0xE7)) return { cmds: [], error: `Код ${hex(t.code | 0)} — не клавиша клавиатуры (нужен 0x04–0xE7).` };
        clear();
        remap(t.code);
        break;
      case "fn":
        clear();
        remap("fn");
        break;
      case "macro": {
        if (!(t.n >= 0 && t.n < MACROS)) return { cmds: [], error: "Выбери макрос." };
        if (n === "Fn" && isFnRow(r)) return { cmds: [], error: "У Fn нет своего кода: сначала назначь ей клавишу, потом вешай макрос." };
        const mode = (t.mode | 0) % 3;
        if (r.act0) out.push(`act ${n} default`);
        if (r.role) out.push(`key ${n} hid`);
        if (r.remap === FN_CODE) out.push(`remap ${n} default`); /* an Fn key has no advanced role */
        if (r.advMacro !== t.n || r.advMode !== mode) out.push(`adv ${n} macro ${t.n} ${MODE_ARG[mode]}`);
        break;
      }
      case "act":
        if (!t.name || t.name === "off") return { cmds: [], error: "Выбери функцию." };
        if (r.sys0 !== t.name) out.push(`act ${n} ${t.name}`);
        break;
      case "off":
        if (r.act0 !== 1) out.push(`act ${n} off`);
        break;
      case "default":
        clear();
        if (r.remap) out.push(`remap ${n} default`);
        break;
      default:
        return { cmds: [], error: "Неизвестное назначение." };
    }
    return { cmds: out };
  }
  function fnCmds(r, t) {
    const n = r.name, out = [];
    if (r.main === "fn") return { cmds: [], error: "Это сама Fn — с зажатой Fn у неё нет своего действия." };
    const setFn = (v) => { /* an override sits over fnmap: clear it first (`act .. fn default` clears fnmap too) */
      if (r.act1) out.push(`act ${n} fn default`);
      out.push(`fnmap ${n} ${v}`);
    };
    switch (t.kind) {
      case "key":
        if (!(t.code >= 0x04 && t.code <= 0xE7)) return { cmds: [], error: `Код ${hex(t.code | 0)} — не клавиша клавиатуры (нужен 0x04–0xE7).` };
        if (r.act1 || r.fnmap !== t.code) setFn(hex(t.code));
        break;
      case "macro":
        if (!(t.n >= 0 && t.n < MACROS)) return { cmds: [], error: "Выбери макрос." };
        if (r.act1 || r.fnmap !== MACRO_FN + t.n) setFn(`macro ${t.n}`);
        break;
      case "act":
        if (!t.name || t.name === "off") return { cmds: [], error: "Выбери функцию." };
        if (r.fnmap) out.push(`fnmap ${n} default`);
        if (r.sys1 !== t.name) out.push(`act ${n} fn ${t.name}`);
        break;
      case "off":
        if (r.fnmap) out.push(`fnmap ${n} default`);
        if (r.act1 !== 1) out.push(`act ${n} fn off`);
        break;
      case "default":
        if (r.act1) out.push(`act ${n} fn default`);
        else if (r.fnmap) out.push(`fnmap ${n} default`);
        break;
      case "fn":
        return { cmds: [], error: "Fn назначается на обычном слое." };
      default:
        return { cmds: [], error: "Неизвестное назначение." };
    }
    return { cmds: out };
  }
  const editCmds = (r, layer, t) => (layer === "fn" ? fnCmds(r, t) : mainCmds(r, t));
  /* two keys trade places like keycaps: what they type (Fn included), their Fn layer, the functions and macros on
   * them - one firmware command, so the connection rule only sees the end (two remaps would pass a moment with no E and
   * pin Bluetooth 1 to a key). The actuation point stays with the switch underneath */
  function swapCmds(a, b) {
    if (a.name === b.name) return { cmds: [], error: "Это одна и та же клавиша." };
    const same = ["main", "fn", "remap", "act0", "act1", "fnmap"].every((f) => a[f] === b[f]);
    if (same || (a.main === "fn" && b.main === "fn" && a.fnmap === b.fnmap && a.act1 === b.act1))
      return { cmds: [], error: a.main === "fn" ? "Обе клавиши — Fn: менять нечего." : "Клавиши делают одно и то же: менять нечего." };
    return { cmds: [`swap ${a.name} ${b.name}`] };
  }
  /* «Вернуть всю раскладку»: remaps, overrides and the Fn layer, and the macros hung on keys (adv type 4) */
  const resetCmds = (L) => ["layout reset", ...(L ? L.rows.filter((r) => r.adv === 4).map((r) => `adv ${r.name} off`) : [])];

  /* ---------- what a key does, in words and on the keycap ---------- */
  /* -> {color, label, group, own, mine, off, dim}; mine: a built-in the user put there (an orange dot) */
  function lookOf(r, layer) {
    const fnL = layer === "fn", w = parseWhat(fnL ? r.fn : r.main);
    if (fnL && r.main === "fn") return { group: "fn", color: GROUPS.fn[1], label: "Fn" };
    switch (w.t) {
      case "none": return { dim: true, label: "" };
      case "off": return { off: true, label: "выкл" };
      case "fn": return { group: "fn", color: GROUPS.fn[1], label: r.name === "Fn" ? "" : "Fn" };
      case "sys": {
        const a = actInfo(w.name);
        return { group: a.group, color: a.group ? GROUPS[a.group][1] : OWN, label: a.short, mine: (fnL ? r.sys1 : r.sys0) === w.name };
      }
      case "macro": return { color: OWN, label: "Макрос " + w.n, own: true };
      case "key":
        if (fnL) return r.fnmap ? { color: OWN, label: capOf(w.code), own: true } : { group: "fkey", color: GROUPS.fkey[1], label: capOf(w.code) };
        return w.code === printedOf(r.name) ? { label: "" } : { color: OWN, label: capOf(w.code), own: true };
      default: return { color: OWN, label: (ROLES[w.t] || [w.t])[0], own: true };
    }
  }
  /* what the key does, after its name: "печатает A", "играет макрос 2", "— Bluetooth 1", "ничего не делает" */
  function phrase(r, layer, macroMode) {
    const fnL = layer === "fn", w = parseWhat(fnL ? r.fn : r.main);
    if (fnL && r.main === "fn") return "— сама клавиша Fn";
    switch (w.t) {
      case "none": case "off": return "ничего не делает";
      case "fn": return "— клавиша Fn";
      case "sys": return "— " + plainOf(w.name);
      case "macro": return `играет макрос ${w.n}` + (fnL || macroMode === false ? "" : ` (${MODE[r.advMode] || MODE[0]})`);
      case "key": return (fnL ? "шлёт " : "печатает ") + nameOf(w.code);
      default: return "— " + (ROLES[w.t] || [w.t, w.t])[1];
    }
  }

  /* ---------- notes: what the keyboard changed on its own ("ok note: bt1 back on Fn+E (the last one)") ---------- */
  function notesOf(r) {
    const out = [];
    for (const l of [...((r && r.lines) || []), (r && r.end) || ""]) {
      const m = /\bnote:\s*(.+)$/.exec(l);
      if (m) out.push(...m[1].split(/;\s+/).map((s) => s.trim()).filter(Boolean));
    }
    return out;
  }
  const parseNote = (note) => { const m = /^(\S+) back on (Fn\+)?(\S+)/.exec(note); return m ? { what: m[1], fn: !!m[2], key: m[3] } : null; };
  function noteRu(note) {
    const p = parseNote(note);
    if (!p) return "Клавиатура: " + note;
    const where = (p.fn ? "Fn + " : "") + keyName(p.key);
    if (p.what.toLowerCase() === "fn") return `Fn осталась на ${where}: одна Fn есть всегда.`;
    const a = actInfo(p.what);
    return `«${plainOf(p.what)}» вернулась на ${where}: это была последняя` +
      (CONN.includes(p.what) ? ", а без неё не подключиться." : ".");
  }
  /* drop the notes the final layout no longer shows: a swap passes a moment when no key types one of the codes */
  function liveNotes(notes, L) {
    return [...new Set(notes)].filter((note) => {
      const p = parseNote(note), r = p && L && L.by[p.key];
      if (!r) return true;
      if (p.what.toLowerCase() === "fn") return r.main === "fn";
      return (p.fn ? r.fn : r.main) === "sys:" + p.what;
    });
  }

  /* ---------- a model of the firmware's console for the layout and macros: the demo runs on it, the tests check the
   * generated commands with it. Rules as the firmware keeps them: at least one Fn (the printed Fn stays Fn while no
   * other key is), and every connection action somewhere (if none is left, it is back on its home key, Fn layer) */
  function makeModel(opt) {
    opt = opt || {};
    const m = { safe: opt.safe ? 1 : 0, keys: {}, adv: {}, macros: {}, fx: { off: 0, win: 0, mac: 0 }, game: 0 };
    const clear = () => { for (const n of NAMES) m.keys[n] = { remap: 0, act0: 0, fnmap: 0, act1: 0 }; };
    clear();
    const find = (s) => NAMES.find((n) => n.toLowerCase() === String(s).toLowerCase());
    const MAC = { 0xE3: 0xE2, 0xE2: 0xE3, 0xE6: 0xE7 }; /* Mac mode (keyboard.c keymap_code): Option, Command */
    const typed = (n) => {
      const v = m.keys[n].remap;
      if (v && v !== FN_CODE) return v;
      const p = printedOf(n);
      return m.fx.mac && !m.safe && MAC[p] ? MAC[p] : p;
    };
    const sys = (id) => (id === 1 ? "off" : "sys:" + ACTION_IDS[id - 1]);
    function codeOf(v) { /* 0xHH, a number or a key name -> 0x01..0xE7, else -1 */
      let c = -1;
      if (/^0x[0-9a-f]{1,2}$/i.test(v)) c = parseInt(v, 16);
      else if (/^\d+$/.test(v)) c = +v;
      else if (find(v)) c = printedOf(find(v)) || -1;
      return c >= 1 && c <= 0xE7 ? c : -1;
    }
    m.view = function () { /* -> {main, fn, kept}: what every key does now, and the rules that had to step in */
      const fnSet = new Set(NAMES.filter((n) => m.keys[n].remap === FN_CODE && !m.keys[n].act0));
      const kept = [];
      if (m.keys.Fn.remap === 0 && !m.keys.Fn.act0) fnSet.add("Fn");
      else if (!fnSet.size) { fnSet.add("Fn"); kept.push("fn"); }
      const main = {}, fn = {};
      for (const n of NAMES) {
        const k = m.keys[n], c = typed(n);
        if (fnSet.has(n)) { main[n] = "fn"; fn[n] = ""; continue; }
        main[n] = k.act0 ? sys(k.act0) : m.adv[n] ? "macro:" + m.adv[n][0] : c ? "key:" + hex2(c) : "off";
        const row = "1234567890-=".indexOf(NAMES.find((x) => printedOf(x) === c) || "");
        const media = m.fx.frow && !m.safe && row >= 0 && MEDIA_ROW[row] ? "sys:" + MEDIA_ROW[row] : "";
        fn[n] = k.act1 ? sys(k.act1) : k.fnmap >= MACRO_FN ? "macro:" + (k.fnmap - MACRO_FN) : k.fnmap ? "key:" + hex2(k.fnmap) : media || BUILTIN[c] || "";
      }
      for (const a of CONN) {
        const s = "sys:" + a;
        if (NAMES.some((n) => main[n] === s || fn[n] === s)) continue;
        fn[ACT[a].home] = s;
        kept.push(a);
      }
      return { main, fn, kept };
    };
    m.json = function () {
      const v = m.view();
      return JSON.stringify({ safe: m.safe, actions: ACTION_IDS,
        keys: NAMES.map((n) => { const k = m.keys[n]; return [n, k.remap, k.act0, k.fnmap, k.act1, v.main[n], v.fn[n]]; }) });
    };
    const USAGE_MAP = "usage: remap NAME KEY|0xCODE|fn|default, fnmap NAME KEY|0xCODE|macro N|default";
    const USAGE_ACT = "usage: act NAME [fn] ACTION|off|default";
    const noteFor = (x) => (x === "fn" ? "fn back on Fn (the last one)" : `${x} back on Fn+${ACT[x].home} (the last one)`);
    m.exec = function (line) {
      line = String(line).trim();
      const ok = (lines) => ({ ok: true, lines: lines || [], error: null, end: "ok" });
      const err = (e) => ({ ok: false, lines: [], error: e, end: "error " + e });
      const before = m.view().kept;
      const saved = () => {
        const fresh = m.view().kept.filter((x) => !before.includes(x));
        return { ok: true, lines: [], error: null, end: fresh.length ? "ok note: " + fresh.map(noteFor).join("; ") : "ok saved" };
      };
      let r, n;
      if (line === "layout json") return ok([m.json()]);
      if (line === "layout reset") { clear(); return saved(); }
      if (line === "layout" || line.startsWith("layout ")) return err("usage: layout json | layout reset");
      if (line === "safe") return ok(["safe " + m.safe]);
      if (line === "safe off") { m.safe = 0; return ok(); }
      if ((r = /^swap (\S+) (\S+)$/.exec(line))) { /* actions.c swap_command: everything a keycap carries */
        const a = find(r[1]), b = find(r[2]);
        if (!a || !b || a === b) return err("usage: swap KEY KEY (two different keys)");
        const raw = (x) => m.keys[x].remap || printedOf(x) || FN_CODE;
        const back = (x, v) => (v === printedOf(x) || (v === FN_CODE && !printedOf(x)) ? 0 : v);
        const A = m.keys[a], B = m.keys[b], ra = raw(a), rb = raw(b);
        A.remap = back(a, rb);
        B.remap = back(b, ra);
        for (const f of ["fnmap", "act0", "act1"]) [A[f], B[f]] = [B[f], A[f]];
        const ta = m.adv[a], tb = m.adv[b];
        delete m.adv[a];
        delete m.adv[b];
        if (tb) m.adv[a] = tb;
        if (ta) m.adv[b] = ta;
        const res = saved();
        res.end = res.end.replace("ok saved", "ok swapped");
        return res;
      }
      if ((r = /^remap (\S+) (\S+)$/.exec(line)) && (n = find(r[1]))) {
        const v = r[2] === "default" ? 0 : r[2] === "fn" ? FN_CODE : codeOf(r[2]);
        if (v < 0) return err(USAGE_MAP);
        m.keys[n].remap = v;
        if (v === FN_CODE) delete m.adv[n]; /* an Fn key has no advanced role (main.c) */
        return saved();
      }
      if ((r = /^fnmap (\S+) (.+)$/.exec(line)) && (n = find(r[1]))) {
        const q = /^macro (\d+)$/.exec(r[2]);
        const v = r[2] === "default" ? 0 : q ? (+q[1] < MACROS ? MACRO_FN + +q[1] : -1) : codeOf(r[2]);
        if (v < 0) return err(USAGE_MAP);
        Object.assign(m.keys[n], { fnmap: v, act1: 0 }); /* the latest assignment of Fn+key wins */
        return saved();
      }
      if (/^(remap|fnmap) /.test(line)) return err(USAGE_MAP);
      if ((r = /^act (\S+) (?:(fn) )?(\S+)$/.exec(line)) && (n = find(r[1]))) {
        const id = r[3] === "default" ? 0 : ACTION_IDS.indexOf(r[3]) + 1;
        if (!id && r[3] !== "default") return err(USAGE_ACT);
        if (r[2]) Object.assign(m.keys[n], { act1: id, fnmap: 0 }); /* `act KEY fn default` clears fnmap too */
        else m.keys[n].act0 = id;
        return saved();
      }
      if (line.startsWith("act ")) return err(USAGE_ACT);
      if ((r = /^key (\S+) (hid|key)$/.exec(line)) && find(r[1])) return { ok: true, lines: [], error: null, end: "ok saved" };
      if (line === "adv json")
        return ok([JSON.stringify({ adv: NAMES.filter((x) => m.adv[x]).map((x) => [x, 4, m.adv[x][0], m.adv[x][1], 0, 0, 0, 0, 0, 0, 0, 0, 0]) })]);
      if ((r = /^adv (\S+) (.+)$/.exec(line)) && (n = find(r[1]))) {
        const w = r[2].trim().split(/\s+/);
        if (w[0] === "off") { delete m.adv[n]; return saved(); }
        if (w[0] === "macro" && /^\d+$/.test(w[1] || "") && +w[1] < MACROS) {
          m.adv[n] = [+w[1], w[2] && w[2][0] === "t" ? 1 : w[2] && w[2][0] === "h" ? 2 : 0];
          return saved();
        }
      }
      if (line.startsWith("adv ")) return err("usage: adv NAME off | mt TAP HOLD [MS] | toggle [KEY] | dks D1 D2 KEY:MASK [KEY:MASK ..] | macro N [once|toggle|hold]");
      if (line === "macro json")
        return ok([JSON.stringify({ macros: Object.keys(m.macros).map(Number).sort((a, b) => a - b).map((i) => ({ n: i, hex: m.macros[i] })) })]);
      if ((r = /^macro (\d+) (?:text (.+)|(clear|play))$/.exec(line)) && +r[1] < MACROS) {
        if (r[2] !== undefined) m.macros[+r[1]] = encodeText(r[2]);
        else if (r[3] === "clear") delete m.macros[+r[1]];
        else if (!m.macros[+r[1]]) return err("macro: empty");
        return ok();
      }
      if (line === "fx json") return ok([JSON.stringify(m.fx)]);
      if (line === "profile json") return ok([JSON.stringify({ active: 0, profiles: [0, 1, 2, 3].map((i) => ({ name: "", used: i ? 0 : 1 })) })]);
      if (line === "cfg json") {
        const keys = NAMES.map((x) => [x, 0, 0, 0, 0, 0, 0, 0, 0, 0, m.keys[x].remap, m.keys[x].fnmap, m.adv[x] ? 4 : 0, printedOf(x)]);
        return ok([JSON.stringify({ game: m.game, keys })]);
      }
      if ((r = /^os (win|mac)$/.exec(line))) { m.fx.mac = m.fx.frow = r[1] === "mac" ? 1 : 0; return ok(); }
      return err("commands: layout json|reset, remap, fnmap, act, adv, macro, safe, ...");
    };
    return m;
  }

  const API = { NAMES, GROUPS, FN, ACTIONS, ACT, ACTION_IDS, CONN, BUILTIN, ROLES, MODE, MODE_ARG, FN_CODE, MACRO_FN,
    keyName, hex, hex2, actInfo, plainOf, actionGroups, decode, describe, encodeText, parseWhat, parseLayout, isFnRow, codeOfRow, builtinOf,
    countOf, remapCmd, mainCmds, fnCmds, editCmds, swapCmds, resetCmds, lookOf, phrase, notesOf, noteRu, liveNotes,
    hidOfEvent, makeModel };
  if (typeof module !== "undefined" && module.exports) module.exports = API;
  if (typeof window === "undefined" || typeof document === "undefined" || !window.keytrace) return;

  /* ================= screen ================= */
  const K = window.keytrace;
  let model = null;
  const DEMO_SEED = ["macro 0 text Hello, world!", "macro 1 text git status", "remap CapsLock 0xe0", "remap RCtrl fn",
    "fnmap Home 0x4d", "fnmap Backspace 0x4c", "fnmap J macro 0", "act PageDown fn effect_prev", "adv PageUp macro 1 once"];
  function demoModel() {
    if (model) return model;
    model = makeModel({ safe: new URLSearchParams(location.search).get("safe") === "1" });
    for (const c of DEMO_SEED) { const r = model.exec(c); if (!r.ok) console.warn("fnkeys demo:", c, r.error); }
    return model;
  }
  K.fnkeysApi = Object.assign({ demoModel }, API); /* for checks in the page */

  const sec = K.addTab("fn", "Fn и макросы");
  sec.innerHTML = `
    <div class="panel">
      <div class="panel-head">
        <div><h2>Раскладка и слой Fn</h2><p class="fk-small">Нажми клавишу на схеме — справа видно, что она делает, и можно назначить другое: клавишу, Fn, макрос, встроенную функцию или ничего. Обычный слой — просто нажатие, слой Fn — с зажатой Fn. Цвета — группы встроенных функций, оранжевые — твои назначения, тусклые — ничего.</p></div>
        <div class="fk-os"><span class="fk-small" title="Запоминается в профиле: у каждого профиля своя система">Система профиля</span><div class="seg" id="fk-os"><button data-os="win">Windows</button><button data-os="mac">Mac</button></div></div>
      </div>
      <div id="fk-safe"></div>
      <div class="fk-chips" id="fk-chips"></div>
      <div class="fk-tools">
        <div class="seg" id="fk-layer" role="group" aria-label="Слой"><button data-layer="main">Обычный слой</button><button data-layer="fn">Слой Fn</button></div>
        <span class="fk-lstate" id="fk-lstate"></span>
        <span class="fk-gap"></span>
        <button class="btn" id="fk-swap" aria-pressed="false" title="Для переставленных колпачков: две клавиши обменяются тем, что печатают">Поменять местами</button>
        <button class="btn ghost" id="fk-reset">Вернуть всю раскладку</button>
      </div>
      <div id="fk-confirm"></div>
      <div class="fk-stage">
        <div class="fk-kbwrap"><div class="kb fk-kb" id="fk-kb"></div><div class="fk-legend" id="fk-legend"></div></div>
        <aside class="fk-info" id="fk-info"></aside>
      </div>
      <p class="fk-small fk-rules">Клавиатура всегда оставляет хотя бы одну Fn и по одной кнопке каждого подключения — Bluetooth 1–3, 2,4 ГГц, USB: если убрать последнюю, она вернётся на своё место. Раскладка у каждого профиля своя.</p>
    </div>
    <div class="panel">
      <div class="panel-head"><div><h2>Макросы</h2><p class="fk-small">Хранятся в памяти самой клавиатуры (16 штук) и играются ею — на любом компьютере, по проводу и по Bluetooth, без программ. Записать можно с клавиатуры (Fn+Q, набрать, Fn+Q, нажать клавишу), текстом здесь или в приложении MonsGeek.</p></div></div>
      <div id="fk-macros" class="fk-macros"></div>
      <div class="fk-new">
        <h3>Новый макрос из текста</h3>
        <div class="fk-row">
          <input id="fk-text" class="fk-input" maxlength="40" placeholder="Например: Hello, world!" autocomplete="off" aria-label="Текст макроса">
          <button class="btn primary" id="fk-add">Записать</button>
        </div>
        <p class="fk-small">Набирается латиницей по раскладке US (Shift где нужно), 10 мс на клавишу. Русский текст — через запись с клавиатуры Fn+Q в русской раскладке.</p>
      </div>
      <p class="fk-state" id="fk-state"></p>
    </div>`;
  const $ = (id) => document.getElementById(id);
  const esc = (s) => String(s).replace(/[&<>"']/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;", "'": "&#39;" }[c]));
  const sleep = (t) => new Promise((res) => setTimeout(res, t));
  const keys = K.buildKeyboard($("fk-kb"));
  for (const [n, el] of Object.entries(keys)) {
    el.dataset.k = n;
    el.tabIndex = 0;
    el.setAttribute("role", "button");
  }
  const DEFAULT = parseLayout(makeModel().exec("layout json").lines); /* the factory map: the view without a keyboard */

  const st = { fx: {}, prof: null, cfg: null, adv: [], macros: [], layout: null, noLayout: false, loading: null, reading: false };
  const ui = { layer: "fn", sel: "Fn", swap: false, swapA: null, resetAsk: false, busy: false,
               capture: false, captureTimer: 0, eatUp: null, ed: null, edFor: "", msg: null };
  const live = () => K.demo || !!(K.board && K.board.connected);
  const editable = () => live() && !!st.layout;
  function oldLayout() { /* firmware before `layout json`: the factory map plus the own Fn keys of cfg json (column 12) */
    const L = parseLayout(makeModel().exec("layout json").lines);
    for (const t of (st.cfg && st.cfg.keys) || []) {
      const r = L.by[t[0]], f = t[11] | 0;
      if (r && f && r.main !== "fn") { r.fnmap = f; r.fn = f >= MACRO_FN ? "macro:" + (f - MACRO_FN) : "key:" + hex2(f); }
    }
    return L;
  }
  const layout = () => st.layout || (st.noLayout && st.cfg ? oldLayout() : DEFAULT);
  const macroText = (n) => {
    const m = st.macros.find((x) => x.n === n);
    if (!m) return "";
    const s = describe(decode(m.hex).ev), t = s.text ? `«${s.text}»` : s.keys;
    return t.length > 34 ? t.slice(0, 33) + "…" : t;
  };
  const titleOf = (r, layer) => (layer === "fn" ? (r.main === "fn" ? "Fn" : "Fn + " + keyName(r.name)) : keyName(r.name));

  /* ---------- the keyboard picture, the toolbar ---------- */
  function activeSet() { /* the modes that are on: their keys light up */
    const on = new Set();
    if (st.cfg && st.cfg.game & 1) on.add("sys:game");
    if (st.fx.win) on.add("sys:winlock");
    if (st.fx.off) on.add("sys:lights");
    if (st.fx.mac) on.add("sys:os");
    if (st.prof) on.add("sys:profile" + (st.prof.active + 1));
    return on;
  }
  function paintKeys() {
    const L = layout(), on = activeSet();
    for (const [name, el] of Object.entries(keys)) {
      const r = L.by[name];
      if (!r) continue;
      const lk = lookOf(r, ui.layer), title = `${titleOf(r, ui.layer)} ${phrase(r, ui.layer)}`;
      el.classList.toggle("fk-on", !!lk.color);
      el.classList.toggle("fk-off", !!lk.off);
      el.classList.toggle("fk-dim", !!lk.dim);
      el.classList.toggle("fk-mine", !!lk.mine);
      el.classList.toggle("fk-act", on.has(ui.layer === "fn" ? r.fn : r.main));
      el.classList.toggle("fk-sel", !ui.swap && name === ui.sel);
      el.classList.toggle("fk-pick", ui.swap && name === ui.swapA);
      el.style.setProperty("--c", lk.color || "transparent");
      el.querySelector(".num").textContent = lk.label || "";
      el.title = title;
      el.setAttribute("aria-label", title);
      el.setAttribute("aria-pressed", String(!ui.swap && name === ui.sel));
    }
  }
  function paintHead() {
    const L = layout();
    const chips = [];
    if (st.prof && st.prof.profiles && st.prof.profiles[st.prof.active])
      chips.push(`Профиль ${st.prof.active + 1}${st.prof.profiles[st.prof.active].name ? " · " + esc(st.prof.profiles[st.prof.active].name) : ""}`);
    if (st.cfg && st.cfg.game & 1) chips.push("Игровой режим включён");
    if (st.fx.win) chips.push("Win-замок");
    if (st.fx.off) chips.push("Подсветка выключена");
    $("fk-chips").innerHTML = chips.map((c) => `<span class="fk-chip">${c}</span>`).join("");
    for (const b of $("fk-os").children) b.classList.toggle("on", (b.dataset.os === "mac") === !!st.fx.mac);
    for (const b of $("fk-layer").children) {
      b.classList.toggle("on", b.dataset.layer === ui.layer);
      b.setAttribute("aria-pressed", String(b.dataset.layer === ui.layer));
    }
    $("fk-safe").innerHTML = live() && L.safe ? `<div class="fk-safe" role="status">
        <div><b>Безопасный режим.</b> Клавиатуру включили с зажатой Fn, поэтому сейчас всё работает как с завода. Твоя раскладка сохранена и не тронута: она вернётся после перезагрузки или по кнопке.</div>
        <button class="btn" data-act="safe-off"${ui.busy ? " disabled" : ""}>Выйти из безопасного режима</button></div>` : "";
    const can = editable() && !ui.busy;
    $("fk-swap").disabled = !can;
    $("fk-swap").classList.toggle("on", ui.swap);
    $("fk-swap").setAttribute("aria-pressed", String(ui.swap));
    $("fk-reset").disabled = !can || ui.resetAsk;
    $("fk-confirm").innerHTML = ui.resetAsk ? `<div class="fk-confirm" role="group" aria-labelledby="fk-confirm-t">
        <p id="fk-confirm-t"><b>Вернуть заводскую раскладку?</b> В активном профиле все клавиши обоих слоёв станут как с завода: переназначения, Fn, встроенные функции и макросы на клавишах. Сами макросы, точки срабатывания, подсветка и другие профили останутся.</p>
        <div class="fk-row"><button class="btn fk-danger" data-act="reset-yes">Да, вернуть</button><button class="btn ghost" data-act="reset-no">Отмена</button></div></div>` : "";
    $("fk-lstate").textContent = st.reading ? "читаю…" : K.demo ? "Демо — клавиатура не трогается"
      : !live() ? "Не подключена — это заводская карта" : st.noLayout ? "Прошивка без редактора раскладки — обнови её" : "";
  }
  $("fk-legend").innerHTML = ["conn", "prof", "bat", "light", "react", "menu", "keys", "demo", "text", "fkey", "fn"]
    .map((g) => `<span><i style="--c:${GROUPS[g][1]}"></i>${GROUPS[g][0]}</span>`).join("") +
    `<span><i style="--c:${OWN}"></i>Твои назначения</span><span><i class="fk-lg-dot"></i>встроенная функция, которую ты переставил</span>` +
    `<span><i class="fk-lg-off"></i>выключена</span>`;

  /* ---------- the panel on the right: what the key does, the editor ---------- */
  const KINDS = [["key", "Клавиша"], ["fn", "Fn"], ["macro", "Макрос"], ["act", "Встроенная функция"], ["off", "Ничего"], ["default", "Как было"]];
  const CODE_GROUPS = [["letters", "Буквы"], ["digits", "Цифры и знаки"], ["edit", "Управление"], ["f", "F1–F24"],
                       ["mods", "Модификаторы"], ["num", "Цифровой блок"], ["other", "Прочее"]];
  function edFrom(r, layer) { /* the editor starts from what the key does now */
    const fnL = layer === "fn", w = parseWhat(fnL ? r.fn : r.main);
    const ed = { kind: "key", code: fnL ? 0 : printedOf(r.name), macro: st.macros.length ? st.macros[0].n : 0, mode: 0, act: "" };
    if (w.t === "key") ed.code = w.code;
    else if (w.t === "macro") Object.assign(ed, { kind: "macro", macro: w.n, mode: fnL ? 0 : r.advMode });
    else if (w.t === "sys") Object.assign(ed, { kind: "act", act: w.name });
    else if (w.t === "off") ed.kind = "off";
    else if (w.t === "fn") ed.kind = "fn";
    return ed;
  }
  function edOf(r) {
    const id = r.name + "|" + ui.layer;
    if (ui.edFor !== id || !ui.ed) { ui.ed = edFrom(r, ui.layer); ui.edFor = id; }
    return ui.ed;
  }
  const targetOf = (ed) => (ed.kind === "key" ? (ed.code ? { kind: "key", code: ed.code } : { error: "Выбери клавишу из списка или нажми её." })
    : ed.kind === "macro" ? { kind: "macro", n: ed.macro, mode: ed.mode }
    : ed.kind === "act" ? (ed.act ? { kind: "act", name: ed.act } : { error: "Выбери функцию из списка." })
    : { kind: ed.kind });

  function headOf(r, lk, w, fnL) { /* [group line, colour] */
    if (fnL && r.main === "fn") return GROUPS.fn;
    if (w.t === "sys") return [(lk.group ? GROUPS[lk.group][0] : "Встроенная функция") + (lk.mine ? " · переставлена тобой" : ""), lk.color];
    if (lk.group) return GROUPS[lk.group];
    if (lk.own) return [ROLES[w.t] ? "Из вкладки «Настройки»" : "Твоё назначение", OWN];
    if (lk.off) return ["Выключена", NONE];
    if (lk.dim) return ["Свободная клавиша", NONE];
    return ["Как напечатано", NONE];
  }
  function descOf(r, w, fnL) {
    if (fnL && r.main === "fn") return FN.Fn[2];
    if (w.t === "sys") return actInfo(w.name).desc;
    if (w.t === "macro") return macroText(w.n) ? "Макрос печатает: " + macroText(w.n) : "";
    if (fnL && w.t === "key" && !r.fnmap && !r.act1) return "Встроенное: ряда F на 68 клавишах нет, поэтому F1–F12 — на цифровом ряду с Fn.";
    if (fnL && w.t === "none") return editable() ? "Свободно: назначь ниже клавишу, макрос или встроенную функцию." : FREE;
    if (fnL && w.t === "off" && builtinOf(r)) return `Встроенное «${shortOf(builtinOf(r))}» здесь отключено.`;
    if (!fnL && w.t === "fn") return "Пока держишь её, работает слой Fn.";
    return "";
  }
  const shortOf = (what) => { const w = parseWhat(what); return w.t === "sys" ? plainOf(w.name) : w.t === "key" ? nameOf(w.code) : "ничего"; };
  function hintsOf(L, r, w, fnL) {
    const h = [];
    if (L.safe && live()) h.push("Безопасный режим: изменения сохранятся, но заработают после выхода из него.");
    if (!editable()) return h;
    if (!fnL && r.main === "fn" && L.rows.filter((x) => x.main === "fn").length === 1)
      h.push("Это единственная Fn. Назначишь ей другое — клавиатура оставит Fn здесь. Чтобы перенести Fn, сначала сделай Fn другую клавишу: выбери её и нажми «Fn».");
    if (w.t === "sys" && CONN.includes(w.name) && countOf(L, "sys:" + w.name) === 1) {
      const a = actInfo(w.name);
      h.push(`Это единственная кнопка «${plainOf(a.name)}». Уберёшь — клавиатура вернёт её на Fn + ${keyName(a.home)}: без неё не подключиться.`);
    }
    if (!fnL && ROLES[w.t]) h.push(`${ROLES[w.t][0]} задаётся во вкладке «Настройки». Новое назначение здесь его снимет.`);
    return h;
  }
  function codeOptions(cur) {
    return `<option value=""${cur ? "" : " selected"} disabled>— выбери —</option>` + CODE_GROUPS.map(([g, label]) =>
      `<optgroup label="${label}">${USAGES.filter((u) => u.g === g).map((u) =>
        `<option value="${u.c}"${u.c === cur ? " selected" : ""}>${esc(u.name)}</option>`).join("")}</optgroup>`).join("");
  }
  function actOptions(cur, actions) {
    return `<option value=""${cur ? "" : " selected"} disabled>— выбери —</option>` + actionGroups(actions).map((g) =>
      `<optgroup label="${esc(g.label)}">${g.names.map((a) => `<option value="${esc(a)}"${a === cur ? " selected" : ""}>${esc(actInfo(a).long)}</option>`).join("")}</optgroup>`).join("");
  }
  function bodyOf(r, fnL, ed, L) { /* -> {html, block}: block = why «Применить» can't go */
    const X = keyName(r.name), sel = (k, inner, label) =>
      `<label class="fk-field"><span>${label}</span><select class="fk-sel" data-ed="${k}" data-focus="${k}"${ui.busy ? " disabled" : ""}>${inner}</select></label>`;
    switch (ed.kind) {
      case "key":
        return { html: sel("code", codeOptions(ed.code), "Код клавиши") +
          `<button type="button" class="btn fk-capture${ui.capture ? " on" : ""}" data-act="capture" data-focus="capture" aria-pressed="${ui.capture}"${ui.busy ? " disabled" : ""}>${ui.capture ? "Жду нажатия… (сюда ещё раз — отмена)" : "⌨ Нажми нужную клавишу"}</button>` +
          `<p class="fk-small">${fnL ? `Fn + ${esc(X)} будет слать этот код.` : `${esc(X)} будет печатать это вместо своего.`} Нажать можно на любой клавиатуре компьютера, и на этой тоже.</p>` };
      case "fn":
        return { html: `<p class="fk-small">${esc(X)} станет Fn: пока держишь её, работает слой Fn. Остальные Fn остаются, пока им не назначишь другое.</p>` };
      case "macro":
        if (!st.macros.length) return { html: `<p class="fk-small">Макросов пока нет — запиши их ниже, в «Макросах».</p>`, block: true };
        if (!fnL && r.name === "Fn" && isFnRow(r)) return { html: `<p class="fk-small">У Fn нет своего кода: сначала назначь ей клавишу («Клавиша»), потом вешай макрос.</p>`, block: true };
        return { html: sel("macro", st.macros.map((m) => `<option value="${m.n}"${m.n === ed.macro ? " selected" : ""}>Макрос ${m.n}${macroText(m.n) ? " — " + esc(macroText(m.n)) : ""}</option>`).join(""), "Макрос") +
          (fnL ? "" : sel("mode", MODE.map((t, i) => `<option value="${i}"${i === ed.mode ? " selected" : ""}>${t}</option>`).join(""), "Как играть")) };
      case "act":
        return { html: sel("act", actOptions(ed.act, L.actions), "Функция") +
          (ed.act ? `<p class="fk-small">${esc(actInfo(ed.act).desc)}</p>` : "") +
          (fnL ? "" : `<p class="fk-small">Без Fn: ${esc(X)} перестанет печатать и будет делать это.</p>`) };
      case "off": {
        const b = fnL && builtinOf(r);
        return { html: `<p class="fk-small">${fnL ? `Fn + ${esc(X)} ничего не будет делать${b ? ` — встроенное «${esc(shortOf(b))}» отключится` : ""}.` : `${esc(X)} ничего не будет делать.`}</p>` };
      }
      case "default": {
        if (fnL) { const b = builtinOf(r); return { html: `<p class="fk-small">${b ? `Вернётся встроенное: «${esc(shortOf(b))}».` : `Fn + ${esc(X)} снова ничего не будет делать.`}</p>` }; }
        const extra = (r.adv && r.adv !== 4) || r.role ? " Заодно снимется роль из вкладки «Настройки»." : "";
        return { html: `<p class="fk-small">${r.name === "Fn" ? "Fn снова станет просто Fn." : `${esc(X)} снова будет печатать ${esc(nameOf(printedOf(r.name)))}.`}${extra}</p>` };
      }
    }
    return { html: "" };
  }
  const msgHtml = () => (ui.msg ? `<div class="fk-emsg${ui.msg.bad ? " bad" : ui.msg.good ? " good" : ""}" role="status">${esc(ui.msg.text)}${
    (ui.msg.notes || []).map((n) => `<div class="fk-note">${esc(n)}</div>`).join("")}</div>` : "");
  function infoHtml() {
    const L = layout(), r = L.by[ui.sel] || L.by.Fn, fnL = ui.layer === "fn";
    const w = parseWhat(fnL ? r.fn : r.main), lk = lookOf(r, ui.layer), head = headOf(r, lk, w, fnL), title = titleOf(r, ui.layer);
    const desc = descOf(r, w, fnL);
    let html = `<div class="fk-g">${esc(head[0])}</div><h3>${esc(title)}</h3>` +
      `<p class="fk-now">${fnL && r.main === "fn" ? "Это клавиша Fn." : esc(`${title} ${phrase(r, ui.layer)}.`)}</p>` +
      (desc ? `<p>${esc(desc)}</p>` : "") + hintsOf(L, r, w, fnL).map((h) => `<p class="fk-hint">${esc(h)}</p>`).join("");
    if (!live()) html += `<p class="fk-small fk-off-note">Подключи клавиатуру — тогда здесь можно назначить этой клавише другое.</p>`;
    else if (!st.layout) html += `<p class="fk-small fk-off-note">${st.reading ? "Читаю раскладку…" : "Чтобы менять раскладку здесь, обнови прошивку: эта не знает команды layout json."}</p>`;
    else if (fnL && r.main === "fn") html += `<p class="fk-small fk-off-note">С зажатой Fn у неё нет своего действия. Назначить ей другое можно на обычном слое.</p>`;
    else {
      const ed = edOf(r), body = bodyOf(r, fnL, ed, L);
      html += `<div class="fk-edit"><div class="fk-lbl" id="fk-kinds-l">Назначить ${fnL ? "на Fn + " : "клавише "}${esc(keyName(r.name))}</div>
        <div class="fk-kinds" role="group" aria-labelledby="fk-kinds-l">${KINDS.filter(([k]) => !(fnL && k === "fn")).map(([k, t]) =>
          `<button type="button" data-kind="${k}" data-focus="kind-${k}" aria-pressed="${ed.kind === k}"${ui.busy ? " disabled" : ""}>${t}</button>`).join("")}</div>
        <div class="fk-body">${body.html}</div>
        <div class="fk-row"><button class="btn primary" data-act="apply" data-focus="apply"${ui.busy || body.block ? " disabled" : ""}>${ui.busy ? "Сохраняю…" : "Применить"}</button></div></div>`;
    }
    return { html: html + msgHtml(), color: head[1] };
  }
  function swapHtml() {
    const a = ui.swapA;
    return { color: OWN, html: `<div class="fk-g">Поменять местами</div><h3>${a ? esc(keyName(a)) + " ↔ …" : "Выбери две клавиши"}</h3>
      <p>Для переставленных колпачков: две клавиши обменяются тем, что печатают на обычном слое. Если одна из них — Fn, Fn переедет на другую.</p>
      <p class="fk-now">${a ? "Теперь нажми вторую клавишу на схеме." : "Нажми первую клавишу на схеме."}</p>
      <div class="fk-row"><button class="btn" data-act="swap-cancel" data-focus="swap-cancel">Отмена</button></div>${msgHtml()}` };
  }
  function renderInfo(focus) {
    const box = $("fk-info"), act = document.activeElement;
    const keep = focus || (box.contains(act) && act.dataset.focus) || null;
    const { html, color } = ui.swap ? swapHtml() : infoHtml();
    box.innerHTML = html;
    box.style.setProperty("--c", color);
    if (keep) { const el = box.querySelector(`[data-focus="${keep}"]`); if (el && !el.disabled) el.focus(); }
  }
  function paint(focus) { paintKeys(); paintHead(); renderInfo(focus); }

  /* ---------- talking to the keyboard (or to the model in the demo) ---------- */
  async function talk(line) {
    if (K.demo) { await sleep(/ json$/.test(line) ? 5 : 40); return demoModel().exec(line); } /* a flash write takes ~30-60 ms */
    if (!K.board || !K.board.connected) return { ok: false, lines: [], error: "не подключена" };
    return K.board.cmd(line);
  }
  function failText(line, r) {
    const e = (r && r.error) || "";
    if (!e || e === "timeout") return `«${line}»: клавиатура не ответила`;
    if (/^commands:/.test(e)) return `«${line}»: прошивка не знает этой команды — обнови прошивку`;
    return `«${line}»: ответ «${e}»`;
  }
  async function cmd(line) {
    const r = await talk(line);
    if (!r || !r.ok) throw new Error(failText(line, r));
    return r.lines || [];
  }
  const json = async (line) => JSON.parse((await cmd(line)).find((l) => l.startsWith("{")) || "{}");
  const say = (t, bad) => { $("fk-state").textContent = t; $("fk-state").className = "fk-state" + (bad ? " bad" : ""); };
  async function loadLayout() {
    let r = null;
    try { r = await talk("layout json"); } catch (e) { /* gone */ }
    st.layout = r && r.ok ? parseLayout(r.lines, { adv: st.adv, cfg: st.cfg }) : null;
    st.noLayout = !st.layout;
  }
  function refresh() {
    if (st.loading) return st.loading;
    st.loading = (async () => {
      if (!live()) {
        Object.assign(st, { fx: {}, prof: null, cfg: null, adv: [], macros: [], layout: null, noLayout: false });
        ui.swap = false;
        ui.resetAsk = false;
        say("Подключи клавиатуру — появятся твои назначения, режим системы и макросы.");
        return;
      }
      st.reading = true;
      paintHead();
      try {
        st.fx = await json("fx json");
        st.prof = await json("profile json");
        st.cfg = await json("cfg json");
        st.adv = (await json("adv json")).adv || [];
        st.macros = (await json("macro json")).macros || [];
        say(K.demo ? "Демо: макросы живут в памяти страницы, клавиатура не трогается." : "");
      } catch (e) { say("Не прочиталось: " + e.message + " (нужна свежая прошивка)", true); }
      await loadLayout();
      ui.edFor = "";
    })().finally(() => { st.loading = null; st.reading = false; paintAll(); });
    return st.loading;
  }
  async function reload() { /* after a layout change: what the layout json rows lean on, and the rows */
    try { st.adv = (await json("adv json")).adv || []; } catch (e) { /* keep */ }
    try { st.cfg = await json("cfg json"); } catch (e) { /* keep */ }
    await loadLayout();
  }
  /* send commands in order, stop at the first error, read the layout back; done(layout) -> the message;
   * focus: the data-focus of the panel's control to keep the keyboard on afterwards */
  async function send(cmds, done, focus) {
    ui.busy = true;
    stopCapture();
    ui.msg = { text: "сохраняю…" };
    paint();
    const notes = [];
    let fail = null;
    for (const c of cmds) {
      const r = await talk(c);
      if (!r || !r.ok) { fail = failText(c, r); break; }
      notes.push(...notesOf(r));
    }
    await reload();
    ui.busy = false;
    ui.edFor = "";
    const tail = K.demo ? " (демо — клавиатура не трогалась)" : "";
    ui.msg = fail ? { text: "Не сохранилось: " + fail, bad: true }
      : { text: (st.layout ? done(st.layout) : "Готово.") + tail, good: true, notes: liveNotes(notes, st.layout).map(noteRu) };
    paintAll(focus);
  }
  function paintAll(focus) { paint(focus); macros(); }

  async function apply() {
    const L = st.layout, r = L && L.by[ui.sel];
    if (!r || ui.busy) return;
    const t = targetOf(ui.ed);
    const plan = t.error ? t : editCmds(r, ui.layer, t);
    if (plan.error) { ui.msg = { text: plan.error, bad: true }; return renderInfo(); }
    if (!plan.cmds.length) { ui.msg = { text: "Так уже и есть — менять нечего." }; return renderInfo(); }
    const layer = ui.layer, name = r.name;
    await send(plan.cmds, (L2) => `Готово: ${titleOf(L2.by[name], layer)} ${phrase(L2.by[name], layer)}.`, "apply");
  }
  async function swapPick(name) {
    if (!ui.swapA || ui.swapA === name) { ui.swapA = ui.swapA === name ? null : name; ui.msg = null; return paint(); }
    const L = st.layout, a = L.by[ui.swapA], b = L.by[name], plan = swapCmds(a, b);
    if (plan.error) { ui.msg = { text: plan.error, bad: true }; return paint(); }
    Object.assign(ui, { swap: false, swapA: null, sel: b.name, layer: "main" });
    await send(plan.cmds, (L2) => {
      const A = L2.by[a.name], B = L2.by[b.name], kn = (x) => keyName(x.name);
      return `${kn(A)} ↔ ${kn(B)}: клавиши поменялись целиком — что печатают, слой Fn, функции и макросы; точки срабатывания остались на местах. Теперь ${kn(A)} ${phrase(A, "main", false)}, ${kn(B)} ${phrase(B, "main", false)}. Переставь колпачки.`;
    });
  }
  function pick(name) {
    if (ui.busy) return;
    if (ui.swap) { if (editable()) swapPick(name); return; }
    if (ui.sel !== name) { ui.msg = null; stopCapture(); }
    ui.sel = name;
    paint();
  }

  /* «Нажми нужную клавишу»: the next keydown in the page becomes the code */
  function startCapture() {
    ui.capture = true;
    ui.msg = null;
    if (document.activeElement && document.activeElement.blur) document.activeElement.blur(); /* Space / Enter must not press a button */
    clearTimeout(ui.captureTimer);
    ui.captureTimer = setTimeout(() => {
      if (!ui.capture) return;
      stopCapture();
      ui.msg = { text: "Не дождался нажатия — попробуй ещё раз или выбери из списка.", bad: true };
      renderInfo();
    }, 15000);
    renderInfo();
  }
  function stopCapture() { ui.capture = false; clearTimeout(ui.captureTimer); }
  window.addEventListener("keydown", (e) => {
    if (!sec.classList.contains("active")) return;
    if (ui.capture) {
      e.preventDefault();
      e.stopImmediatePropagation();
      if (e.repeat) return;
      stopCapture();
      ui.eatUp = e.code;
      const c = hidOfEvent(e.code);
      if (!c) {
        ui.msg = { bad: true, text: e.code ? `«${e.code}» — не клавиша клавиатуры (медиаклавиши прошивка не назначает) или браузер её не различает. Выбери из списка.`
          : "Браузер не сказал, какая это клавиша. Выбери из списка." };
        return renderInfo("capture");
      }
      Object.assign(ui.ed, { kind: "key", code: c });
      ui.msg = { text: `Поймал: ${nameOf(c)}. Теперь «Применить».` };
      return renderInfo("apply");
    }
    if (e.key === "Escape" && (ui.swap || ui.resetAsk)) {
      Object.assign(ui, { swap: false, swapA: null, resetAsk: false, msg: null });
      paint();
    }
  }, true);
  window.addEventListener("keyup", (e) => {
    if (!ui.eatUp || e.code !== ui.eatUp) return;
    ui.eatUp = null;
    e.preventDefault();
    e.stopPropagation();
  }, true);
  window.addEventListener("contextmenu", (e) => { if (ui.capture || ui.eatUp === "ContextMenu") e.preventDefault(); }, true);

  /* ---------- wiring ---------- */
  $("fk-kb").addEventListener("click", (e) => { const el = e.target.closest(".key"); if (el) pick(el.dataset.k); });
  $("fk-kb").addEventListener("keydown", (e) => {
    const el = e.target.closest(".key");
    if (!el || (e.key !== "Enter" && e.key !== " ")) return;
    e.preventDefault();
    pick(el.dataset.k);
  });
  $("fk-layer").onclick = (e) => {
    const b = e.target.closest("button");
    if (!b || b.dataset.layer === ui.layer) return;
    ui.layer = b.dataset.layer;
    ui.msg = null;
    stopCapture();
    paint();
  };
  $("fk-swap").onclick = () => {
    Object.assign(ui, { swap: !ui.swap, swapA: null, msg: null, resetAsk: false });
    stopCapture();
    if (ui.swap) ui.layer = "main";
    paint();
  };
  $("fk-reset").onclick = () => {
    Object.assign(ui, { resetAsk: true, swap: false, swapA: null });
    paint();
    const no = sec.querySelector('[data-act="reset-no"]');
    if (no) no.focus();
  };
  sec.querySelector(".panel").addEventListener("click", (e) => {
    const b = e.target.closest("[data-act]");
    if (!b || b.disabled) return;
    const a = b.dataset.act;
    if (a === "reset-no") { ui.resetAsk = false; paint(); $("fk-reset").focus(); }
    else if (a === "reset-yes") {
      ui.resetAsk = false;
      send(resetCmds(st.layout), () => "Раскладка как с завода: оба слоя, все клавиши.").then(() => $("fk-reset").focus());
    }
    else if (a === "safe-off") send(["safe off"], () => "Безопасный режим выключен: снова работает твоя раскладка.");
  });
  $("fk-info").addEventListener("click", (e) => {
    const k = e.target.closest("[data-kind]");
    if (k && !k.disabled) {
      ui.ed.kind = k.dataset.kind;
      ui.msg = null;
      stopCapture();
      return renderInfo("kind-" + k.dataset.kind);
    }
    const b = e.target.closest("[data-act]");
    if (!b || b.disabled) return;
    if (b.dataset.act === "apply") apply();
    else if (b.dataset.act === "capture") { if (ui.capture) { stopCapture(); renderInfo("capture"); } else startCapture(); }
    else if (b.dataset.act === "swap-cancel") { Object.assign(ui, { swap: false, swapA: null, msg: null }); paint(); $("fk-swap").focus(); }
  });
  $("fk-info").addEventListener("change", (e) => {
    const f = e.target.dataset.ed;
    if (!f || !ui.ed) return;
    const v = e.target.value;
    if (f === "code") ui.ed.code = +v;
    else if (f === "macro") ui.ed.macro = +v;
    else if (f === "mode") ui.ed.mode = +v;
    else if (f === "act") { ui.ed.act = v; renderInfo("act"); }
    ui.msg = null;
  });

  /* ---------- macros ---------- */
  const allNames = K.ROWS.flat().map(([n]) => n).filter((n) => n !== "Fn");
  function macros() {
    const L = st.layout;
    const bound = (n) => (L ? [
      ...L.rows.filter((r) => r.advMacro === n).map((r) => ({ key: r.name, fn: false, mode: r.advMode })),
      ...L.rows.filter((r) => r.fnmap === MACRO_FN + n).map((r) => ({ key: r.name, fn: true, mode: 0 })),
    ] : [
      ...st.adv.filter((a) => a[1] === 4 && a[2] === n).map((a) => ({ key: a[0], fn: false, mode: a[3] })),
      ...(st.cfg && st.cfg.keys ? st.cfg.keys.filter((k) => k[11] === MACRO_FN + n).map((k) => ({ key: k[0], fn: true, mode: 0 })) : []),
    ]);
    const list = st.macros.map((m) => {
      const d = decode(m.hex), s = describe(d.ev), b = bound(m.n);
      return `<div class="fk-macro" data-n="${m.n}">
        <div class="fk-mh"><b>Макрос ${m.n}</b><span class="fk-small">${d.ev.length} событий, ${(s.ms / 1000).toFixed(2).replace(".", ",")} с${d.times > 1 ? `, ×${d.times}` : ""}</span>
          <span class="fk-gap"></span><button class="btn" data-act="play" title="Сыграть по-настоящему: напечатает туда, где курсор">Сыграть</button><button class="btn ghost" data-act="clear">Удалить</button></div>
        <div class="fk-what">${s.text ? `печатает «${esc(s.text)}»` : esc(s.keys) || "пусто"}</div>
        <div class="fk-bind">${b.length ? b.map((x) => `<span class="fk-chip">${x.fn ? "Fn+" : ""}${esc(K.label(x.key))}${x.fn ? "" : " · " + MODE[x.mode]} <button data-unbind="${esc(x.key)}" data-fn="${x.fn ? 1 : 0}" title="Снять" aria-label="Снять с ${x.fn ? "Fn+" : ""}${esc(K.label(x.key))}">×</button></span>`).join("") : `<span class="fk-small">ни на что не назначен — пока такой макрос ничего не требует от компьютера</span>`}
          <select class="fk-sel" data-k aria-label="Клавиша"><option value="">повесить на…</option>${allNames.map((n) => `<option value="${esc(n)}">${esc(K.label(n))}</option>`).join("")}</select>
          <select class="fk-sel" data-l aria-label="Слой"><option value="main">обычное нажатие</option><option value="fn">с Fn</option></select>
          <select class="fk-sel" data-m aria-label="Как играть">${MODE.map((t, i) => `<option value="${i}">${t}</option>`).join("")}</select>
          <button class="btn" data-act="bind">Повесить</button></div>
      </div>`;
    });
    $("fk-macros").innerHTML = list.join("") || `<p class="fk-small">Макросов пока нет.</p>`;
  }
  async function run(lines, done) {
    try { for (const l of lines) await cmd(l); say(done); } catch (e) { say(e.message, true); }
    await refresh();
  }
  $("fk-os").onclick = (e) => { const b = e.target.closest("button"); if (b) run([`os ${b.dataset.os}`], b.dataset.os === "mac" ? "Режим Mac: Control, Option, Command слева направо, справа от пробела — Command." : "Режим Windows."); };
  $("fk-add").onclick = () => {
    const t = $("fk-text").value.replace(/[^\x20-\x7e]/g, "").trim();
    if (!t) return say("Нужен текст латиницей.", true);
    const used = new Set(st.macros.map((m) => m.n));
    const n = [...Array(MACROS).keys()].find((i) => !used.has(i));
    if (n === undefined) return say("Все 16 мест заняты.", true);
    $("fk-text").value = "";
    run([`macro ${n} text ${t}`], `Макрос ${n} записан. Повесь его на клавишу ниже.`);
  };
  $("fk-macros").onclick = (e) => {
    const box = e.target.closest(".fk-macro");
    if (!box) return;
    const n = +box.dataset.n, act = e.target.dataset.act, un = e.target.dataset.unbind;
    if (un) return run([e.target.dataset.fn === "1" ? `fnmap ${un} default` : `adv ${un} off`], "Снято.");
    if (act === "play") return run([`macro ${n} play`], `Макрос ${n} сыгран.`);
    if (act === "clear") return run([`macro ${n} clear`], `Макрос ${n} удалён.`);
    if (act === "bind") {
      const k = box.querySelector("[data-k]").value, fn = box.querySelector("[data-l]").value === "fn", m = +box.querySelector("[data-m]").value;
      if (!k) return say("Выбери клавишу.", true);
      const r = st.layout && st.layout.by[k];
      const plan = r ? editCmds(r, fn ? "fn" : "main", { kind: "macro", n, mode: m })
        : { cmds: [fn ? `fnmap ${k} macro ${n}` : `adv ${k} macro ${n} ${MODE_ARG[m]}`] };
      if (plan.error) return say(plan.error, true);
      if (!plan.cmds.length) return say(`Макрос ${n} уже на ${fn ? "Fn+" : ""}${K.label(k)}.`);
      run(plan.cmds, `Макрос ${n} на ${fn ? "Fn+" : ""}${K.label(k)}.`);
    }
  };
  K.onTab((id) => { if (id === "fn") refresh(); });
  K.onState(() => { if (sec.classList.contains("active")) refresh(); });
  paintAll();
})();
