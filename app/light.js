/* keytrace module "light" — вкладка «Свет»: подсветка FUN68 (docs/17-lighting.md).
 * Предпросмотр рисует тот же движок, что и клавиатура: firmware/src/fx.c, собранный в app/fx.wasm
 * (tools/build_fx_wasm.sh), поэтому картинка в приложении = то, что покажут клавиши. Команды консоли (light.c):
 *   fx json | fx e N s N b N o N m N p N l N lf N c1 RRGGBB c2 .. c3 .. | fx user N HEX16 | fx pic N [LED RRGGBB|fill RRGGBB]
 * Первая часть без DOM: таблицы эффектов (копия таблицы presets из fx.c), разбор и сборка 8-байтных программ, разбор
 * `fx json`, сборка команд и модель консоли (на ней работает демо). Тесты: node tools/light_test.mjs. */
"use strict";
(function () {
  /* ================= ядро ================= */
  const FXF = { FLAT: 0, X: 1, Y: 2, DIAG: 3, ANTI: 4, RAD: 5, ANG: 6, HASH: 7, PATH: 8, SPIRAL: 9, MIRX: 10, COLRAIN: 11,
                ROWRAIN: 12, CURVE: 13, BACK: 0x80 };
  const FXW = { CONST: 0, SAW: 1, TRI: 2, SINE: 3, COMET: 4, SQUARE: 5, SPARK: 6, PLASMA: 7, NOISE: 8, HEART: 9, FIRE: 10,
                BAND: 11, AURORA: 12, INTERF: 13 };
  const FXO = { NONE: 0, REV: 1, AXIS4: 2, PATH2: 3, WAVES: 4 };
  const FXH = { PHASE: 0, FIELD: 1, TIME: 2, HASH: 3, LEVEL: 4, FIELDT: 5, WPM: 6 };
  const FXR = { NONE: 0, GLOW: 1, DARK: 2, RIPPLE: 3, CROSS: 4, SPLASH: 5, DEPTH: 6, HEAT: 7, AUTO: 8, AUDIO: 9,
                SCREEN: 10, PULSE: 11, FORCE: 12, COLUMN: 13, SPARKS: 14, WAVE: 15, INTERF: 16 }; /* HEAT with width 1: the last minute */
  const FXV = { HINT: 0x01, ERRORS: 0x02, RAW: 0x04, ALL: 0x07 }; /* look.over: layers over any effect, even with the effect off; no white balance */
  const FXM = { ADD: 0, TOP: 1, ONLY: 2, C2: 0x04, PRESSHUE: 0x08 };
  const FXC = { SOLID: 0, RAINBOW: 1, GRADIENT: 2, PICTURE: 3, PALETTE: 4 };
  const FXP = { FIRE: 0, OCEAN: 1, MATRIX: 2, SUNSET: 3, FOREST: 4, ICE: 5, LAVA: 6, NEON: 7, HEAT: 8, AURORA: 9 };
  const FX_LEDS = 68, FX_USER = 64, FX_USERS = 4, PICS = 5;

  const PROG = (f, w, sc, ra, wi, h, r, m) => [f & 255, w & 255, sc, ra, wi, h & 255, r & 255, m & 255];
  const OPT = (o) => o << 4, FLOOR = (n) => n << 4, FADE = (n) => n << 4;
  const RAINBOW = 1 << 4, PAL = (p) => (p + 2) << 4, PICTURE = 15 << 4;
  const ADDUP = 0x80; /* fx.h FXR_ADDUP: with RIPPLE in prog.width, the waves add up (FXR_INTERF); width & 15 drops */
  const F = FXF, W = FXW, H = FXH, R = FXR, M = FXM;
  /* firmware/src/fx.c, table presets[], row for row (tools/light_test.mjs checks it against fx.wasm) */
  const PRESETS = [
    [1, PROG(F.X, W.CONST, 16, 0, 0, H.FIELD, 0, 0)],
    [2, PROG(F.FLAT, W.SINE, 0, 8, 0, H.TIME, 0, 0)],
    [3, PROG(F.FLAT, W.CONST, 0, 4, 0, H.TIME, 0, RAINBOW)],
    [4, PROG(F.X, W.SINE | OPT(FXO.AXIS4), 16, 12, 0, H.PHASE | FLOOR(5), 0, 0)],
    [5, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.RIPPLE | FADE(5), M.ONLY | M.PRESSHUE)],
    [6, PROG(F.HASH, W.SPARK, 0, 10, 48, H.HASH, 0, 0)],
    [7, PROG(F.PATH, W.COMET | OPT(FXO.PATH2), 16, 5, 40, H.PHASE, 0, 0)],
    [8, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.GLOW | FADE(4), M.ONLY | M.PRESSHUE)],
    [9, PROG(F.MIRX | F.BACK, W.COMET, 16, 10, 70, H.FIELD, 0, 0)],
    [10, PROG(F.CURVE, W.BAND, 16, 10, 110, H.FIELD, 0, 0)],
    [11, PROG(F.RAD, W.SINE | OPT(FXO.REV), 24, 12, 0, H.PHASE | FLOOR(4), 0, 0)],
    [12, PROG(F.DIAG, W.CONST, 16, 10, 0, H.FIELDT, 0, RAINBOW)],
    [13, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, 0, PICTURE)],
    [14, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.CROSS | FADE(5), M.ONLY | M.PRESSHUE)],
    [15, PROG(F.ANG, W.SINE | OPT(FXO.REV), 16, 8, 0, H.PHASE | FLOOR(4), 0, 0)],
    [16, PROG(F.ANTI, W.COMET, 24, 10, 90, H.PHASE, 0, 0)],
    [17, PROG(F.COLRAIN, W.COMET, 16, 8, 70, H.HASH, 0, 0)],
    [18, PROG(F.ROWRAIN, W.COMET, 16, 10, 100, H.HASH, 0, 0)],
    [19, PROG(F.FLAT, W.CONST, 0, 4, 0, H.TIME, R.DARK | FADE(3), 0)],
    [20, PROG(F.FLAT, W.CONST, 0, 0, 1, 0, R.AUDIO, M.ONLY)],
    [21, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.SCREEN, M.ONLY)],
    [22, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.AUDIO, M.ONLY)],
    [23, PROG(F.PATH, W.SQUARE, 48, 6, 100, H.PHASE, 0, 0)],
    [24, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.AUTO | FADE(4), M.ONLY | M.PRESSHUE)],
    [32, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.DEPTH, M.ONLY)],
    [33, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.DEPTH, M.ONLY | RAINBOW)],
    [34, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.SPLASH | FADE(5), M.ONLY | M.PRESSHUE)],
    [35, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.HEAT, M.ONLY | PAL(FXP.HEAT))],
    [36, PROG(F.FLAT, W.CONST, 0, 0, 0, FLOOR(2), R.PULSE | FADE(6), M.ADD)],
    [37, PROG(F.X, W.AURORA, 36, 4, 0, H.PHASE, 0, PAL(FXP.AURORA))],
    [38, PROG(F.Y, W.FIRE, 16, 20, 0, H.LEVEL, 0, PAL(FXP.FIRE))],
    [39, PROG(F.COLRAIN, W.COMET, 16, 5, 110, H.LEVEL, 0, PAL(FXP.MATRIX))],
    [40, PROG(F.FLAT, W.PLASMA, 16, 6, 0, H.PHASE | FLOOR(3), 0, 0)],
    [41, PROG(F.FLAT, W.HEART, 0, 9, 0, 0, 0, 0)],
    [42, PROG(F.X, W.SINE | OPT(FXO.AXIS4), 12, 5, 0, H.PHASE | FLOOR(6), 0, PAL(FXP.OCEAN))],
    [43, PROG(F.HASH, W.NOISE, 16, 8, 0, H.LEVEL, 0, PAL(FXP.FIRE))],
    [44, PROG(F.Y, W.CONST, 16, 0, 0, H.FIELD, 0, PAL(FXP.SUNSET))],
    [45, PROG(F.SPIRAL, W.COMET, 32, 6, 60, H.PHASE, 0, 0)],
    [46, PROG(F.RAD, W.NOISE, 16, 6, 0, H.PHASE | FLOOR(6), 0, PAL(FXP.LAVA))],
    [47, PROG(F.X, W.CONST, 16, 0, 0, H.FIELD | FLOOR(3), R.RIPPLE | FADE(5), M.TOP | M.C2)],
    [48, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.FORCE | FADE(3), M.ONLY)],
    [49, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.COLUMN | FADE(5), M.ONLY | M.PRESSHUE)],
    [50, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.SPARKS | FADE(5), M.ONLY | M.PRESSHUE)],
    [51, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.WAVE | FADE(2), M.ONLY | M.PRESSHUE)],
    [52, PROG(F.FLAT, W.CONST, 0, 0, 1, 0, R.HEAT, M.ONLY | PAL(FXP.HEAT))],
    [53, PROG(F.FLAT, W.CONST, 0, 0, 0, H.WPM, 0, RAINBOW)],
    [54, PROG(F.X, W.SINE | OPT(FXO.AXIS4), 16, 8, 0, H.PHASE | FLOOR(4), R.RIPPLE | FADE(5), M.TOP | M.C2)],
    [55, PROG(F.HASH, W.SPARK, 0, 8, 40, H.HASH, R.GLOW | FADE(3), M.TOP | M.PRESSHUE)],
    [56, PROG(F.FLAT, W.CONST, 0, 0, 0, 0, R.GLOW | FADE(1), M.ONLY | M.PRESSHUE)],
    [57, PROG(F.FLAT, W.INTERF | OPT(FXO.WAVES), 64, 10, 0, H.PHASE, 0, 0)],
    [58, PROG(F.FLAT, W.CONST, 0, 0, ADDUP, 0, R.RIPPLE | FADE(0), M.ONLY | M.PRESSHUE)],
    [59, PROG(F.FLAT, W.CONST, 0, 0, ADDUP | 1, 0, R.RIPPLE | FADE(0), M.ONLY)],
  ];
  const PRESET_OF = {};
  for (const [id, p] of PRESETS) PRESET_OF[id] = p;

  /* fx.c palettes[]: 4 stops each */
  const PALETTES = [
    [[0, 0, 0], [200, 0, 0], [255, 90, 0], [255, 210, 60]],
    [[0, 10, 40], [0, 60, 160], [0, 160, 200], [120, 230, 255]],
    [[0, 0, 0], [0, 50, 0], [0, 170, 30], [190, 255, 190]],
    [[40, 0, 80], [200, 0, 80], [255, 90, 0], [255, 200, 60]],
    [[0, 30, 0], [20, 120, 0], [120, 200, 0], [255, 230, 120]],
    [[0, 0, 40], [0, 80, 200], [100, 200, 255], [255, 255, 255]],
    [[20, 0, 0], [160, 0, 0], [255, 60, 0], [255, 180, 0]],
    [[255, 0, 160], [120, 0, 255], [0, 200, 255], [0, 255, 120]],
    [[0, 0, 160], [0, 200, 0], [255, 220, 0], [255, 0, 0]],
    [[0, 40, 20], [0, 200, 100], [60, 120, 255], [180, 0, 200]],
  ];
  const PAL_RU = ["огонь", "океан", "матрица", "закат", "лес", "лёд", "лава", "неон", "тепло", "сияние"];

  const EFFECT_RU = {
    1: "Всегда включено", 2: "Дыхание", 3: "Смена цвета", 4: "Дрейф", 5: "Рябь от нажатий", 6: "Звёзды", 7: "Поток",
    8: "Тени нажатий", 9: "Сходящиеся пики", 10: "Синусоида", 11: "Родник", 12: "Цветочная волна", 13: "Своя картинка",
    14: "Лазер", 15: "Вертушка", 16: "Косой дождь", 17: "Снег", 18: "Метеоры", 19: "Световой след",
    20: "Музыка от центра", 21: "Цвет экрана", 22: "Музыка", 23: "Поезд", 24: "Салют",
    32: "Глубина нажатия", 33: "Глубина радугой", 34: "Брызги силы", 35: "Тепловая карта набора",
    36: "Вспышка на нажатие", 37: "Северное сияние", 38: "Огонь", 39: "Матрица", 40: "Плазма", 41: "Сердцебиение",
    42: "Океан", 43: "Свечи", 44: "Закат", 45: "Спираль", 46: "Лава", 47: "Градиент с рябью",
    48: "Сила нажатий", 49: "Фонтан", 50: "Искры", 51: "Большая волна", 52: "Тепло сейчас", 53: "Скорость набора",
    54: "Дрейф с рябью", 55: "Звёзды и нажатия", 56: "Долгие тени", 57: "Интерференция", 58: "Встречные волны",
    59: "Капли на воде",
    64: "Мой эффект 1", 65: "Мой эффект 2", 66: "Мой эффект 3", 67: "Мой эффект 4",
  };
  const EFFECT_INFO = {
    1: "Ровный свет. В режиме «Радуга» — радуга поперёк клавиатуры.",
    2: "Клавиатура плавно гаснет и загорается.",
    3: "Вся клавиатура медленно идёт по кругу цветов.",
    4: "Волна бежит по клавиатуре — в одну из четырёх сторон.",
    5: "От каждой нажатой клавиши расходится волна: светлый гребень, за ним тёмная впадина. Волны от разных нажатий складываются: встретились гребнями — ярче, гребень с впадиной — гаснут.",
    6: "Клавиши вспыхивают искрами вразнобой.",
    7: "Змейка бежит по клавишам — зигзагом по рядам или по кругу.",
    8: "Нажатая клавиша вспыхивает и медленно гаснет.",
    9: "Полосы бегут от краёв к центру.",
    10: "По клавиатуре бежит светлая синусоида.",
    11: "Кольца от центра — наружу или внутрь.",
    12: "Радуга по диагонали, всё время перетекает.",
    13: "Свой цвет на каждой клавише. Картинки рисуются внизу страницы.",
    14: "От нажатой клавиши загораются её ряд и колонка.",
    15: "Луч крутится вокруг центра.",
    16: "Косые струи бегут по диагонали.",
    17: "Капли падают по колонкам.",
    18: "Метеоры летят по рядам.",
    19: "Всё горит; нажатая клавиша гаснет и потом возвращается.",
    20: "Столбики музыки расходятся от среднего ряда.",
    21: "Клавиатура повторяет цвет экрана.",
    22: "Эквалайзер: столбики музыки снизу вверх.",
    23: "Вагоны едут по цепочке клавиш.",
    24: "Волны расходятся сами по себе, без нажатий, и складываются друг с другом.",
    32: "Клавиша горит тем ярче, чем глубже нажата.",
    33: "Цвет клавиши показывает, насколько глубоко её нажали.",
    34: "От удара расходится волна: чем резче удар, тем она быстрее и ярче. Волны от разных нажатий складываются: встретились гребнями — ярче, гребень с впадиной — гаснут.",
    35: "Частые клавиши горят красным, редкие — синим. Счёт идёт в самой клавиатуре.",
    36: "Каждое нажатие вспыхивает всей клавиатурой.",
    37: "Занавеси медленно плывут и гнутся: внизу зелёные, кверху синие.",
    38: "Пламя поднимается от нижнего ряда.",
    39: "Зелёный дождь, как в «Матрице».",
    40: "Пятна света плавно перетекают друг в друга.",
    41: "Два удара и пауза — как сердце.",
    42: "Морские волны в одну из четырёх сторон.",
    43: "Каждая клавиша мерцает, как свеча.",
    44: "Неподвижный закат: сверху тёплый, снизу тёмный.",
    45: "Комета бежит спиралью снаружи внутрь.",
    46: "Медленная лава расходится от центра.",
    47: "Градиент из двух цветов; от нажатий расходятся волны: гребень светлее, впадина притеняет градиент. Волны от разных нажатий складываются: встретились гребнями — ярче, гребень с впадиной — гаснут.",
    48: "Нажатая клавиша горит цветом силы удара: мягко — синим, сильно — красным.",
    49: "От нажатой клавиши вверх по колонке бьёт фонтанчик.",
    50: "Вокруг нажатой клавиши разлетаются искры.",
    51: "Каждое нажатие пускает одну широкую волну на всю клавиатуру. Волны от разных нажатий складываются: встретились гребнями — ярче, гребень с впадиной — гаснут.",
    52: "Тепловая карта последней минуты: частые клавиши горят и потом остывают.",
    53: "Вся клавиатура цветом темпа: медленно — синяя, быстро — красная.",
    54: "Волна бежит по клавиатуре, от нажатий расходятся волны: гребень светлее, впадина притеняет узор. Волны от разных нажатий складываются: встретились гребнями — ярче, гребень с впадиной — гаснут.",
    55: "Звёзды мерцают, нажатые клавиши вспыхивают поверх.",
    56: "Нажатая клавиша вспыхивает и гаснет долго — видно, где печатал.",
    57: "Волны от двух источников складываются: где гребни приходят вместе — ярко, где гребень встречает впадину — тёмные линии. Источники бродят, линии плывут. Варианты (Fn+/): два источника, три, стоячая волна, биения. В радуге и градиенте гребни и впадины разного цвета.",
    58: "От каждого нажатия бегут две длинные медленные волны и складываются с волнами других нажатий: гребни — первым цветом, впадины — вторым, гребень с впадиной гасят друг друга. Нажми две клавиши рядом.",
    59: "Сами падают капли, от них и от нажатий расходятся волны и складываются друг с другом, как на воде. Гребни — первым цветом, впадины — вторым.",
  };
  const MUSIC_NOTE = "Музыку присылает программа MonsGeek на компьютере — без неё клавиши тёмные. Здесь показан пример.";
  const SCREEN_NOTE = "Цвет экрана присылает программа MonsGeek на компьютере. Здесь показан пример.";

  const LAYERS = [[0, "нет"], [1, "свечение"], [2, "гаснет"], [3, "рябь"], [4, "лазер"], [5, "брызги"], [6, "глубина"],
                  [7, "тепловая карта"], [8, "салют"], [11, "вспышка"], [12, "сила"], [13, "фонтан"], [14, "искры"],
                  [15, "волна"], [16, "волны с интерференцией"]];

  /* firmware/src/keymap_fun68.h: key names and the LED chain index per [group][position] */
  const KEYNAMES = [
    ["Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "=", "Backspace", "Home"],
    ["Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "[", "]", "\\", "Delete"],
    ["CapsLock", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", "'", "", "Enter", "PageUp"],
    ["LShift", "", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "RShift", "Up", "PageDown"],
    ["LCtrl", "LGui", "LAlt", "", "", "", "Space", "", "", "RAlt", "Fn", "RCtrl", "Left", "Down", "Right"],
  ];
  const LEDMAP = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14],
    [29, 28, 27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15],
    [30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 255, 42, 43],
    [57, 255, 56, 55, 54, 53, 52, 51, 50, 49, 48, 47, 46, 45, 44],
    [58, 59, 60, 255, 255, 255, 61, 255, 255, 62, 63, 64, 65, 66, 67],
  ];
  function ledsByName(map) { /* map: 5 x 15 LED indexes (the wasm's or ours) */
    const out = {};
    for (let g = 0; g < 5; g++)
      for (let c = 0; c < 15; c++)
        if (KEYNAMES[g][c] && map[g][c] !== 255) out[KEYNAMES[g][c]] = map[g][c];
    return out;
  }
  const LED_OF = ledsByName(LEDMAP);

  const DEFAULT_LOOK = { effect: 0, speed: 96, bright: 96, option: 0, cmode: FXC.SOLID, palette: FXP.OCEAN, layer: 0,
                         layerFade: 5, c: [[255, 255, 255], [0, 120, 255], [0, 0, 0]], over: 0 }; /* fx_defaults() */
  const DEMO_LOOK = { effect: 37, speed: 96, bright: 160, option: 0, cmode: FXC.RAINBOW, palette: FXP.OCEAN, layer: FXR.RIPPLE,
                      layerFade: 5, c: [[255, 255, 255], [0, 120, 255], [0, 0, 0]], over: 0 };
  const USER_START = [37, 40, 47, 45]; /* settings.c: the user's effects start as copies of these */
  const defaultUser = () => USER_START.map((id) => PRESET_OF[id].slice());

  const clamp = (v, lo, hi) => Math.max(lo, Math.min(hi, Math.round(+v) || 0));
  const hex2 = (n) => (n & 255).toString(16).toUpperCase().padStart(2, "0");
  const rgbHex = (c) => hex2(c[0]) + hex2(c[1]) + hex2(c[2]);
  function hexBytes(s, n) {
    if (typeof s !== "string" || s.length !== 2 * n || !/^[0-9a-fA-F]*$/.test(s)) return null;
    const out = [];
    for (let i = 0; i < n; i++) out.push(parseInt(s.substr(2 * i, 2), 16));
    return out;
  }
  const hexRgb = (s) => hexBytes(String(s || "").replace(/^#/, ""), 3);
  const progHex = (p) => Array.from(p, hex2).join("");
  const hexProg = (s) => hexBytes(String(s || "").trim(), 8);
  const cloneLook = (L) => Object.assign({}, L, { c: L.c.map((x) => x.slice()) });

  /* one 8-byte program <-> named fields (fx.h struct fx_prog); lossless for any bytes */
  function decodeProg(p) {
    return {
      field: p[0] & 31, back: !!(p[0] & FXF.BACK), fieldX: p[0] & 0x60,
      wave: p[1] & 15, opt: p[1] >> 4,
      scale: p[2] & 255, rate: p[3] & 255, width: p[4] & 255,
      hue: p[5] & 15, floor: p[5] >> 4,
      react: p[6] & 15, fade: p[6] >> 4,
      how: p[7] & 3, c2: !!(p[7] & FXM.C2), presshue: !!(p[7] & FXM.PRESSHUE), forced: p[7] >> 4,
    };
  }
  function encodeProg(d) {
    return [
      (d.field & 31) | (d.fieldX & 0x60) | (d.back ? FXF.BACK : 0),
      (d.wave & 15) | ((d.opt & 15) << 4),
      d.scale & 255, d.rate & 255, d.width & 255,
      (d.hue & 15) | ((d.floor & 15) << 4),
      (d.react & 15) | ((d.fade & 15) << 4),
      (d.how & 3) | (d.c2 ? FXM.C2 : 0) | (d.presshue ? FXM.PRESSHUE : 0) | ((d.forced & 15) << 4),
    ];
  }

  function programOf(effect, user) {
    if (effect >= FX_USER && effect < FX_USER + FX_USERS) return user ? user[effect - FX_USER] : null;
    return PRESET_OF[effect] || null;
  }
  function optionsOf(effect, user) { /* {title, labels} of the app's "Animation Mode", or null */
    if (effect === 13) return { title: "Картинка", labels: ["1", "2", "3", "4", "5"] };
    const p = programOf(effect, user);
    if (!p) return null;
    switch (p[1] >> 4) {
      case FXO.REV: return { title: "Направление", labels: effect === 11 ? ["наружу", "внутрь"] :
        effect === 15 ? ["против часовой", "по часовой"] : ["туда", "обратно"] };
      case FXO.AXIS4: return { title: "Направление", labels: ["вправо", "влево", "вниз", "вверх"] };
      case FXO.PATH2: return { title: "Путь", labels: ["зигзагом", "по кругу"] };
      case FXO.WAVES: return { title: "Волны", labels: ["два источника", "три источника", "стоячая волна", "биения"] };
      default: return null;
    }
  }
  const optionIndex = (n, option) => (n === 5 ? option % 5 : option & (n - 1)); /* light.c: Fn+/ counts the variants */
  const forcedOf = (effect, user) => { const p = programOf(effect, user); return p ? p[7] >> 4 : 0; };
  const reactOf = (effect, user) => { const p = programOf(effect, user); return p ? p[6] & 15 : 0; };
  const PRESS_KINDS = [FXR.GLOW, FXR.DARK, FXR.RIPPLE, FXR.CROSS, FXR.SPLASH, FXR.DEPTH, FXR.HEAT, FXR.PULSE,
                       FXR.FORCE, FXR.COLUMN, FXR.SPARKS, FXR.WAVE, FXR.INTERF];
  const typingSpeed = (effect, user) => { const p = programOf(effect, user); return !!p && (p[5] & 15) === FXH.WPM; };
  function isReactive(effect, look, user) { /* does it answer key presses (or the typing speed)? */
    if (!effect || !programOf(effect, user)) return false;
    return PRESS_KINDS.includes(reactOf(effect, user)) || typingSpeed(effect, user) ||
      !!(look && PRESS_KINDS.includes(look.layer));
  }
  function needsOf(effect, user) {
    const k = reactOf(effect, user);
    return k === FXR.AUDIO ? "music" : k === FXR.SCREEN ? "screen" : null;
  }
  const ORDER = [0].concat(PRESETS.map((p) => p[0]), [64, 65, 66, 67]);
  function fxNext(effect, dir) { /* fx.c fx_next: off, the table, the user's; wrapping */
    let at = ORDER.indexOf(effect);
    if (at < 0) at = 0;
    return ORDER[(at + (dir < 0 ? ORDER.length - 1 : 1)) % ORDER.length];
  }
  const nameOf = (e) => EFFECT_RU[e] || `Эффект ${e}`;
  const groupOf = (e) => (e >= FX_USER ? "mine" : e >= 32 ? "ours" : "ms");
  const lifeMs = (fade) => Math.floor(3200 / (1 + fade)) + 150; /* fx.c life_ms */

  /* `fx json` -> {look, user, on} */
  function parseFxJson(x) {
    const lines = Array.isArray(x) ? x : [x];
    const line = lines.find((l) => typeof l === "string" && l.trim().startsWith("{"));
    if (!line) return null;
    let j;
    try { j = JSON.parse(line.trim()); } catch (e) { return null; }
    if (!j || typeof j !== "object" || !Number.isInteger(j.e)) return null;
    const num = (v, max, d) => (Number.isInteger(v) && v >= 0 && v <= max ? v : d);
    const c = Array.isArray(j.c) ? j.c.map(hexRgb) : [];
    const look = {
      effect: num(j.e, 255, 0), speed: num(j.s, 255, 96), bright: num(j.b, 255, 96), option: num(j.o, 15, 0),
      cmode: num(j.m, 4, 0), palette: num(j.p, 9, 1), layer: num(j.l, 16, 0), layerFade: num(j.lf, 15, 5),
      c: [0, 1, 2].map((i) => c[i] || DEFAULT_LOOK.c[i].slice()), over: num(j.v, FXV.ALL, 0),
    };
    const u = Array.isArray(j.u) ? j.u.map(hexProg) : [];
    const user = u.length === FX_USERS && u.every(Boolean) ? u : null;
    return { look, user, on: j.on === 1, hasOver: "v" in j, overMask: num(j.vm, 255, 3) }; /* firmware before the hint / errors layers: no "v" */
  }

  /* the look -> one `fx ...` line with the fields that differ from prev (all of them without prev); "" = nothing */
  const LOOK_KEYS = [["effect", "e", 255], ["speed", "s", 255], ["bright", "b", 255], ["option", "o", 15], ["cmode", "m", 4],
                     ["palette", "p", 9], ["layer", "l", 16], ["layerFade", "lf", 15], ["over", "v", FXV.ALL]];
  function lookCmd(next, prev) {
    const parts = [];
    for (const [k, a, max] of LOOK_KEYS) {
      const v = clamp(next[k], 0, max);
      if (!prev || v !== prev[k]) parts.push(`${a} ${v}`);
    }
    for (let i = 0; i < 3; i++) {
      const h = rgbHex(next.c[i]);
      if (!prev || h !== rgbHex(prev.c[i])) parts.push(`c${i + 1} ${h}`);
    }
    return parts.length ? "fx " + parts.join(" ") : "";
  }
  /* struct fx_look, 20 bytes, as the wasm reads it */
  function lookBytes(L, out) {
    const b = out || new Uint8Array(20);
    b[0] = L.effect; b[1] = L.speed; b[2] = L.bright; b[3] = L.option; b[4] = L.cmode; b[5] = L.palette;
    b[6] = L.layer; b[7] = L.layerFade;
    b.set(L.c[0], 8); b.set(L.c[1], 11); b.set(L.c[2], 14);
    b[17] = L.over || 0; b[18] = b[19] = 0;
    return b;
  }
  /* "pic " + 68 x RRGGBB -> Uint8Array(204) */
  function parsePic(x) {
    const lines = Array.isArray(x) ? x : [x];
    const line = lines.find((l) => typeof l === "string" && l.startsWith("pic "));
    if (!line) return null;
    const b = hexBytes(line.slice(4).trim(), FX_LEDS * 3);
    return b ? Uint8Array.from(b) : null;
  }
  const picHex = (pic) => Array.from(pic, hex2).join("");

  /* a model of light.c's console: the demo talks to it, the tests check the commands against it */
  function makeModel(start) {
    const m = { look: cloneLook(start || DEFAULT_LOOK), user: defaultUser(),
                pics: Array.from({ length: PICS }, () => new Uint8Array(FX_LEDS * 3)), frame: null };
    const L = m.look;
    const ok = (lines) => ({ ok: true, lines: lines || [], error: null });
    const err = (e) => ({ ok: false, lines: [], error: e });
    const USAGE = "usage: fx [json|frame|stream|next|prev|N] | fx e N s N b N o N m N p N l N lf N v N c1 RRGGBB c2 .. c3 .." +
                  " | fx user N HEX16 | fx pic N [LED RRGGBB|fill RRGGBB]";
    m.json = () => JSON.stringify({ e: L.effect, s: L.speed, b: L.bright, o: L.option, m: L.cmode, p: L.palette, l: L.layer,
      lf: L.layerFade, v: L.over, c: L.c.map(rgbHex), u: m.user.map(progHex),
      on: (L.effect && programOf(L.effect, m.user)) || L.over & (FXV.HINT | FXV.ERRORS) ? 1 : 0, vm: FXV.ALL });
    m.exec = (line) => {
      line = String(line).trim();
      if (!/^fx( |$)/.test(line)) return err("commands: ...");
      let a = line.slice(2).replace(/^ +/, ""), r;
      if (!a || a === "json") return ok([m.json()]);
      if (a === "frame" || a === "leds") return ok([a + " " + (m.frame ? m.frame() : "000000".repeat(FX_LEDS))]);
      if (a === "stream") return ok(["music " + "00".repeat(12), "screen " + "00".repeat(12)]);
      if ((r = /^pic (\d+)(.*)$/.exec(a)) && +r[1] < PICS) {
        const pic = m.pics[+r[1]], q = r[2].replace(/^ +/, "");
        let c;
        if (!q) return ok(["pic " + picHex(pic)]);
        if (q.startsWith("fill ") && (c = hexBytes(q.slice(5, 11), 3))) {
          for (let i = 0; i < FX_LEDS; i++) pic.set(c, 3 * i);
        } else if ((r = /^(\d+) (.{6})/.exec(q)) && +r[1] < FX_LEDS && (c = hexBytes(r[2], 3))) {
          pic.set(c, 3 * +r[1]);
        } else return err("usage: fx pic N [LED RRGGBB | fill RRGGBB]");
        return ok([]);
      }
      if ((r = /^user (\d+) (.{16})/.exec(a)) && +r[1] < FX_USERS && hexProg(r[2])) {
        m.user[+r[1]] = hexProg(r[2]);
        return ok([m.json()]);
      }
      while (a) { /* the same order of checks as light_command() */
        a = a.replace(/^ +/, "");
        if (!a) break;
        if (/^c[1-3] /.test(a)) {
          const c = hexBytes(a.slice(3, 9), 3);
          if (!c) return err(USAGE);
          L.c[+a[1] - 1] = c;
          a = a.slice(9);
          continue;
        }
        if (a.startsWith("next") || a.startsWith("prev")) {
          L.effect = fxNext(L.effect, a[0] === "n" ? 1 : -1);
          a = a.slice(4);
          continue;
        }
        let key = null, max = 255, klen = 1;
        if (a.startsWith("lf ")) { key = "layerFade"; max = 15; klen = 2; }
        else {
          key = { e: "effect", s: "speed", b: "bright", o: "option", m: "cmode", p: "palette", l: "layer", v: "over" }[a[0]];
          max = { o: 15, m: 4, p: 9, l: 16, v: FXV.ALL }[a[0]] || 255;
          if (!key) {
            if ((r = /^(\d+)/.exec(a)) && +r[1] <= 255) { L.effect = +r[1]; a = a.slice(r[1].length); continue; }
            return err(USAGE);
          }
        }
        if (a[klen] !== " " || !(r = /^(\d+)/.exec(a.slice(klen + 1))) || +r[1] > max) return err(USAGE);
        L[key] = +r[1];
        a = a.slice(klen + 1 + r[1].length);
      }
      if (L.effect && !programOf(L.effect, m.user)) L.effect = 0;
      return ok([m.json()]);
    };
    return m;
  }

  /* keys <-> characters (ЙЦУКЕН on the same keys) and a small next-key predictor for the preview of the hint layer:
   * the keyboard's own predictor shows its likeliest next keys; here the same idea from the app's word lists */
  const RU_CH = "йцукенгшщзхъфывапролджэячсмитьбю", PHYS = "QWERTYUIOP[]ASDFGHJKL;'ZXCVBNM,.";
  function keyOfChar(ch, lang) {
    if (ch === " ") return "Space";
    if (lang === "ru") { const i = RU_CH.indexOf(ch); return i >= 0 ? PHYS[i] : null; }
    if (/^[a-z0-9]$/.test(ch)) return ch.toUpperCase();
    return "[];',./-=".includes(ch) && ch ? ch : null;
  }
  function charOfKey(name, lang) { /* null: not a character key */
    if (name === "Space") return " ";
    if (lang === "ru") { const i = PHYS.indexOf(name); return name.length === 1 && i >= 0 ? RU_CH[i] : /^[0-9]$/.test(name) ? name : null; }
    if (/^[A-Z0-9]$/.test(name)) return name.toLowerCase();
    return name.length === 1 && "[];',./-=".includes(name) ? name : null;
  }
  const FALLBACK_WORDS = {
    en: "the of and to in is you that it he was for on are as with his they at be this have from or one had by word but not what all were we when your can said there use an each which she do how their if will up other about out many then them these so some her would make like him into time has look two more write go see",
    ru: "и в не на я что он с как а то все она так его но да ты к у же вы за бы по только ее мне было вот от меня еще нет о из ему теперь когда даже ну вдруг ли если уже или ни быть был него до вас нибудь опять уж вам ведь там потом себя ничего ей может они тут где есть надо ней для мы тебя их чем была сам чтоб без будто чего раз тоже себе под будет",
  };
  function makeHinter(words) { /* (prefix of the word being typed, lang) -> [[key name, 0..255], ...] up to 4 */
    const lists = {};
    for (const lang of ["en", "ru"]) {
      const src = (words && words[lang]) || FALLBACK_WORDS[lang];
      const arr = (Array.isArray(src) ? src : String(src).split(/\s+/)).map((w) => String(w).toLowerCase())
        .filter((w) => w && [...w].every((ch) => keyOfChar(ch, lang)));
      lists[lang] = arr.map((w, i) => [w, 1 / (i + 8)]); /* the lists go by frequency */
    }
    const pairs = {}; /* fallback: which character follows which, over all the words */
    for (const lang of ["en", "ru"]) {
      const t = (pairs[lang] = {});
      for (const [w, f] of lists[lang]) {
        const s = " " + w + " ";
        for (let i = 0; i + 1 < s.length; i++) (t[s[i]] = t[s[i]] || {})[s[i + 1]] = ((t[s[i]] || {})[s[i + 1]] || 0) + f;
      }
    }
    const top = (score, lang) => {
      const best = Object.entries(score).sort((a, b) => b[1] - a[1]).slice(0, 4);
      if (!best.length) return [];
      return best.map(([ch, v]) => [keyOfChar(ch, lang), Math.round(v * 255 / best[0][1])]).filter((x) => x[0]);
    };
    return (prefix, lang) => {
      lang = lang === "ru" ? "ru" : "en";
      const score = {};
      for (const [w, f] of lists[lang]) {
        if (w.length < prefix.length || !w.startsWith(prefix)) continue;
        const ch = w.length === prefix.length ? " " : w[prefix.length];
        score[ch] = (score[ch] || 0) + f;
      }
      if (Object.keys(score).length) return top(score, lang);
      return top(pairs[lang][prefix ? prefix[prefix.length - 1] : " "] || {}, lang);
    };
  }

  const API = { FXF, FXW, FXO, FXH, FXR, FXV, FXM, FXC, FXP, PRESETS, PRESET_OF, PALETTES, PAL_RU, EFFECT_RU, EFFECT_INFO,
    LAYERS, KEYNAMES, LEDMAP, LED_OF, DEFAULT_LOOK, DEMO_LOOK, defaultUser, ledsByName, hexRgb, rgbHex, progHex, hexProg,
    decodeProg, encodeProg, programOf, optionsOf, optionIndex, forcedOf, isReactive, needsOf, fxNext, nameOf, groupOf,
    parseFxJson, lookCmd, lookBytes, parsePic, picHex, cloneLook, makeModel, lifeMs, ORDER, keyOfChar, charOfKey,
    makeHinter };
  if (typeof module !== "undefined" && module.exports) module.exports = API;
  if (typeof window === "undefined" || typeof document === "undefined" || !window.keytrace) return;

  /* ================= экран ================= */
  const K = window.keytrace;
  K.lightApi = Object.assign({ demoModel: () => model }, API); /* for checks in the page */
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  const fmt = (v, d) => v.toFixed(d).replace(".", ",");
  const pct = (v) => Math.round(v * 100 / 255) + " %";
  const secs = (ms) => fmt(ms / 1000, ms < 1000 ? 2 : 1) + " с";
  const QUICK = [[255, 0, 0], [255, 128, 0], [255, 255, 0], [0, 255, 0], [0, 255, 255], [0, 0, 255], [255, 0, 255],
                 [255, 255, 255], [0, 0, 0]];
  const QUICK_RU = ["красный", "оранжевый", "жёлтый", "зелёный", "голубой", "синий", "пурпурный", "белый", "чёрный — не светится"];
  const SPEED_MARKS = [16, 48, 96, 160, 255], BRIGHT_MARKS = [0, 40, 96, 160, 255]; /* the MonsGeek app's 5 steps */
  const MODES_RU = ["Один цвет", "Радуга", "Градиент", "Картинка", "Палитра"];
  const SW_RU = [["Основной", "цвет эффекта"], ["Второй", "градиент, рябь"], ["Фон", "где темно"]];
  const GROUP_RU = { ms: "Как в MonsGeek", ours: "Наши", mine: "Мои" };
  const GROUPS = [
    ["ms", "24 эффекта под теми же номерами, что в приложении MonsGeek", PRESETS.map((p) => p[0]).filter((e) => e < 32)],
    ["ours", "аналоговые клавиши, огонь, сияние и другие", PRESETS.map((p) => p[0]).filter((e) => e >= 32)],
    ["mine", "собираются в конструкторе ниже", [64, 65, 66, 67]],
  ];
  const BLACK = new Uint8Array(FX_LEDS * 3);

  /* ---------- geometry: the real FUN68 layout (keytrace.ROWS), 16 units wide ---------- */
  let ledOf = LED_OF;
  const KEYS = [];
  K.ROWS.forEach((row, r) => {
    let x = 0;
    for (const [name, w, en, ru] of row) {
      KEYS.push({ name, x, w, row: r, en: name === "Space" ? "" : en || "", ru: ru || "", led: name in ledOf ? ledOf[name] : -1 });
      x += w;
    }
  });
  const PAD = 0.3, ASPECT = (5 + 2 * PAD) / (16 + 2 * PAD);
  /* LED values are PWM duty (linear light; the engine already squares fades for the eye): encode for an sRGB screen */
  const LUT = new Uint8Array(256);
  for (let i = 0; i < 256; i++) {
    const v = i / 255;
    LUT[i] = Math.round(255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * Math.pow(v, 1 / 2.4) - 0.055));
  }
  const CAP = [22, 26, 35], RIM = [40, 47, 61], INK = [104, 114, 132];
  const css = (r, g, b) => `rgb(${r | 0},${g | 0},${b | 0})`;
  function rr(x, X, Y, w, h, r) {
    x.beginPath();
    if (x.roundRect) { x.roundRect(X, Y, w, h, r); return; }
    x.moveTo(X + r, Y); x.arcTo(X + w, Y, X + w, Y + h, r); x.arcTo(X + w, Y + h, X, Y + h, r);
    x.arcTo(X, Y + h, X, Y, r); x.arcTo(X, Y, X + w, Y, r); x.closePath();
  }

  /* one keyboard drawing: the big preview, the constructor, the picture and every gallery tile */
  class KeyCanvas {
    constructor(canvas, o) {
      this.c = canvas;
      canvas._kc = this; /* for checks in the page */
      this.x = canvas.getContext("2d");
      this.o = Object.assign({ legends: true, glow: true }, o || {});
      this.w = this.h = 0;
      this.dpr = 1;
      this.hover = -1;
      this.rects = [];
      if (this.o.glow) {
        this.g1 = document.createElement("canvas");
        this.g2 = document.createElement("canvas");
        this.g1x = this.g1.getContext("2d");
        this.g2x = this.g2.getContext("2d");
      }
      if (this.o.onDown) this.bind();
      new ResizeObserver(() => { if (this.resize() && this.o.onResize) this.o.onResize(); }).observe(canvas);
    }
    resize() {
      const w = this.c.clientWidth; /* the CSS gives the size: absolute in an aspect-ratio box, never the bitmap's */
      if (!w) return false;
      const dpr = Math.min(2, window.devicePixelRatio || 1), h = this.c.clientHeight || Math.round(w * ASPECT);
      if (w === this.w && h === this.h && dpr === this.dpr) return true;
      Object.assign(this, { w, h, dpr });
      this.c.width = Math.round(w * dpr);
      this.c.height = Math.round(h * dpr);
      const p = w / (16 + 2 * PAD), pad = PAD * p, gap = Math.max(1, p * (this.o.legends ? 0.085 : 0.13));
      this.p = p;
      this.rad = Math.max(1.5, p * (this.o.legends ? 0.15 : 0.2));
      this.rects = KEYS.map((k) => ({ k, x: pad + k.x * p + gap / 2, y: pad + k.row * p + gap / 2, w: k.w * p - gap, h: p - gap }));
      if (this.o.glow) {
        this.gs = 6;
        this.g1.width = this.g2.width = Math.ceil(w / this.gs);
        this.g1.height = this.g2.height = Math.ceil(h / this.gs);
      }
      const g = this.x.createLinearGradient(0, 0, 0, p - gap);
      g.addColorStop(0, "rgba(255,255,255,0.11)");
      g.addColorStop(0.16, "rgba(255,255,255,0.035)");
      g.addColorStop(0.65, "rgba(0,0,0,0)");
      g.addColorStop(1, "rgba(0,0,0,0.24)");
      this.shade = g;
      const fam = '-apple-system, BlinkMacSystemFont, "SF Pro Text", Inter, "Segoe UI", system-ui, sans-serif';
      this.font = `600 ${Math.max(8, Math.round(p * 0.19))}px ${fam}`;
      this.fontRu = `500 ${Math.max(7, Math.round(p * 0.165))}px ${fam}`;
      return true;
    }
    keyAt(ev) {
      const b = this.c.getBoundingClientRect(), X = ev.clientX - b.left, Y = ev.clientY - b.top, t = (this.p || 0) * 0.06;
      for (const r of this.rects) if (X >= r.x - t && X <= r.x + r.w + t && Y >= r.y - t && Y <= r.y + r.h + t) return r.k;
      return null;
    }
    bind() {
      const c = this.c;
      let down = false, last = null;
      c.addEventListener("pointerdown", (ev) => {
        if (ev.button > 0) return;
        ev.preventDefault();
        down = true;
        try { c.setPointerCapture(ev.pointerId); } catch (e) { /* synthetic events */ }
        last = this.keyAt(ev);
        this.o.onDown(last);
      });
      c.addEventListener("pointermove", (ev) => {
        const k = this.keyAt(ev), led = k ? k.led : -1;
        if (led !== this.hover) { this.hover = led; if (this.o.onHover) this.o.onHover(k); }
        if (down && k !== last) { const prev = last; last = k; if (this.o.onMove) this.o.onMove(k, prev); }
      });
      const up = () => { if (!down) return; down = false; if (this.o.onUp) this.o.onUp(last); last = null; };
      c.addEventListener("pointerup", up);
      c.addEventListener("pointercancel", up);
      c.addEventListener("pointerleave", () => { if (!down && this.hover >= 0) { this.hover = -1; if (this.o.onHover) this.o.onHover(null); } });
    }
    draw(col, isDown) { /* col: 68 x RGB as the LEDs get it */
      if (!this.w && !this.resize()) return;
      const x = this.x, d = this.dpr, legends = this.o.legends, text = legends && this.p >= 26; /* phones: no legends */
      x.setTransform(d, 0, 0, d, 0, 0);
      x.clearRect(0, 0, this.w, this.h);
      if (this.o.glow) { /* light between and around the caps: the colours small, blurred, scaled up */
        const g = this.g1x, s = this.gs, sp = this.p * 0.24;
        g.clearRect(0, 0, this.g1.width, this.g1.height);
        for (const r of this.rects) {
          const l = r.k.led;
          if (l < 0 || !(col[3 * l] | col[3 * l + 1] | col[3 * l + 2])) continue;
          g.fillStyle = css(LUT[col[3 * l]], LUT[col[3 * l + 1]], LUT[col[3 * l + 2]]);
          g.fillRect((r.x - sp) / s, (r.y - sp) / s, (r.w + 2 * sp) / s, (r.h + 2 * sp) / s);
        }
        const b = this.g2x;
        b.clearRect(0, 0, this.g2.width, this.g2.height);
        b.filter = "blur(2px)";
        b.drawImage(this.g1, 0, 0);
        b.filter = "none";
        x.globalAlpha = 0.85;
        x.drawImage(this.g2, 0, 0, this.w, this.h);
        x.globalAlpha = 1;
      }
      const inks = legends ? [] : null;
      for (const r of this.rects) {
        const l = r.k.led, on = l >= 0;
        const Rr = on ? LUT[col[3 * l]] : 0, Gg = on ? LUT[col[3 * l + 1]] : 0, Bb = on ? LUT[col[3 * l + 2]] : 0;
        const m = Math.max(Rr, Gg, Bb) / 255, dn = on && isDown ? isDown(l) : false;
        let fr, fg, fb;
        if (legends) { /* a dark cap the colour shines through */
          const t = 0.2 + 0.13 * m;
          fr = CAP[0] + (Rr - CAP[0]) * t; fg = CAP[1] + (Gg - CAP[1]) * t; fb = CAP[2] + (Bb - CAP[2]) * t;
        } else { /* tiles: the colour itself, the caps still visible where dark */
          fr = CAP[0] + Rr * (1 - CAP[0] / 255); fg = CAP[1] + Gg * (1 - CAP[1] / 255); fb = CAP[2] + Bb * (1 - CAP[2] / 255);
        }
        if (dn) { fr *= 0.78; fg *= 0.78; fb *= 0.78; }
        const oy = dn ? Math.max(1, this.p * 0.03) : 0;
        x.setTransform(d, 0, 0, d, r.x * d, (r.y + oy) * d);
        rr(x, 0, 0, r.w, r.h, this.rad);
        x.fillStyle = css(fr, fg, fb);
        x.fill();
        if (!legends) continue;
        x.fillStyle = this.shade;
        x.fill();
        const t2 = 0.12 + 0.6 * m;
        x.strokeStyle = css(RIM[0] + (Rr - RIM[0]) * t2, RIM[1] + (Gg - RIM[1]) * t2, RIM[2] + (Bb - RIM[2]) * t2);
        x.lineWidth = 1;
        x.stroke();
        if (this.o.hoverRing && on && l === this.hover) {
          x.strokeStyle = "rgba(255,255,255,0.92)";
          x.lineWidth = 2;
          x.stroke();
        }
        let ink = INK;
        if (m > 0.03) { /* the legend lit in the key's colour, brightened */
          const k = 255 / Math.max(Rr, Gg, Bb), a = Math.min(1, 0.3 + m);
          const br = Math.min(255, Rr * k) * 0.72 + 72, bg = Math.min(255, Gg * k) * 0.72 + 72, bb = Math.min(255, Bb * k) * 0.72 + 72;
          ink = [INK[0] + (br - INK[0]) * a, INK[1] + (bg - INK[1]) * a, INK[2] + (bb - INK[2]) * a];
        }
        inks.push(css(ink[0], ink[1], ink[2]));
      }
      if (text) {
        const p = this.p;
        x.textBaseline = "top";
        x.font = this.font;
        x.textAlign = "left";
        this.rects.forEach((r, i) => {
          if (!r.k.en) return;
          const dn = r.k.led >= 0 && isDown && isDown(r.k.led);
          x.setTransform(d, 0, 0, d, r.x * d, (r.y + (dn ? Math.max(1, p * 0.03) : 0)) * d);
          x.fillStyle = inks[i];
          x.fillText(r.k.en, p * 0.13, p * 0.11);
        });
        x.font = this.fontRu;
        x.textAlign = "right";
        x.globalAlpha = 0.72;
        this.rects.forEach((r, i) => {
          if (!r.k.ru) return;
          const dn = r.k.led >= 0 && isDown && isDown(r.k.led);
          x.setTransform(d, 0, 0, d, r.x * d, (r.y + (dn ? Math.max(1, p * 0.03) : 0)) * d);
          x.fillStyle = inks[i];
          x.fillText(r.k.ru, r.w - p * 0.13, p * 0.12);
        });
        x.globalAlpha = 1;
      }
      x.setTransform(1, 0, 0, 1, 0, 0);
    }
  }

  /* ---------- the engine: fx.wasm ---------- */
  class Engine {
    constructor(ex) {
      this.x = ex;
      ex.fx_wasm_init();
      this.p = { out: ex.fx_wasm_out(), depth: ex.fx_wasm_depth(), heat: ex.fx_wasm_heat(), pic: ex.fx_wasm_picture(),
                 audio: ex.fx_wasm_audio(), screen: ex.fx_wasm_screen(), user: ex.fx_wasm_user() };
      this.over = !!(ex.fx_wasm_hint && ex.fx_wasm_set_wpm && ex.fx_wasm_erased); /* an fx.wasm with hint / errors / wpm */
      if (this.over) { this.p.hint = ex.fx_wasm_hint(); this.p.hint_rgb = ex.fx_wasm_hint_rgb(); }
      this.looks = [];
      for (let s = 0; s < SLOTS; s++) this.looks.push(ex.fx_wasm_look(s));
    }
    get m() {
      if (!this._m || this._m.buffer !== this.x.memory.buffer) this._m = new Uint8Array(this.x.memory.buffer);
      return this._m;
    }
    ledmap() {
      const a = this.x.fx_wasm_ledmap(), m = this.m, out = [];
      for (let g = 0; g < 5; g++) out.push(Array.from(m.subarray(a + 15 * g, a + 15 * g + 15)));
      return out;
    }
    setUser(i, p) { this.m.set(p, this.p.user + 8 * i); }
    put(name, arr) { this.m.set(arr, this.p[name]); }
    render(slot, look, now, depth, pic) { /* -> a view of the shared output: read it before the next render */
      const m = this.m;
      m.set(look, this.looks[slot]);
      m.set(depth, this.p.depth);
      m.set(pic, this.p.pic);
      this.x.fx_wasm_render(slot, now >>> 0);
      return m.subarray(this.p.out, this.p.out + FX_LEDS * 3);
    }
    press(slot, led, now, str) { this.x.fx_wasm_press(slot, led, now >>> 0, str); }
    erased(slot, led) { if (this.over) this.x.fx_wasm_erased(slot, led); }
    wpm(n) { if (this.over) this.x.fx_wasm_set_wpm(n); }
    hint(levels, rgb) { if (this.over) { this.m.set(levels, this.p.hint); this.m.set(rgb, this.p.hint_rgb); } }
  }
  const SLOTS = 64; /* fx.c FX_SLOTS: 0 the preview, 1..53 the tiles, 63 the constructor */

  /* ---------- markup ---------- */
  const sec = K.addTab("light", "Свет");
  const marks = (id, vals) => vals.map((v, i) =>
    `<button class="lt-mark" data-for="${id}" data-v="${v}" style="left:calc(${v / 255} * (100% - 16px) + 8px)" title="как ${i + 1}-я ступень в MonsGeek">${i + 1}</button>`).join("");
  sec.innerHTML = `
    <div class="panel lt-stage">
      <div class="lt-head">
        <div class="lt-title">
          <button class="lt-arrow" data-act="prev" title="Предыдущий эффект">‹</button>
          <div class="lt-title-text"><div class="lt-kicker" id="lt-kicker"></div><h2 class="lt-name" id="lt-name"></h2></div>
          <button class="lt-arrow" data-act="next" title="Следующий эффект (на клавиатуре — Fn+Del)">›</button>
        </div>
        <div class="lt-gap"></div>
        <span class="lt-state" id="lt-state"></span>
        <label class="lt-switch" title="Подсветка вкл / выкл (эффект 0)"><input type="checkbox" id="lt-power"><span></span>Подсветка</label>
      </div>
      <div class="lt-case" id="lt-case"><canvas id="lt-main"></canvas><div class="lt-off" id="lt-off" hidden></div></div>
      <div class="lt-about">
        <div class="lt-about-text">
          <p class="lt-desc" id="lt-desc"></p>
          <p class="lt-touch" id="lt-touch" hidden>Жми клавиши на картинке или просто печатай — подсветка отвечает на нажатия.</p>
          <p class="lt-note" id="lt-note" hidden></p>
        </div>
        <label class="lt-switch" id="lt-auto-box" hidden title="Когда ты ничего не нажимаешь, предпросмотр нажимает клавиши сам">
          <input type="checkbox" id="lt-auto" checked><span></span>Показывать нажатия</label>
      </div>
      <div class="lt-keys">На клавиатуре:
        <span><kbd>Fn</kbd>+<kbd>Del</kbd> эффект</span><span><kbd>Fn</kbd>+<kbd>\\</kbd> цвет</span>
        <span><kbd>Fn</kbd>+<kbd>↑</kbd><kbd>↓</kbd> яркость</span><span><kbd>Fn</kbd>+<kbd>[</kbd><kbd>]</kbd> скорость</span>
        <span><kbd>Fn</kbd>+<kbd>/</kbd> направление</span><span><kbd>Fn</kbd>+<kbd>←</kbd><kbd>→</kbd> реакция на нажатия</span>
        <span><kbd>Fn</kbd>+<kbd>L</kbd> свет выкл.</span><span><kbd>Fn</kbd>+<kbd>Enter</kbd> меню света на клавиатуре</span><span><kbd>Fn</kbd>+<kbd>Q</kbd> записать макрос</span>
        <span class="lt-keys-fn">Держи <kbd>Fn</kbd> — подсветятся клавиши с функциями</span>
      </div>
    </div>

    <div class="panel lt-ctl">
      <div class="lt-col">
        <div class="lt-field">
          <div class="lt-lbl"><span>Яркость</span><b id="lt-bright-v"></b></div>
          <div class="lt-range"><input type="range" min="0" max="255" id="lt-bright"><div class="lt-marks">${marks("bright", BRIGHT_MARKS)}</div></div>
        </div>
        <div class="lt-field">
          <div class="lt-lbl"><span>Скорость</span><b id="lt-speed-v"></b></div>
          <div class="lt-range"><input type="range" min="0" max="255" id="lt-speed"><div class="lt-marks">${marks("speed", SPEED_MARKS)}</div></div>
        </div>
        <div class="lt-field" id="lt-dir-box" hidden>
          <div class="lt-lbl"><span id="lt-dir-title">Направление</span></div>
          <div class="seg lt-seg" id="lt-dir"></div>
        </div>
        <div class="lt-field lt-over" id="lt-over">
          <div class="lt-lbl"><span>Поверх любого эффекта</span></div>
          <label class="lt-switch lt-over-row"><input type="checkbox" data-v="1"><span></span>
            <div><b>Подсказка</b> — вероятные следующие клавиши<small>синие для английского, оранжевые для русского</small></div></label>
          <label class="lt-switch lt-over-row"><input type="checkbox" data-v="2"><span></span>
            <div><b>Ошибки</b> — стёртая клавиша вспыхивает красным<small>та, которую забрал Backspace</small></div></label>
          <p class="lt-small" id="lt-over-note">Работают и с выключенным эффектом.</p>
        </div>
      </div>
      <div class="lt-col">
        <div class="lt-field">
          <div class="lt-lbl"><span>Цвет</span></div>
          <div class="seg lt-seg" id="lt-mode">${MODES_RU.map((t, i) => `<button data-m="${i}">${t}</button>`).join("")}</div>
          <p class="lt-small" id="lt-mode-note" hidden></p>
        </div>
        <div class="lt-field">
          <div class="lt-sws" id="lt-sws">${SW_RU.map(([t, s], i) =>
            `<label class="lt-sw" data-sw="${i}"><input type="color" data-sw="${i}"><i></i><span>${t}<small>${s}</small></span></label>`).join("")}</div>
          <div class="lt-quick" id="lt-quick">${QUICK.map((c, i) =>
            `<button class="lt-dot" data-q="${i}" title="${QUICK_RU[i]}" style="background:rgb(${c})"></button>`).join("")}</div>
          <label class="lt-switch lt-over-row" id="lt-balance"><input type="checkbox" checked><span></span>
            <div><b>Точные оттенки</b> — белый остаётся белым<small id="lt-balance-note"></small></div></label>
        </div>
        <div class="lt-field" id="lt-pal-box" hidden>
          <div class="lt-lbl"><span>Палитра</span><b id="lt-pal-v"></b></div>
          <div class="lt-pals" id="lt-pals">${PALETTES.map((s, i) =>
            `<button class="lt-pal" data-p="${i}" title="${PAL_RU[i]}" style="background:linear-gradient(90deg,rgb(${s[0]}),rgb(${s[1]}) 33%,rgb(${s[2]}) 66%,rgb(${s[3]}))"></button>`).join("")}</div>
        </div>
      </div>
      <div class="lt-col">
        <div class="lt-field">
          <div class="lt-lbl"><span>Нажатия поверх эффекта</span></div>
          <div class="lt-chips" id="lt-layer">${LAYERS.map(([v, t]) => `<button class="lt-chip" data-l="${v}">${t}</button>`).join("")}</div>
          <p class="lt-small">Работает с любым эффектом: нажатая клавиша светится, гасит свет или пускает рябь.</p>
        </div>
        <div class="lt-field" id="lt-fade-box" hidden>
          <div class="lt-lbl"><span>Гаснет за</span><b id="lt-fade-v"></b></div>
          <div class="lt-range plain"><input type="range" min="0" max="15" id="lt-fade"><div class="lt-ends"><span>медленно</span><span>быстро</span></div></div>
        </div>
      </div>
    </div>

    <div class="panel">
      <div class="panel-head"><div><h2>Эффекты</h2>
        <p class="hint">Каждая плитка — живой предпросмотр с твоими цветами. Нажми, чтобы включить.</p></div></div>
      <div id="lt-gallery">${GROUPS.map(([g, sub, ids]) => `
        <div class="lt-group"><div class="lt-group-head"><h3>${GROUP_RU[g]}</h3><span>${sub}</span></div>
          <div class="lt-tiles">${ids.map(tileHtml).join("")}</div></div>`).join("")}</div>
    </div>

    <div class="panel" id="lt-maker">
      <div class="panel-head">
        <div class="lt-titles"><h2>Конструктор</h2>
          <p class="hint">Четыре своих эффекта: вдоль чего бежит узор, какой он формы, откуда цвет и как отвечает на нажатия.
            Хранятся в клавиатуре и включаются как «Мой эффект 1–4».</p></div>
        <div class="seg" id="lt-mk-n">${[0, 1, 2, 3].map((i) => `<button data-n="${i}">Мой ${i + 1}</button>`).join("")}</div>
      </div>
      <div class="lt-mk">
        <div class="lt-mk-side">
          <div class="lt-case small"><canvas id="lt-mk-canvas"></canvas></div>
          <div class="lt-mk-row">
            <span class="lt-small">Начать с эффекта</span>
            <select id="lt-mk-from"><option value="">выбрать…</option>${GROUPS.slice(0, 2).map(([g, , ids]) =>
              `<optgroup label="${GROUP_RU[g]}">${ids.map((e) => `<option value="${e}">${esc(nameOf(e))}</option>`).join("")}</optgroup>`).join("")}</select>
          </div>
          <div class="lt-mk-row">
            <button class="btn primary" id="lt-mk-save">Сохранить</button>
            <button class="btn" id="lt-mk-use">Включить</button>
            <button class="btn ghost" id="lt-mk-undo">Отменить правки</button>
            <span class="lt-state" id="lt-mk-state"></span>
          </div>
          <details class="lt-code"><summary>Код эффекта — поделиться или вставить чужой</summary>
            <div class="lt-mk-row"><input id="lt-mk-code" maxlength="16" spellcheck="false" autocomplete="off">
              <button class="btn ghost" id="lt-mk-copy">Копировать</button></div>
          </details>
        </div>
        <div class="lt-mk-form" id="lt-mk-form"></div>
      </div>
    </div>

    <div class="panel" id="lt-picture">
      <div class="panel-head">
        <div class="lt-titles"><h2>Своя картинка</h2>
          <p class="hint">Пять картинок в клавиатуре: свой цвет на каждой клавише. Проводи мышью по клавишам — рисуется сразу
            и сохраняется само. Показывает эффект «Своя картинка»; картинка 1 — ещё и цвет «Картинка» для любого эффекта.</p></div>
        <div class="seg" id="lt-pic-n">${[0, 1, 2, 3, 4].map((i) => `<button data-n="${i}">${i + 1}</button>`).join("")}</div>
      </div>
      <div class="lt-case"><canvas id="lt-pic-canvas"></canvas></div>
      <div class="lt-pic-tools">
        <label class="lt-sw big" title="Свой цвет"><input type="color" id="lt-pic-color"><i></i><span>Цвет</span></label>
        <div class="lt-quick" id="lt-pic-quick">${QUICK.map((c, i) =>
          `<button class="lt-dot" data-q="${i}" title="${QUICK_RU[i]}" style="background:rgb(${c})"></button>`).join("")}</div>
        <div class="seg" id="lt-pic-tool"><button data-t="brush">Кисть</button><button data-t="erase">Ластик</button><button data-t="pick">Пипетка</button></div>
        <button class="btn" id="lt-pic-fill">Залить всё</button>
        <button class="btn ghost" id="lt-pic-clear">Очистить</button>
      </div>
      <div class="lt-pic-foot">
        <span class="lt-state" id="lt-pic-state"></span>
        <button class="btn primary" id="lt-pic-show">Показать на клавиатуре</button>
      </div>
    </div>`;

  function tileHtml(e) {
    const tag = needsOf(e, defaultUser()) === "music" ? "♪ музыка" : needsOf(e, defaultUser()) === "screen" ? "экран" :
      e === 13 ? "картинка" : e < FX_USER && typingSpeed(e, null) ? "темп" :
      e < FX_USER && PRESS_KINDS.includes(reactOf(e, null)) ? "нажатия" : "";
    return `<button class="lt-tile" data-e="${e}" title="${esc(EFFECT_INFO[e] || "Собирается в конструкторе ниже.")}">
      <span class="lt-cv"><canvas></canvas></span><span class="lt-tn"><span class="n">${e}</span><b>${esc(nameOf(e))}</b>${tag ? `<em>${tag}</em>` : ""}</span></button>`;
  }
  const $ = (id) => sec.querySelector("#" + id);

  /* ---------- state ---------- */
  const st = {
    look: cloneLook(DEMO_LOOK), kb: null, user: defaultUser(), loaded: false, loading: null,
    sending: false, sendTimer: 0, dirtyAt: 0, lastEffect: DEMO_LOOK.effect, sw: 0,
    pics: [null, null, null, null, null], picLoading: [], picN: 0, picTool: "brush", picColor: [255, 122, 61],
    picQ: new Map(), picPumping: false, picFail: false, picDraw: true,
    mkN: 0, drafts: defaultUser(),
    lastTouch: -1e9, counts: new Float32Array(FX_LEDS), heat: new Uint8Array(FX_LEDS), heatDirty: true, heatSeeded: false,
    streaming: false, raf: 0, frameN: 0, lastFrame: 0, savedTimer: 0, noOver: false, noRaw: false,
  };
  let tabOpen = false, eng = null, engErr = false, model = null;
  const lookBuf = new Uint8Array(20);
  const now = () => (Math.floor(performance.now()) + 1) >>> 0;
  const slotOf = (slot) => ({ slot, depth: new Uint8Array(FX_LEDS), held: new Set(), downAt: new Float64Array(FX_LEDS), ghostAt: 0,
                               visible: true, times: [] /* the last 16 presses: the typing speed */ });
  const main = slotOf(0), maker = slotOf(SLOTS - 1);
  const tiles = [...sec.querySelectorAll(".lt-tile")].map((el, i) =>
    Object.assign(slotOf(1 + i), { id: +el.dataset.e, el, visible: false, kc: new KeyCanvas(el.querySelector("canvas"), { legends: false, glow: false }) }));
  const io = new IntersectionObserver((es) => {
    for (const en of es) {
      const t = en.target._lt;
      if (t) t.visible = en.isIntersecting;
    }
  }, { rootMargin: "80px" });
  for (const t of tiles) { t.el._lt = t; io.observe(t.el); }
  $("lt-mk-canvas").parentElement._lt = maker;
  maker.visible = false;
  io.observe($("lt-mk-canvas").parentElement);
  $("lt-case")._lt = main;
  io.observe($("lt-case"));

  /* ---------- talking to the keyboard (or to the model in the demo) ---------- */
  const connected = () => K.demo || !!(K.board && K.board.connected);
  function demoModel() {
    if (model) return model;
    model = makeModel(DEMO_LOOK);
    const p = model.pics[0]; /* a picture to start from: letters in a cool gradient, WASD and the arrows warm */
    for (const k of KEYS) {
      if (k.led < 0) continue;
      const t = k.x / 16, warm = ["W", "A", "S", "D", "Up", "Down", "Left", "Right"].includes(k.name);
      const c = warm ? [255, 90, 20] : /^[A-Z]$/.test(k.name) ? [Math.round(40 + 80 * t), Math.round(120 - 60 * t), 255] :
        k.name === "Space" ? [255, 255, 255] : [90, 0, 160];
      p.set(c, 3 * k.led);
    }
    return model;
  }
  async function run(line) {
    if (K.demo) return demoModel().exec(line);
    if (!K.board || !K.board.connected) return { ok: false, lines: [], error: "offline" };
    return K.board.cmd(line);
  }
  function setState(text, kind, id) {
    const el = $(id || "lt-state");
    el.textContent = text || "";
    el.className = "lt-state" + (kind ? " " + kind : "");
  }
  function idleState() {
    if (st.sending || st.sendTimer) return;
    setState(K.demo ? "Демо — клавиатура не трогается" : connected() ? "" : "Не подключена — меняется только предпросмотр");
  }

  async function load(quiet) {
    if (!connected()) { idleState(); return; }
    if (st.loading) return st.loading;
    st.loading = (async () => {
      if (!quiet) setState("Читаю подсветку…");
      const r = await run("fx json");
      const j = r.ok ? parseFxJson(r.lines) : null;
      if (!j) {
        setState(r.error === "timeout" ? "Клавиатура не ответила" : "В этой прошивке нет подсветки — обнови прошивку", "bad");
        return;
      }
      adopt(j, true);
      st.loaded = true;
      idleState();
      await ensurePics();
      if (!st.heatSeeded) seedHeat();
    })();
    try { await st.loading; } finally { st.loading = null; }
  }
  function adopt(j, force) { /* the keyboard's state -> ours (unless the user is mid-change) */
    st.noOver = j.hasOver === false && !K.demo;
    st.noRaw = !(j.overMask & FXV.RAW) && !K.demo;
    st.kb = cloneLook(j.look);
    const busy = st.sending || st.sendTimer || performance.now() - st.dirtyAt < 1500;
    if (force || !busy) {
      st.look = cloneLook(j.look);
      if (st.look.effect) st.lastEffect = st.look.effect;
    }
    if (j.user) {
      for (let i = 0; i < FX_USERS; i++) {
        const same = progHex(st.drafts[i]) === progHex(st.user[i]);
        st.user[i] = j.user[i].slice();
        if (same || force) st.drafts[i] = j.user[i].slice();
        if (eng) eng.setUser(i, st.user[i]);
      }
      paintMaker();
    }
    paintAll();
  }

  function change() { /* the user moved something: the preview follows at once, the keyboard after 120 ms of quiet */
    st.dirtyAt = performance.now();
    if (st.look.effect) st.lastEffect = st.look.effect;
    paintAll();
    clearTimeout(st.sendTimer);
    st.sendTimer = setTimeout(flush, 120);
  }
  async function flush() {
    st.sendTimer = 0;
    if (st.sending) { st.sendTimer = setTimeout(flush, 60); return; }
    if (!connected()) { idleState(); return; }
    const sent = cloneLook(st.look), line = lookCmd(sent, st.kb);
    if (!line) return;
    st.sending = true;
    clearTimeout(st.savedTimer);
    setState("Отправляю…");
    const r = await run(line);
    st.sending = false;
    const j = r.ok ? parseFxJson(r.lines) : null;
    if (!j) {
      setState(r.error === "timeout" ? "Клавиатура не ответила" : r.error === "offline" ? "Не подключена" : "Не принято: " + (r.error || "?"), "bad");
      return;
    }
    st.kb = cloneLook(j.look);
    const moved = lookCmd(st.look, sent) !== ""; /* the user went on while we waited */
    /* what the firmware changed (an effect it does not have -> 0) wins, unless the user moved it again meanwhile */
    for (const [k] of LOOK_KEYS) if (st.look[k] === sent[k]) st.look[k] = j.look[k];
    if (moved) { st.sendTimer = setTimeout(flush, 0); return; }
    paintAll();
    if (K.demo) { setState("Демо — клавиатура не трогается"); return; }
    setState("Применено", "good");
    st.savedTimer = setTimeout(() => { if (!st.sending && !st.sendTimer) setState("Сохранено в клавиатуре", "good"); }, 1600);
  }

  /* pictures: `fx pic N` */
  const picOf = (effect, option) => (effect === 13 ? option % PICS : 0); /* light.c light_render */
  async function loadPic(n) {
    if (st.pics[n] || st.picLoading[n] || !connected()) return;
    st.picLoading[n] = true;
    const r = await run(`fx pic ${n}`);
    st.picLoading[n] = false;
    const p = r.ok ? parsePic(r.lines) : null;
    if (p && !st.pics[n]) st.pics[n] = p;
    st.picDraw = true;
  }
  async function ensurePics() {
    await loadPic(0);
    await loadPic(picOf(st.look.effect, st.look.option));
  }

  /* the heat map (effect 35, layer «тепловая карта»): the keyboard's own press counts when we can read them */
  const FREQ = { Space: 18, E: 10, T: 7, A: 6.5, O: 6, I: 6, N: 6, S: 5.5, R: 5, H: 4.5, L: 3.5, D: 3.3, C: 2.6, U: 2.5,
    M: 2.2, F: 2, P: 1.8, G: 1.8, W: 1.7, Y: 1.6, B: 1.3, V: 1, K: 0.8, Backspace: 3, Enter: 1.6, LShift: 2, ",": 1, ".": 1.2 };
  async function seedHeat() {
    st.heatSeeded = true;
    let d = null;
    try { if (connected() && K.board && K.board.stats) d = await K.board.stats(); } catch (e) { d = null; }
    if (!d || !Array.isArray(d.keys) || !d.keys.some((k) => +k[1] > 0)) return; /* keep the typical-typing guess */
    const c = new Float32Array(FX_LEDS);
    for (const k of d.keys) if (ledOf[k[0]] >= 0) c[ledOf[k[0]]] = +k[1] || 0;
    st.counts = c;
    st.heatDirty = true;
  }
  (function () { for (const [n, v] of Object.entries(FREQ)) if (ledOf[n] >= 0) st.counts[ledOf[n]] = v * 10; })();

  /* ---------- presses: the preview, the keyboard's stream, this computer's keyboard ---------- */
  const GHOST = [];
  function ghostKeys() {
    GHOST.length = 0;
    for (const [n, v] of Object.entries(FREQ)) for (let i = 0; i < Math.ceil(v); i++) if (ledOf[n] >= 0) GHOST.push(ledOf[n]);
  }
  ghostKeys();
  function press(ps, led, str, hold, t) {
    if (!(led >= 0 && led < FX_LEDS)) return;
    t = t || now();
    if (eng) eng.press(ps.slot, led, t, str);
    ps.downAt[led] = t;
    ps.times.push(t);
    if (ps.times.length > 16) ps.times.shift();
    if (hold) ps.held.add(led);
    else ps.depth[led] = Math.max(ps.depth[led], 150 + ((Math.random() * 105) | 0));
    if (ps === main) { st.counts[led] += 1; st.heatDirty = true; typed(led); }
  }
  /* light.c: presses in the last 5 s x 16, 255 at most */
  const wpmOf = (ps, t) => Math.min(255, ps.times.filter((x) => t - x < 5000).length * 16);
  function ghost(ps, t) { /* the tiles: random keys, about as often as real typing */
    if (t < ps.ghostAt) return;
    ps.ghostAt = t + 240 + Math.random() * 520;
    press(ps, GHOST[(Math.random() * GHOST.length) | 0], 40 + ((Math.random() * 215) | 0), false, t);
  }

  /* what is being typed in the preview: the word so far (the hint guesses the next key from it), and the keys that
   * Backspace can take back (the errors layer flashes them) */
  const hinter = makeHinter(window.WORDS);
  const tp = { prefix: "", lang: "en", stack: [], lastAt: -1e9, next: [] };
  const hintBuf = new Uint8Array(FX_LEDS);
  const HINT_RGB = { en: [0, 140, 255], ru: [255, 100, 0] }; /* light.c: blue English, orange Russian */
  let nameOfLed = {};
  const nameMap = () => { nameOfLed = {}; for (const [n, l] of Object.entries(ledOf)) nameOfLed[l] = n; };
  nameMap();
  function typed(led) {
    const name = nameOfLed[led];
    if (!name) return;
    tp.lastAt = performance.now();
    if (name === "Backspace") {
      const back = tp.stack.pop();
      if (back !== undefined && eng) { eng.erased(main.slot, back); eng.erased(maker.slot, back); }
      tp.prefix = tp.prefix.slice(0, -1);
    } else {
      const ch = charOfKey(name, tp.lang);
      if (ch !== null) { tp.stack.push(led); if (tp.stack.length > 32) tp.stack.shift(); }
      tp.prefix = ch && ch !== " " && ch !== "." && ch !== "," ? (tp.prefix + ch).slice(-24) : "";
    }
    tp.next = hinter(tp.prefix, tp.lang).map(([n, v]) => [ledOf[n], v]).filter(([l]) => l >= 0);
  }
  function hintNow() { /* light.c: the likeliest keys, 60 at least; full for 5 s after a key, gone after 8 s */
    hintBuf.fill(0);
    const idle = performance.now() - tp.lastAt;
    if (idle < 8000) {
      const fade = idle < 5000 ? 256 : ((8000 - idle) * 256) / 3000;
      for (const [l, v] of tp.next) hintBuf[l] = (Math.max(60, v) * fade) >> 8;
    }
    return hintBuf;
  }
  const typist = { queue: [] };
  function ghostType(ps, t) { /* the big preview types words, so the hint and the typing speed look like the real thing */
    if (t < ps.ghostAt) return;
    if (!typist.queue.length) {
      const src = (window.WORDS && window.WORDS[tp.lang]) || "";
      const list = (Array.isArray(src) ? src : String(src).split(/\s+/)).slice(0, 250).filter(Boolean);
      const w = list.length ? list[Math.floor(Math.pow(Math.random(), 2) * list.length)] : "the";
      const keys = [...w.toLowerCase()].map((ch) => keyOfChar(ch, tp.lang)).filter(Boolean);
      if ((st.look.over & FXV.ERRORS) && keys.length > 1 && Math.random() < 0.3) { /* a slip, taken back */
        const at = 1 + ((Math.random() * (keys.length - 1)) | 0), wrong = "QWERTYUIOPASDFGHJKLZXCVBNM"[(Math.random() * 26) | 0];
        keys.splice(at, 0, wrong, "Backspace");
      }
      typist.queue = keys.concat("Space");
    }
    const name = typist.queue.shift();
    ps.ghostAt = t + (name === "Space" ? 420 + Math.random() * 500 : name === "Backspace" ? 380 : 170 + Math.random() * 200);
    press(ps, ledOf[name], 60 + ((Math.random() * 190) | 0), false, t);
  }
  function stepDepth(ps, dt) {
    const d = ps.depth;
    for (let i = 0; i < FX_LEDS; i++) {
      if (ps.held.has(i)) d[i] = Math.min(255, d[i] + dt * 3);
      else if (d[i]) d[i] = Math.max(0, d[i] - dt * 0.7);
    }
  }
  const downOf = (ps, t) => (l) => ps.held.has(l) || t - ps.downAt[l] < 110;
  const touched = () => { st.lastTouch = performance.now(); };

  const CODE_KEY = { Escape: "Esc", Backquote: "Esc", Minus: "-", Equal: "=", Backspace: "Backspace", Home: "Home", Tab: "Tab",
    BracketLeft: "[", BracketRight: "]", Backslash: "\\", Delete: "Delete", CapsLock: "CapsLock", Semicolon: ";", Quote: "'",
    Enter: "Enter", PageUp: "PageUp", ShiftLeft: "LShift", Comma: ",", Period: ".", Slash: "/", ShiftRight: "RShift",
    ArrowUp: "Up", PageDown: "PageDown", ControlLeft: "LCtrl", MetaLeft: "LGui", AltLeft: "LAlt", Space: "Space",
    AltRight: "RAlt", ControlRight: "RCtrl", ArrowLeft: "Left", ArrowDown: "Down", ArrowRight: "Right" };
  const nameOfCode = (c) => (/^Key[A-Z]$/.test(c) ? c.slice(3) : /^Digit\d$/.test(c) ? c.slice(5) : CODE_KEY[c]);
  const typing = (el) => el && (el.isContentEditable || /^(INPUT|SELECT|TEXTAREA)$/.test(el.tagName));
  const kbdDown = new Float64Array(FX_LEDS);
  document.addEventListener("keydown", (e) => {
    if (!tabOpen || e.repeat || typing(e.target)) return;
    const led = ledOf[nameOfCode(e.code)];
    if (!(led >= 0)) return;
    if (e.code === "Space" && (e.target === document.body || e.target === document.documentElement)) e.preventDefault();
    if (/^[а-яё]$/i.test(e.key)) tp.lang = "ru";
    else if (/^[a-z]$/i.test(e.key)) tp.lang = "en";
    touched();
    kbdDown[led] = performance.now();
    press(main, led, 170, true);
    if (maker.visible) press(maker, led, 170, true);
  });
  document.addEventListener("keyup", (e) => {
    const led = ledOf[nameOfCode(e.code)];
    if (led >= 0) { main.held.delete(led); maker.held.delete(led); }
  });
  window.addEventListener("blur", () => { main.held.clear(); maker.held.clear(); });
  K.onKey((e) => { /* `stream on`: arrives on release, with the deepest point; the OS keydown usually came first */
    if (!tabOpen) return;
    const led = ledOf[e.k];
    if (!(led >= 0)) return;
    const deep = Math.max(0, Math.min(255, Math.round((e.p || 0) * 255 / 3600)));
    touched();
    if (performance.now() - kbdDown[led] < (e.h || 0) + 600) { main.depth[led] = Math.max(main.depth[led], deep); return; }
    press(main, led, Math.max(1, Math.min(255, Math.round((e.p || 0) / 14))), false);
    main.depth[led] = Math.max(main.depth[led], deep);
  });

  /* ---------- drawing loop ---------- */
  const audio = new Uint8Array(16), screen = new Uint8Array(3);
  function fakeInputs(t) { /* music and the screen colour come from the MonsGeek program: here a stand-in */
    const beat = Math.pow(Math.max(0, Math.sin(t * 0.0052)), 6);
    for (let i = 0; i < 16; i++) {
      const v = 0.18 + 0.42 * Math.abs(Math.sin(t * 0.0017 * (1 + i * 0.11) + i * 1.7)) * (1 - i / 22) + 0.4 * beat * (1 - i / 16);
      audio[i] = Math.max(0, Math.min(255, Math.round(v * 255)));
    }
    const h = (t / 9000) % 1, f = (n) => Math.round(255 * Math.max(0, Math.min(1, Math.abs(((h * 6 + n) % 6) - 3) - 1)));
    screen[0] = f(0); screen[1] = f(4); screen[2] = f(2);
  }
  function lookFor(effect, option, over) { /* tiles go without the hint / errors layers: they show the effect */
    const L = st.look;
    lookBytes({ effect, speed: L.speed, bright: 255, option, cmode: L.cmode, palette: L.palette, layer: L.layer,
                layerFade: L.layerFade, c: L.c, over: over || 0 }, lookBuf);
    return lookBuf;
  }
  /* does the big preview want key presses: a reactive effect, the typing speed, or the hint / errors layers */
  const wantsKeys = (L) => isReactive(L.effect, L, st.user) || !!(L.over & (FXV.HINT | FXV.ERRORS));
  const picFor = (effect, option) => st.pics[picOf(effect, option)] || (K.demo && model ? model.pics[picOf(effect, option)] : null) || BLACK;
  let ambN = 0;
  function frame() {
    st.raf = 0;
    if (!tabOpen || document.hidden) return;
    const t = now(), dt = Math.min(100, st.lastFrame ? t - st.lastFrame : 16);
    st.lastFrame = t;
    st.frameN++;
    if (eng) {
      fakeInputs(t);
      eng.put("audio", audio);
      eng.put("screen", screen);
      if (st.heatDirty) {
        st.heatDirty = false;
        let mx = 1;
        for (let i = 0; i < FX_LEDS; i++) mx = Math.max(mx, st.counts[i]);
        for (let i = 0; i < FX_LEDS; i++) st.heat[i] = Math.round(st.counts[i] * 255 / mx);
        eng.put("heat", st.heat);
      }
      const L = st.look;
      eng.hint(hintNow(), HINT_RGB[tp.lang]);
      /* the big preview */
      stepDepth(main, dt);
      if (main.visible) {
        if ($("lt-auto").checked && wantsKeys(L) && performance.now() - st.lastTouch > 2500) ghostType(main, t);
        eng.wpm(wpmOf(main, t));
        const out = eng.render(0, lookFor(L.effect, L.option, L.over), t, main.depth, picFor(L.effect, L.option));
        mainKc.draw(out, downOf(main, t));
        if (++ambN % 6 === 0) ambient(out);
      }
      /* the constructor: the draft in place of the saved program for the time of its own frame */
      stepDepth(maker, dt);
      if (maker.visible) {
        const e = FX_USER + st.mkN;
        eng.setUser(st.mkN, st.drafts[st.mkN]);
        if (isReactive(e, L, st.drafts.map((p, i) => (i === st.mkN ? p : st.user[i]))) && performance.now() - st.lastTouch > 2500) ghost(maker, t);
        eng.wpm(wpmOf(maker, t));
        const out = eng.render(maker.slot, lookFor(e, L.effect === e ? L.option : 0, L.over), t, maker.depth, picFor(e, 0));
        mkKc.draw(out, downOf(maker, t));
        eng.setUser(st.mkN, st.user[st.mkN]);
      }
      /* the tiles: 30 frames a second, only those on screen */
      if (st.frameN & 1) {
        for (const tl of tiles) {
          if (!tl.visible) continue;
          stepDepth(tl, dt * 2);
          if (isReactive(tl.id, L, st.user)) ghost(tl, t);
          const opt = tl.id === L.effect ? L.option : 0;
          eng.wpm(wpmOf(tl, t));
          tl.kc.draw(eng.render(tl.slot, lookFor(tl.id, opt), t, tl.depth, picFor(tl.id, opt)));
        }
      }
    } else {
      mainKc.draw(BLACK);
    }
    if (st.picDraw) { st.picDraw = false; drawPic(); }
    st.raf = requestAnimationFrame(frame);
  }
  function ambient(out) {
    let r = 0, g = 0, b = 0;
    for (let i = 0; i < FX_LEDS; i++) { r += LUT[out[3 * i]]; g += LUT[out[3 * i + 1]]; b += LUT[out[3 * i + 2]]; }
    $("lt-case").style.setProperty("--lt-amb", `rgba(${Math.round(r / FX_LEDS)},${Math.round(g / FX_LEDS)},${Math.round(b / FX_LEDS)},0.5)`);
  }
  function start() { if (!st.raf && tabOpen && !document.hidden) { st.lastFrame = 0; st.raf = requestAnimationFrame(frame); } }
  function stop() { if (st.raf) cancelAnimationFrame(st.raf); st.raf = 0; }
  document.addEventListener("visibilitychange", () => (document.hidden ? stop() : start()));

  const mainKc = new KeyCanvas($("lt-main"), {
    onDown: (k) => { touched(); if (k && k.led >= 0) press(main, k.led, 200, true); },
    onMove: (k, prev) => { touched(); if (prev && prev.led >= 0) main.held.delete(prev.led); if (k && k.led >= 0) press(main, k.led, 140, true); },
    onUp: (k) => { if (k && k.led >= 0) main.held.delete(k.led); main.held.clear(); },
  });
  const mkKc = new KeyCanvas($("lt-mk-canvas"), {
    onDown: (k) => { touched(); if (k && k.led >= 0) press(maker, k.led, 200, true); },
    onMove: (k, prev) => { touched(); if (prev && prev.led >= 0) maker.held.delete(prev.led); if (k && k.led >= 0) press(maker, k.led, 140, true); },
    onUp: () => maker.held.clear(),
  });
  const picKc = new KeyCanvas($("lt-pic-canvas"), {
    hoverRing: true,
    onDown: (k) => paintKey(k),
    onMove: (k) => paintKey(k),
    onUp: () => {},
    onHover: () => { st.picDraw = true; },
    onResize: () => { st.picDraw = true; },
  });

  /* ---------- the controls ---------- */
  function paintAll() { paintHeader(); paintControls(); paintMaker(); paintPicTools(); }
  function paintHeader() {
    const L = st.look, e = L.effect;
    $("lt-name").textContent = e ? nameOf(e) : "Подсветка выключена";
    $("lt-kicker").textContent = e ? `${GROUP_RU[groupOf(e)]} · № ${e}` : "эффект 0";
    const overOnly = !e && (L.over & (FXV.HINT | FXV.ERRORS));
    $("lt-desc").textContent = overOnly ? "Эффект выключен: на тёмной клавиатуре видны только подсказка и стёртые клавиши." :
      !e ? "Клавиши не светятся. Выбери эффект ниже или включи переключателем." :
      EFFECT_INFO[e] || "Собран в конструкторе ниже — там же его можно поменять.";
    const need = needsOf(e, st.user), note = $("lt-note");
    note.hidden = !need;
    note.textContent = need === "music" ? MUSIC_NOTE : need === "screen" ? SCREEN_NOTE : "";
    $("lt-power").checked = !!e;
    const off = $("lt-off");
    off.hidden = (!!e || overOnly) && !engErr;
    off.textContent = engErr ? "Предпросмотр не загрузился (нет fx.wasm)" : "Выключена";
    const react = wantsKeys(L);
    $("lt-touch").hidden = !react;
    $("lt-auto-box").hidden = !react;
    for (const t of tiles) t.el.classList.toggle("on", t.id === e);
  }
  let dirFor = null;
  function paintControls() {
    const L = st.look, e = L.effect;
    $("lt-bright").value = L.bright;
    $("lt-bright-v").textContent = pct(L.bright);
    $("lt-speed").value = L.speed;
    $("lt-speed-v").textContent = L.speed ? "×" + fmt(L.speed / 96, L.speed < 96 ? 2 : 1) : "стоит";
    for (const b of sec.querySelectorAll(".lt-mark"))
      b.classList.toggle("on", +b.dataset.v === (b.dataset.for === "bright" ? L.bright : L.speed));
    const o = optionsOf(e, st.user), dirBox = $("lt-dir-box");
    dirBox.hidden = !o;
    if (o) {
      const key = e + ":" + o.labels.join();
      if (dirFor !== key) {
        dirFor = key;
        $("lt-dir-title").textContent = o.title;
        $("lt-dir").innerHTML = o.labels.map((t, i) => `<button data-o="${i}">${t}</button>`).join("");
      }
      const at = optionIndex(o.labels.length, L.option);
      for (const b of $("lt-dir").children) b.classList.toggle("on", +b.dataset.o === at);
    }
    const forced = forcedOf(e, st.user);
    for (const b of $("lt-mode").children) b.classList.toggle("on", +b.dataset.m === L.cmode);
    $("lt-mode").classList.toggle("lt-dim", !!forced);
    const mn = $("lt-mode-note");
    mn.textContent = forced === 1 ? "У этого эффекта своя радуга — режим цвета на него не действует." :
      forced >= 2 && forced <= 11 ? `У этого эффекта свои цвета: палитра «${PAL_RU[forced - 2]}». Фон и нажатия — твои.` :
      forced === 15 ? "Цвета берутся с картинки — она рисуется внизу страницы." :
      L.cmode === FXC.PICTURE && e !== 13 ? "Цвета берутся с картинки 1 — она рисуется внизу страницы." : "";
    mn.hidden = !mn.textContent;
    sec.querySelectorAll("#lt-sws .lt-sw").forEach((el, i) => {
      el.classList.toggle("on", i === st.sw);
      el.querySelector("i").style.background = "#" + rgbHex(L.c[i]);
      const inp = el.querySelector("input");
      if (document.activeElement !== inp) inp.value = "#" + rgbHex(L.c[i]).toLowerCase();
    });
    for (const b of $("lt-quick").children) b.classList.toggle("on", rgbHex(QUICK[+b.dataset.q]) === rgbHex(L.c[st.sw]));
    $("lt-pal-box").hidden = L.cmode !== FXC.PALETTE;
    $("lt-pals").classList.toggle("lt-dim", !!forced);
    $("lt-pal-v").textContent = PAL_RU[L.palette] || "";
    for (const b of $("lt-pals").children) b.classList.toggle("on", +b.dataset.p === L.palette);
    for (const b of $("lt-layer").children) b.classList.toggle("on", +b.dataset.l === L.layer);
    for (const inp of $("lt-over").querySelectorAll("input")) {
      inp.checked = !!(L.over & +inp.dataset.v);
      inp.disabled = st.noOver;
    }
    $("lt-over").classList.toggle("lt-dimbox", st.noOver);
    $("lt-over-note").textContent = st.noOver ? "В прошивке клавиатуры их ещё нет — обнови прошивку." :
      "Работают и с выключенным эффектом.";
    const bal = $("lt-balance"), balIn = bal.querySelector("input");
    balIn.checked = !(L.over & FXV.RAW);
    balIn.disabled = st.noRaw;
    bal.classList.toggle("lt-dimbox", st.noRaw);
    $("lt-balance-note").textContent = st.noRaw ? "выключатель появится после обновления прошивки" :
      balIn.checked ? "без них смеси с красным ярче, но белый голубеет, а жёлтый зеленеет" : "сейчас ярче: белый голубее, жёлтый зеленее";
    $("lt-fade-box").hidden = !L.layer;
    $("lt-fade").value = L.layerFade;
    $("lt-fade-v").textContent = "≈ " + secs(lifeMs(L.layerFade));
  }
  function setEffect(e) {
    st.look.effect = e;
    touched();
    st.lastTouch -= 2500; /* reactive effects show presses right away */
    change();
    ensurePics();
  }

  sec.addEventListener("click", (ev) => {
    const b = ev.target.closest("button");
    if (!b || !sec.contains(b)) return;
    const L = st.look;
    if (b.dataset.act === "prev" || b.dataset.act === "next") return setEffect(fxNext(L.effect, b.dataset.act === "prev" ? -1 : 1));
    if (b.classList.contains("lt-tile")) return setEffect(+b.dataset.e);
    if (b.classList.contains("lt-mark")) { L[b.dataset.for] = +b.dataset.v; return change(); }
    if (b.parentElement.id === "lt-dir") { L.option = +b.dataset.o; change(); return ensurePics(); }
    if (b.parentElement.id === "lt-mode") { L.cmode = +b.dataset.m; change(); return ensurePics(); }
    if (b.parentElement.id === "lt-quick") { L.c[st.sw] = QUICK[+b.dataset.q].slice(); return change(); }
    if (b.parentElement.id === "lt-pals") { L.palette = +b.dataset.p; return change(); }
    if (b.parentElement.id === "lt-layer") { L.layer = +b.dataset.l; st.lastTouch = -1e9; return change(); }
  });
  $("lt-bright").addEventListener("input", (ev) => { st.look.bright = +ev.target.value; change(); });
  $("lt-speed").addEventListener("input", (ev) => { st.look.speed = +ev.target.value; change(); });
  $("lt-fade").addEventListener("input", (ev) => { st.look.layerFade = +ev.target.value; change(); });
  $("lt-power").addEventListener("change", (ev) => setEffect(ev.target.checked ? st.lastEffect || 1 : 0));
  $("lt-balance").addEventListener("change", (ev) => {
    st.look.over = ev.target.checked ? st.look.over & ~FXV.RAW : st.look.over | FXV.RAW;
    change();
  });
  $("lt-over").addEventListener("change", (ev) => {
    const v = +ev.target.dataset.v;
    if (!v) return;
    st.look.over = ev.target.checked ? st.look.over | v : st.look.over & ~v;
    st.lastTouch = -1e9; /* the preview types by itself at once, so the layer shows */
    change();
  });
  sec.querySelectorAll("#lt-sws .lt-sw").forEach((el) => {
    const i = +el.dataset.sw, inp = el.querySelector("input");
    el.addEventListener("click", () => { st.sw = i; paintControls(); });
    inp.addEventListener("input", () => { const c = hexRgb(inp.value); if (c) { st.sw = i; st.look.c[i] = c; change(); } });
  });

  /* ---------- the constructor ---------- */
  const FIELD_RU = ["Вся клавиатура разом", "Слева направо", "Сверху вниз", "По диагонали ↘", "По диагонали ↗",
    "Кругами от центра", "Вокруг центра", "Каждая клавиша сама", "Змейкой по цепочке", "Спиралью снаружи внутрь",
    "От середины к краям", "Струями по столбцам", "Струями по рядам", "Вдоль бегущей синусоиды"];
  const WAVE_RU = ["Ровный свет", "Пила", "Треугольник", "Плавная волна", "Комета с хвостом", "Вагоны", "Искры",
    "Плазма", "Переливы", "Сердцебиение", "Пламя", "Светлая полоса", "Занавеси сияния", "Интерференция волн"];
  const OPT_RU = ["ничего не делает", "меняет направление", "четыре направления", "зигзаг или круг",
    "источники, стоячая волна, биения"];
  const HUE_RU = ["по волне", "по месту на клавиатуре", "по времени", "у каждой клавиши свой", "по яркости", "по месту и бегут",
    "по темпу набора"];
  const REACT_RU = ["нет", "свечение", "гаснет", "рябь", "лазер", "брызги", "глубина нажатия", "тепловая карта",
    "салют сам по себе", "музыка", "цвет экрана", "вспышка всей клавиатуры", "сила удара", "фонтан по колонке",
    "искры вокруг", "одна большая волна"]; /* рябь с шириной 128+ — волны складываются, 128 + n: ещё n капель сами */
  const HOW_RU = ["добавить к узору", "поверх узора", "только нажатия"];
  const FORCED_RU = [[0, "как выбрано в «Цвет»"], [1, "радуга"]].concat(PAL_RU.map((n, i) => [i + 2, `палитра «${n}»`]), [[15, "картинка 1"]]);
  const MK = [
    ["Узор", [
      { k: "field", t: "sel", l: "Бежит", o: FIELD_RU },
      { k: "back", t: "sw", l: "в обратную сторону" },
      { k: "wave", t: "sel", l: "Форма", o: WAVE_RU },
      { k: "opt", t: "sel", l: "Fn+/", o: OPT_RU },
    ]],
    ["Размер и темп", [
      { k: "scale", t: "rng", l: "Волн по ширине", max: 255, f: (v) => fmt(v / 16, 1) },
      { k: "rate", t: "rng", l: "Темп", max: 255, f: (v) => (v ? fmt(v / 16, 2) + " в с" : "стоит") },
      { k: "width", t: "rng", l: "Хвост, полоса, искры", max: 255, f: pct },
    ]],
    ["Цвет", [
      { k: "forced", t: "sel", l: "Цвета", o: FORCED_RU },
      { k: "hue", t: "sel", l: "Радуга идёт", o: HUE_RU },
      { k: "floor", t: "rng", l: "Свет в тени", max: 15, f: (v) => pct(v * 17) },
    ]],
    ["Нажатия", [
      { k: "react", t: "sel", l: "Ответ", o: REACT_RU },
      { k: "fade", t: "rng", l: "Гаснет за", max: 15, f: (v) => "≈ " + secs(lifeMs(v)) },
      { k: "how", t: "sel", l: "Как ложится", o: HOW_RU },
      { k: "c2", t: "sw", l: "вторым цветом" },
      { k: "presshue", t: "sw", l: "каждое нажатие своим цветом" },
    ]],
  ];
  const opts = (o) => o.map((x, i) => (Array.isArray(x) ? x : [i, x])).map(([v, t]) => `<option value="${v}">${esc(t)}</option>`).join("");
  $("lt-mk-form").innerHTML = MK.map(([title, rows]) => `<div class="lt-sec"><h4>${title}</h4>${rows.map((r) =>
    r.t === "sel" ? `<label class="lt-fr"><span>${r.l}</span><select data-k="${r.k}">${opts(r.o)}</select></label>` :
    r.t === "rng" ? `<label class="lt-fr rng"><span>${r.l}</span><input type="range" min="0" max="${r.max}" data-k="${r.k}"><b data-v="${r.k}"></b></label>` :
    `<label class="lt-switch lt-fr-sw"><input type="checkbox" data-k="${r.k}"><span></span>${r.l}</label>`).join("")}</div>`).join("");
  const MK_ROW = {};
  for (const [, rows] of MK) for (const r of rows) MK_ROW[r.k] = r;

  function paintMaker() {
    const n = st.mkN, d = decodeProg(st.drafts[n]), dirty = progHex(st.drafts[n]) !== progHex(st.user[n]);
    for (const b of $("lt-mk-n").children) {
      const i = +b.dataset.n;
      b.classList.toggle("on", i === n);
      b.classList.toggle("lt-dirty", progHex(st.drafts[i]) !== progHex(st.user[i]));
    }
    for (const el of $("lt-mk-form").querySelectorAll("[data-k]")) {
      const k = el.dataset.k, r = MK_ROW[k];
      if (r.t === "sw") el.checked = !!d[k];
      else if (r.t === "sel") {
        if (![...el.options].some((o) => +o.value === d[k])) el.insertAdjacentHTML("beforeend", `<option value="${d[k]}">своё (${d[k]})</option>`);
        el.value = d[k];
      } else {
        el.value = d[k];
        $("lt-mk-form").querySelector(`[data-v="${k}"]`).textContent = r.f(d[k]);
      }
    }
    const code = $("lt-mk-code");
    if (document.activeElement !== code) { code.value = progHex(st.drafts[n]); code.classList.remove("bad"); }
    $("lt-mk-save").disabled = !dirty;
    $("lt-mk-undo").disabled = !dirty;
    $("lt-mk-use").textContent = dirty ? "Сохранить и включить" : st.look.effect === FX_USER + n ? "Включён" : "Включить";
    $("lt-mk-use").disabled = !dirty && st.look.effect === FX_USER + n;
    if (dirty) setState("не сохранено", "", "lt-mk-state");
    else if ($("lt-mk-state").textContent === "не сохранено") setState("", "", "lt-mk-state");
  }
  function mkEdit(fn) {
    const d = decodeProg(st.drafts[st.mkN]);
    fn(d);
    st.drafts[st.mkN] = encodeProg(d);
    touched();
    st.lastTouch -= 2500;
    paintMaker();
  }
  $("lt-mk-form").addEventListener("input", (ev) => {
    const el = ev.target, k = el.dataset.k;
    if (!k) return;
    mkEdit((d) => { d[k] = MK_ROW[k].t === "sw" ? el.checked : +el.value; });
  });
  $("lt-mk-n").addEventListener("click", (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    st.mkN = +b.dataset.n;
    setState("", "", "lt-mk-state");
    paintMaker();
  });
  $("lt-mk-from").addEventListener("change", (ev) => {
    const e = +ev.target.value;
    if (PRESET_OF[e]) {
      st.drafts[st.mkN] = PRESET_OF[e].slice();
      touched();
      st.lastTouch -= 2500;
      paintMaker();
    }
    ev.target.value = "";
  });
  $("lt-mk-undo").addEventListener("click", () => { st.drafts[st.mkN] = st.user[st.mkN].slice(); paintMaker(); });
  async function mkSave() {
    const n = st.mkN, hex = progHex(st.drafts[n]);
    if (!connected()) { setState("не подключена — сохранить некуда", "bad", "lt-mk-state"); return false; }
    setState("Сохраняю…", "", "lt-mk-state");
    const r = await run(`fx user ${n} ${hex}`);
    const j = r.ok ? parseFxJson(r.lines) : null;
    if (!j || !j.user) { setState(r.error === "timeout" ? "клавиатура не ответила" : "не принято", "bad", "lt-mk-state"); return false; }
    adopt(j, false);
    setState(K.demo ? "Сохранено (демо)" : "Сохранено в клавиатуре", "good", "lt-mk-state");
    return true;
  }
  $("lt-mk-save").addEventListener("click", mkSave);
  $("lt-mk-use").addEventListener("click", async () => {
    const n = st.mkN;
    if (progHex(st.drafts[n]) !== progHex(st.user[n]) && !(await mkSave())) return;
    setEffect(FX_USER + n);
    paintMaker();
  });
  $("lt-mk-code").addEventListener("input", (ev) => {
    const p = hexProg(ev.target.value);
    ev.target.classList.toggle("bad", !p);
    if (p) { st.drafts[st.mkN] = p; paintMaker(); }
  });
  $("lt-mk-copy").addEventListener("click", async () => {
    try { await navigator.clipboard.writeText(progHex(st.drafts[st.mkN])); setState("Код скопирован", "good", "lt-mk-state"); }
    catch (e) { $("lt-mk-code").select(); setState("Выделил — скопируй ⌘C", "", "lt-mk-state"); }
  });

  /* ---------- the picture ---------- */
  function curPic() {
    const n = st.picN;
    if (!st.pics[n]) st.pics[n] = K.demo ? demoModel().pics[n].slice() : new Uint8Array(FX_LEDS * 3);
    return st.pics[n];
  }
  function drawPic() { picKc.draw(st.pics[st.picN] || (K.demo ? demoModel().pics[st.picN] : BLACK)); }
  function paintPicTools() {
    for (const b of $("lt-pic-n").children) b.classList.toggle("on", +b.dataset.n === st.picN);
    for (const b of $("lt-pic-tool").children) b.classList.toggle("on", b.dataset.t === st.picTool);
    const hex = rgbHex(st.picColor);
    $("lt-pic-color").parentElement.querySelector("i").style.background = "#" + hex;
    if (document.activeElement !== $("lt-pic-color")) $("lt-pic-color").value = "#" + hex.toLowerCase();
    for (const b of $("lt-pic-quick").children) b.classList.toggle("on", rgbHex(QUICK[+b.dataset.q]) === hex);
    $("lt-pic-show").textContent = st.look.effect === 13 && st.look.option % PICS === st.picN ? "Показана на клавиатуре" : "Показать на клавиатуре";
    $("lt-pic-canvas").style.cursor = st.picTool === "pick" ? "copy" : "crosshair";
  }
  function picState() {
    if (st.picFail) return setState("Клавиатура не ответила — часть клавиш не сохранена", "bad", "lt-pic-state");
    const n = st.picQ.size + (st.picPumping ? 1 : 0);
    if (!connected()) return setState("Не подключена — рисунок только здесь", "", "lt-pic-state");
    setState(n ? `Сохраняю… ${n}` : K.demo ? "Демо — клавиатура не трогается" : "Сохранено", n ? "" : "good", "lt-pic-state");
  }
  function paintKey(k) {
    if (!k || k.led < 0) return;
    const pic = curPic(), l = k.led;
    if (st.picTool === "pick") {
      st.picColor = Array.from(pic.subarray(3 * l, 3 * l + 3));
      st.picTool = "brush";
      paintPicTools();
      return;
    }
    const c = st.picTool === "erase" ? [0, 0, 0] : st.picColor;
    if (rgbHex(pic.subarray(3 * l, 3 * l + 3)) === rgbHex(c)) return;
    pic.set(c, 3 * l);
    st.picDraw = true;
    if (connected()) {
      st.picQ.set(st.picN + ":" + l, `fx pic ${st.picN} ${l} ${rgbHex(c)}`);
      pumpPic();
    }
    picState();
  }
  async function pumpPic() { /* one key at a time: the console takes one command at a time anyway */
    if (st.picPumping) return;
    st.picPumping = true;
    st.picFail = false;
    while (st.picQ.size) {
      const [key, line] = st.picQ.entries().next().value;
      st.picQ.delete(key);
      picState();
      const r = await run(line);
      if (!r.ok) st.picFail = true;
    }
    st.picPumping = false;
    picState();
  }
  async function picFill(c) {
    const n = st.picN, pic = curPic();
    for (let i = 0; i < FX_LEDS; i++) pic.set(c, 3 * i);
    for (const k of [...st.picQ.keys()]) if (k.startsWith(n + ":")) st.picQ.delete(k);
    st.picDraw = true;
    if (!connected()) return picState();
    st.picQ.set(n + ":fill", `fx pic ${n} fill ${rgbHex(c)}`);
    pumpPic();
  }
  $("lt-pic-n").addEventListener("click", async (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    st.picN = +b.dataset.n;
    paintPicTools();
    st.picDraw = true;
    if (!st.pics[st.picN] && connected() && !K.demo) {
      setState("Загружаю…", "", "lt-pic-state");
      await loadPic(st.picN);
      picState();
    }
  });
  $("lt-pic-tool").addEventListener("click", (ev) => {
    const b = ev.target.closest("button");
    if (b) { st.picTool = b.dataset.t; paintPicTools(); }
  });
  $("lt-pic-quick").addEventListener("click", (ev) => {
    const b = ev.target.closest("button");
    if (!b) return;
    st.picColor = QUICK[+b.dataset.q].slice();
    if (st.picTool !== "brush") st.picTool = "brush";
    paintPicTools();
  });
  $("lt-pic-color").addEventListener("input", (ev) => {
    const c = hexRgb(ev.target.value);
    if (c) { st.picColor = c; st.picTool = "brush"; paintPicTools(); }
  });
  $("lt-pic-fill").addEventListener("click", () => picFill(st.picColor.slice()));
  $("lt-pic-clear").addEventListener("click", () => picFill([0, 0, 0]));
  $("lt-pic-show").addEventListener("click", () => {
    st.look.option = st.picN;
    setEffect(13);
    paintPicTools();
  });

  /* ---------- the tab, the connection ---------- */
  K.onTab(async (v) => {
    if (v === "light") {
      if (tabOpen) return;
      tabOpen = true;
      start();
      if (connected() && !st.loaded) await load();
      if (!K.demo && K.board && K.board.connected && !st.streaming) { st.streaming = true; await K.streamOn(); }
    } else if (tabOpen) {
      tabOpen = false;
      stop();
      main.held.clear();
      maker.held.clear();
      if (st.streaming) { st.streaming = false; await K.streamOff(); }
    }
  });
  K.onState((s) => {
    if (!s) {
      st.loaded = false;
      st.noOver = st.noRaw = false;
      st.kb = null;
      st.pics = [null, null, null, null, null];
      if (st.streaming) { st.streaming = false; K.streamOff(); }
      idleState();
      picState();
      return;
    }
    st.loaded = false;
    if (tabOpen) {
      load();
      if (s === true && !st.streaming) { st.streaming = true; K.streamOn(); }
    }
  });
  let tick = 0;
  setInterval(async () => { /* the look can change on the keyboard itself (Fn+Del \ [ ] / arrows L): look every 4 s (12 s over the air) */
    if (!tabOpen || K.demo || !st.loaded || st.loading || st.sending || st.sendTimer || !connected()) return;
    if (performance.now() - st.dirtyAt < 2500 || st.picPumping) return;
    if (++tick % (K.board.air ? 3 : 1)) return;
    const r = await run("fx json");
    const j = r.ok ? parseFxJson(r.lines) : null;
    if (!j || st.sending || st.sendTimer) return;
    const userChanged = j.user && j.user.some((p, i) => progHex(p) !== progHex(st.user[i]));
    if (lookCmd(j.look, st.kb) || userChanged) { adopt(j, false); ensurePics(); }
  }, 4000);

  async function loadEngine() {
    try {
      let inst = null;
      if (WebAssembly.instantiateStreaming) {
        try { inst = (await WebAssembly.instantiateStreaming(fetch("fx.wasm"), {})).instance; } catch (e) { inst = null; }
      }
      if (!inst) {
        const r = await fetch("fx.wasm");
        if (!r.ok) throw new Error("fx.wasm " + r.status);
        inst = (await WebAssembly.instantiate(await r.arrayBuffer(), {})).instance;
      }
      eng = new Engine(inst.exports);
      ledOf = ledsByName(eng.ledmap()); /* the firmware's own table */
      for (const k of KEYS) k.led = k.name in ledOf ? ledOf[k.name] : -1;
      ghostKeys();
      nameMap();
      for (let i = 0; i < FX_USERS; i++) eng.setUser(i, st.user[i]);
      st.heatDirty = true;
    } catch (e) {
      engErr = true;
    }
    paintHeader();
  }

  paintAll();
  paintMaker();
  paintPicTools();
  idleState();
  picState();
  loadEngine();
  if (K.demo) load(true);
})();
