/* Lighting effects engine (fx.h, docs/17-lighting.md). Built for the keyboard, the Mac and WebAssembly. */
#include "fx.h"
#include "keymap_fun68.h"

#define PROG(f, w, sc, ra, wi, h, r, m) {(uint8_t)(f), (uint8_t)(w), sc, ra, wi, (uint8_t)(h), (uint8_t)(r), (uint8_t)(m)}
#define OPT(o) ((o) << 4)
#define FLOOR(n) ((n) << 4)
#define FADE(n) ((n) << 4)
#define RAINBOW (1 << 4)
#define PAL(p) (((p) + 2) << 4)
#define PICTURE (15 << 4)

/* The effects. 1..24: the MonsGeek app's numbers and names (LightList in the app), drawn our way from the name.
 * 32..: ours, most of them the same parts with other numbers. */
static const struct { uint8_t id; struct fx_prog p; } presets[] = {
    {1, PROG(FXF_X, FXW_CONST, 16, 0, 0, FXH_FIELD, 0, 0)},                            /* Always On */
    {2, PROG(FXF_FLAT, FXW_SINE, 0, 8, 0, FXH_TIME, 0, 0)},                            /* Dynamic breathing */
    {3, PROG(FXF_FLAT, FXW_CONST, 0, 4, 0, FXH_TIME, 0, RAINBOW)},                     /* Spectrum cycle */
    {4, PROG(FXF_X, FXW_SINE | OPT(FXO_AXIS4), 16, 12, 0, FXH_PHASE | FLOOR(5), 0, 0)}, /* Drift */
    {5, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_RIPPLE | FADE(5), FXM_ONLY | FXM_PRESSHUE)}, /* Waves ripple */
    {6, PROG(FXF_HASH, FXW_SPARK, 0, 10, 48, FXH_HASH, 0, 0)},                         /* Stars twinkle */
    {7, PROG(FXF_PATH, FXW_COMET | OPT(FXO_PATH2), 16, 5, 40, FXH_PHASE, 0, 0)},       /* Steady stream */
    {8, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_GLOW | FADE(4), FXM_ONLY | FXM_PRESSHUE)}, /* Like Shadows */
    {9, PROG(FXF_MIRX | FXF_BACK, FXW_COMET, 16, 10, 70, FXH_FIELD, 0, 0)},            /* Peaks rising one after another */
    {10, PROG(FXF_CURVE, FXW_BAND, 16, 10, 110, FXH_FIELD, 0, 0)},                      /* Sine Wave */
    {11, PROG(FXF_RAD, FXW_SINE | OPT(FXO_REV), 24, 12, 0, FXH_PHASE | FLOOR(4), 0, 0)}, /* Flowing Spring */
    {12, PROG(FXF_DIAG, FXW_CONST, 16, 10, 0, FXH_FIELDT, 0, RAINBOW)},                /* Flowers Blooming */
    {13, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, 0, PICTURE)},                           /* User Picture */
    {14, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_CROSS | FADE(5), FXM_ONLY | FXM_PRESSHUE)}, /* Laser */
    {15, PROG(FXF_ANG, FXW_SINE | OPT(FXO_REV), 16, 8, 0, FXH_PHASE | FLOOR(4), 0, 0)}, /* Peak Turn */
    {16, PROG(FXF_ANTI, FXW_COMET, 24, 10, 90, FXH_PHASE, 0, 0)},                      /* Colorful vertical and horizontal */
    {17, PROG(FXF_COLRAIN, FXW_COMET, 16, 8, 70, FXH_HASH, 0, 0)},                     /* Snow */
    {18, PROG(FXF_ROWRAIN, FXW_COMET, 16, 10, 100, FXH_HASH, 0, 0)},                   /* Meteor */
    {19, PROG(FXF_FLAT, FXW_CONST, 0, 4, 0, FXH_TIME, FXR_DARK | FADE(3), 0)},         /* Light Trace */
    {20, PROG(FXF_FLAT, FXW_CONST, 0, 0, 1, 0, FXR_AUDIO, FXM_ONLY)},                  /* Audio Visualizer 3: from the middle row */
    {21, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_SCREEN, FXM_ONLY)},                 /* Screen Brightness Sync */
    {22, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_AUDIO, FXM_ONLY)},                  /* Audio Visualizer */
    {23, PROG(FXF_PATH, FXW_SQUARE, 48, 6, 100, FXH_PHASE, 0, 0)},                     /* Train */
    {24, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_AUTO | FADE(4), FXM_ONLY | FXM_PRESSHUE)}, /* Endless */
    /* ours: the analog keys first */
    {32, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_DEPTH, FXM_ONLY)},                  /* depth: lit as deep as pressed */
    {33, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_DEPTH, FXM_ONLY | RAINBOW)},        /* depth in rainbow colours */
    {34, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_SPLASH | FADE(5), FXM_ONLY | FXM_PRESSHUE)}, /* splash by force */
    {35, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_HEAT, FXM_ONLY | PAL(FXP_HEAT))},  /* typing heat map */
    {36, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, FLOOR(2), FXR_PULSE | FADE(6), FXM_ADD)}, /* every press flashes all */
    {37, PROG(FXF_X, FXW_AURORA, 36, 4, 0, FXH_PHASE, 0, PAL(FXP_AURORA))},            /* aurora */
    {38, PROG(FXF_Y, FXW_FIRE, 16, 20, 0, FXH_LEVEL, 0, PAL(FXP_FIRE))},               /* fire from the bottom row */
    {39, PROG(FXF_COLRAIN, FXW_COMET, 16, 5, 110, FXH_LEVEL, 0, PAL(FXP_MATRIX))},     /* matrix rain */
    {40, PROG(FXF_FLAT, FXW_PLASMA, 16, 6, 0, FXH_PHASE | FLOOR(3), 0, 0)},                       /* plasma */
    {41, PROG(FXF_FLAT, FXW_HEART, 0, 9, 0, 0, 0, 0)},                                 /* heartbeat */
    {42, PROG(FXF_X, FXW_SINE | OPT(FXO_AXIS4), 12, 5, 0, FXH_PHASE | FLOOR(6), 0, PAL(FXP_OCEAN))}, /* ocean */
    {43, PROG(FXF_HASH, FXW_NOISE, 16, 8, 0, FXH_LEVEL, 0, PAL(FXP_FIRE))},            /* candles */
    {44, PROG(FXF_Y, FXW_CONST, 16, 0, 0, FXH_FIELD, 0, PAL(FXP_SUNSET))},             /* sunset, still */
    {45, PROG(FXF_SPIRAL, FXW_COMET, 32, 6, 60, FXH_PHASE, 0, 0)},                     /* spiral */
    {46, PROG(FXF_RAD, FXW_NOISE, 16, 6, 0, FXH_PHASE | FLOOR(6), 0, PAL(FXP_LAVA))},             /* lava */
    {47, PROG(FXF_X, FXW_CONST, 16, 0, 0, FXH_FIELD | FLOOR(3), FXR_RIPPLE | FADE(5), FXM_TOP | FXM_C2)}, /* gradient + ripples */
    {48, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_FORCE | FADE(3), FXM_ONLY)},       /* how hard each press was */
    {49, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_COLUMN | FADE(5), FXM_ONLY | FXM_PRESSHUE)}, /* fountains */
    {50, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_SPARKS | FADE(5), FXM_ONLY | FXM_PRESSHUE)}, /* sparks */
    {51, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_WAVE | FADE(2), FXM_ONLY | FXM_PRESSHUE)},   /* one big wave */
    {52, PROG(FXF_FLAT, FXW_CONST, 0, 0, 1, 0, FXR_HEAT, FXM_ONLY | PAL(FXP_HEAT))},  /* heat of the last minute */
    {53, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, FXH_WPM, 0, RAINBOW)},                     /* colour of typing speed */
    {54, PROG(FXF_X, FXW_SINE | OPT(FXO_AXIS4), 16, 8, 0, FXH_PHASE | FLOOR(4), FXR_RIPPLE | FADE(5), FXM_TOP | FXM_C2)}, /* drift + ripples */
    {55, PROG(FXF_HASH, FXW_SPARK, 0, 8, 40, FXH_HASH, FXR_GLOW | FADE(3), FXM_TOP | FXM_PRESSHUE)}, /* stars + presses */
    {56, PROG(FXF_FLAT, FXW_CONST, 0, 0, 0, 0, FXR_GLOW | FADE(1), FXM_ONLY | FXM_PRESSHUE)}, /* long shadows */
    {57, PROG(FXF_FLAT, FXW_INTERF | OPT(FXO_WAVES), 64, 10, 0, FXH_PHASE, 0, 0)},     /* interference */
    {58, PROG(FXF_FLAT, FXW_CONST, 0, 0, FXR_ADDUP, 0, FXR_RIPPLE | FADE(0), FXM_ONLY | FXM_PRESSHUE)}, /* waves meet */
    {59, PROG(FXF_FLAT, FXW_CONST, 0, 0, FXR_ADDUP | 1, 0, FXR_RIPPLE | FADE(0), FXM_ONLY)}, /* drops on water */
};
#define NPRESETS ((int)(sizeof presets / sizeof presets[0]))

static const uint8_t palettes[FXP_COUNT][4][3] = {
    {{0, 0, 0}, {200, 0, 0}, {255, 90, 0}, {255, 210, 60}},       /* fire */
    {{0, 10, 40}, {0, 60, 160}, {0, 160, 200}, {120, 230, 255}},  /* ocean */
    {{0, 0, 0}, {0, 50, 0}, {0, 170, 30}, {190, 255, 190}},       /* matrix */
    {{40, 0, 80}, {200, 0, 80}, {255, 90, 0}, {255, 200, 60}},    /* sunset */
    {{0, 30, 0}, {20, 120, 0}, {120, 200, 0}, {255, 230, 120}},   /* forest */
    {{0, 0, 40}, {0, 80, 200}, {100, 200, 255}, {255, 255, 255}}, /* ice */
    {{20, 0, 0}, {160, 0, 0}, {255, 60, 0}, {255, 180, 0}},       /* lava */
    {{255, 0, 160}, {120, 0, 255}, {0, 200, 255}, {0, 255, 120}}, /* neon */
    {{0, 0, 160}, {0, 200, 0}, {255, 220, 0}, {255, 0, 0}},       /* heat */
    {{0, 40, 20}, {0, 200, 100}, {60, 120, 255}, {180, 0, 200}},  /* aurora */
};

static const int8_t sin_tab[256] = { /* 127 * sin */
    0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46, 49, 51, 54, 57, 60, 63, 65, 68, 71, 73, 76, 78, 81,
    83, 85, 88, 90, 92, 94, 96, 98, 100, 102, 104, 106, 107, 109, 111, 112, 113, 115, 116, 117, 118, 120, 121, 122,
    122, 123, 124, 125, 125, 126, 126, 126, 127, 127, 127, 127, 127, 127, 127, 126, 126, 126, 125, 125, 124, 123, 122,
    122, 121, 120, 118, 117, 116, 115, 113, 112, 111, 109, 107, 106, 104, 102, 100, 98, 96, 94, 92, 90, 88, 85, 83,
    81, 78, 76, 73, 71, 68, 65, 63, 60, 57, 54, 51, 49, 46, 43, 40, 37, 34, 31, 28, 25, 22, 19, 16, 12, 9, 6, 3, 0,
    -3, -6, -9, -12, -16, -19, -22, -25, -28, -31, -34, -37, -40, -43, -46, -49, -51, -54, -57, -60, -63, -65, -68,
    -71, -73, -76, -78, -81, -83, -85, -88, -90, -92, -94, -96, -98, -100, -102, -104, -106, -107, -109, -111, -112,
    -113, -115, -116, -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
    -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118, -117, -116, -115,
    -113, -112, -111, -109, -107, -106, -104, -102, -100, -98, -96, -94, -92, -90, -88, -85, -83, -81, -78, -76, -73,
    -71, -68, -65, -63, -60, -57, -54, -51, -49, -46, -43, -40, -37, -34, -31, -28, -25, -22, -19, -16, -12, -9, -6,
    -3,
};

/* per LED, filled once: coordinates 0..255, distance and angle from the centre, a fixed random number, the order
 * along the LED chain (a Z) and round the keyboard from the outside in */
static uint8_t fx_x[FX_LEDS], fx_y[FX_LEDS], fx_rad[FX_LEDS], fx_ang[FX_LEDS], fx_hash[FX_LEDS], fx_path[FX_LEDS],
    fx_spiral[FX_LEDS], col[FX_LEDS], row[FX_LEDS];

/* field units from one key to the next: the soft head and edges of comets and trains are one key long, so they move
 * smoothly instead of jumping from key to key (16 x 5 keys is a coarse screen) */
static const uint8_t key_step[FXF_COUNT] = {0, 17, 64, 40, 40, 16, 12, 0, 4, 4, 34, 64, 17, 0};

static uint8_t sin8(uint8_t a) { return (uint8_t)(128 + sin_tab[a]); }

static int sin_q8(uint32_t a) /* a: angle, 256 a turn in Q8; -128..127 in Q8, between the table steps too (a source
                                    moved in steps of the table every 50 ms, and the waves jumped with it) */
{
    int s0 = sin8((uint8_t)(a >> 8)) - 128, s1 = sin8((uint8_t)((a >> 8) + 1u)) - 128;
    return s0 * 256 + (s1 - s0) * (int)(a & 255u);
}

static uint8_t hash8(uint32_t n)
{
    n = (n ^ 0x5bd1e995u) * 2654435761u;
    return (uint8_t)((n ^ (n >> 15)) >> 24);
}

static uint8_t tri8(uint8_t h) { return (uint8_t)(h < 128u ? h * 2u : (255u - h) * 2u); }
static uint8_t gamma8(uint8_t v) { return (uint8_t)((v * v + 255u) >> 8); }
static uint8_t mix8(uint8_t a, uint8_t b, uint8_t t) { return (uint8_t)((a * (255u - t) + b * t + 127u) / 255u); }

static void hue_rgb(uint8_t h, uint8_t c[3])
{
    uint8_t s = h / 43u, f = (uint8_t)((h - s * 43u) * 6u), q = (uint8_t)(255u - f);
    static const uint8_t pat[6][3] = {{0, 1, 3}, {2, 0, 3}, {3, 0, 1}, {3, 2, 0}, {1, 3, 0}, {0, 3, 2}};
    for (int i = 0; i < 3; i++) { /* 0 = full, 1 = rising f, 2 = falling q, 3 = off */
        uint8_t k = pat[s < 6u ? s : 5u][i];
        c[i] = k == 0 ? 255u : k == 1 ? f : k == 2 ? q : 0u;
    }
}

static void pal_rgb(int p, uint8_t h, uint8_t c[3])
{
    const uint8_t(*s)[3] = palettes[p < FXP_COUNT ? p : 0];
    uint32_t pos = h * 3u, i = pos >> 8, t = pos & 255u; /* 3 segments between 4 stops */
    if (i > 2u) {
        i = 2u;
        t = 255u;
    }
    for (int k = 0; k < 3; k++)
        c[k] = mix8(s[i][k], s[i + 1][k], (uint8_t)t);
}

static uint8_t noise8(uint32_t x) /* smooth random along x: a new value every 256; seamless where x wraps past 0 */
{
    uint8_t a = hash8(x >> 8), b = hash8(((x >> 8) + 1u) & 0xFFFFFFu), f = (uint8_t)x;
    uint32_t t2 = (uint32_t)f * f >> 8, s = t2 * (768u - 2u * f) >> 8;
    return (uint8_t)(a + (((int32_t)b - a) * (int32_t)s >> 8));
}

static uint8_t iatan2(int y, int x) /* 0..255 round the circle; linear within each octant (+-4 degrees) */
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (!ax && !ay)
        return 0;
    int a = ax >= ay ? ay * 32 / ax : 64 - ax * 32 / ay;
    if (x < 0)
        a = 128 - a;
    if (y < 0)
        a = 256 - a;
    return (uint8_t)a;
}

static uint32_t isqrt(uint32_t v)
{
    uint32_t r = 0;
    while ((r + 1u) * (r + 1u) <= v)
        r++;
    return r;
}

static uint32_t len2(int dx, int dy) /* approximate length, in the units of dx, dy */
{
    uint32_t a = (uint32_t)(dx < 0 ? -dx : dx), b = (uint32_t)(dy < 0 ? -dy : dy);
    return a > b ? a + b * 3u / 8u : b + a * 3u / 8u;
}

/* Between two keys, 1/16 of a key, by the difference of their cell[]: rows -4..4, columns -16..15, floor(16 * sqrt(x^2 +
 * y^2)). A true root: with len2() the rings were octagons, a whole key off. In flash: RAM is short */
static const uint8_t key_dist[9 * 32] = {
    255, 248, 232, 217, 202, 187, 172, 157, 143, 128, 115, 102, 90, 80, 71, 65, 64, 65, 71, 80, 90, 102, 115, 128,
    143, 157, 172, 187, 202, 217, 232, 248, 255, 244, 229, 213, 197, 182, 167, 151, 136, 121, 107, 93, 80, 67, 57, 50,
    48, 50, 57, 67, 80, 93, 107, 121, 136, 151, 167, 182, 197, 213, 229, 244, 255, 242, 226, 210, 194, 178, 163, 147,
    131, 116, 101, 86, 71, 57, 45, 35, 32, 35, 45, 57, 71, 86, 101, 116, 131, 147, 163, 178, 194, 210, 226, 242, 255,
    240, 224, 208, 192, 176, 160, 144, 128, 113, 97, 81, 65, 50, 35, 22, 16, 22, 35, 50, 65, 81, 97, 113, 128, 144,
    160, 176, 192, 208, 224, 240, 255, 240, 224, 208, 192, 176, 160, 144, 128, 112, 96, 80, 64, 48, 32, 16, 0, 16, 32,
    48, 64, 80, 96, 112, 128, 144, 160, 176, 192, 208, 224, 240, 255, 240, 224, 208, 192, 176, 160, 144, 128, 113, 97,
    81, 65, 50, 35, 22, 16, 22, 35, 50, 65, 81, 97, 113, 128, 144, 160, 176, 192, 208, 224, 240, 255, 242, 226, 210,
    194, 178, 163, 147, 131, 116, 101, 86, 71, 57, 45, 35, 32, 35, 45, 57, 71, 86, 101, 116, 131, 147, 163, 178, 194,
    210, 226, 242, 255, 244, 229, 213, 197, 182, 167, 151, 136, 121, 107, 93, 80, 67, 57, 50, 48, 50, 57, 67, 80, 93,
    107, 121, 136, 151, 167, 182, 197, 213, 229, 244, 255, 248, 232, 217, 202, 187, 172, 157, 143, 128, 115, 102, 90,
    80, 71, 65, 64, 65, 71, 80, 90, 102, 115, 128, 143, 157, 172, 187, 202, 217, 232, 248,
};
static uint8_t cell[FX_LEDS]; /* row * 32 + column */

void fx_init(void)
{
    uint16_t key[FX_LEDS];
    for (int i = 0; i < FX_LEDS; i++) {
        int x = led_x[i], y = led_y[i] - 1; /* 0..15, 0..4 */
        col[i] = (uint8_t)x;
        row[i] = (uint8_t)y;
        cell[i] = (uint8_t)(y * 32 + x);
        fx_x[i] = (uint8_t)(x * 17);
        fx_y[i] = (uint8_t)(y * 255 / 4);
        int dx = 2 * x - 15, dy = 2 * y - 4; /* half keys from the centre */
        fx_rad[i] = (uint8_t)(isqrt((uint32_t)(dx * dx + dy * dy)) * 255u / 16u);
        fx_ang[i] = iatan2(-dy, dx);
        fx_hash[i] = hash8((uint32_t)i * 7919u);
        fx_path[i] = (uint8_t)(i * 255 / (FX_LEDS - 1));
        int ring = x < 15 - x ? x : 15 - x;
        ring = y < ring ? y : ring;
        ring = 4 - y < ring ? 4 - y : ring;
        key[i] = (uint16_t)(ring * 256 + (uint8_t)(160 - fx_ang[i])); /* outside first, clockwise from the left */
    }
    for (int i = 0; i < FX_LEDS; i++) { /* rank = how many come before */
        int r = 0;
        for (int j = 0; j < FX_LEDS; j++)
            r += key[j] < key[i] || (key[j] == key[i] && j < i);
        fx_spiral[i] = (uint8_t)(r * 255 / (FX_LEDS - 1));
    }
}

const struct fx_prog *fx_program(int effect, const struct fx_prog *user)
{
    if (effect >= FX_USER && effect < FX_USER + FX_USERS)
        return user ? &user[effect - FX_USER] : 0;
    for (int i = 0; i < NPRESETS; i++)
        if (presets[i].id == effect)
            return &presets[i].p;
    return 0;
}

int fx_next(int effect, int dir)
{
    int n = NPRESETS + 1 + FX_USERS, at = 0; /* 0 = off, then the table, then the user's */
    for (int i = 0; i < NPRESETS; i++)
        if (presets[i].id == effect)
            at = i + 1;
    if (effect >= FX_USER && effect < FX_USER + FX_USERS)
        at = NPRESETS + 1 + effect - FX_USER;
    at = (at + (dir < 0 ? n - 1 : 1)) % n;
    return at == 0 ? 0 : at <= NPRESETS ? presets[at - 1].id : FX_USER + at - NPRESETS - 1;
}

void fx_defaults(struct fx_look *L)
{
    static const struct fx_look d = {0, 96, 96, 0, FXC_SOLID, FXP_OCEAN, 0, 5,
                                     {{255, 255, 255}, {0, 120, 255}, {0, 0, 0}}, 0, {0, 0}};
    *L = d;
}

void fx_press(struct fx_state *S, int led, uint32_t now, uint8_t strength)
{
    if (led < 0 || led >= FX_LEDS)
        return;
    S->hue = (uint8_t)(S->hue + 47u);
    S->glow[led] = 255u << 8;
    S->glow_h[led] = S->hue;
    S->glow_s[led] = strength;
    S->recent[led] = (uint16_t)(S->recent[led] > 65535u - (24u << 8) ? 65535u : S->recent[led] + (24u << 8));
    S->pulse = 255u << 8;
    (void)now;
    int e = 0;
    for (int k = 0; k < FX_EVENTS; k++) { /* the clock is the effect's */
        if (S->ev[k].used && S->ev[k].led == led && S->atime - S->ev[k].t1 < S->hold) {
            S->ev[k].t1 = S->atime;
            return;
        }
        if (!S->ev[k].used || (S->ev[e].used && S->atime - S->ev[k].t1 > S->atime - S->ev[e].t1))
            e = k; /* a free place, or the oldest wave */
    }
    S->ev[e].t0 = S->ev[e].t1 = S->atime;
    S->ev[e].led = (uint8_t)led;
    S->ev[e].str = strength ? strength : 1u;
    S->ev[e].hue = S->hue;
    S->ev[e].used = 1;
}

void fx_erased(struct fx_state *S, int led)
{
    if (led >= 0 && led < FX_LEDS)
        S->err[led] = 255u << 8;
}

struct ctx { /* one frame */
    const struct fx_prog *P;
    const struct fx_look *L;
    const struct fx_in *in;
    struct fx_state *S;
    uint8_t mode, pal;
    uint32_t speed;
};

static void color_of(const struct ctx *c, uint8_t h, bool wrap, int i, uint8_t out[3])
{
    switch (c->mode) {
    case FXC_RAINBOW: hue_rgb(h, out); return;
    case FXC_GRADIENT:
        for (int k = 0; k < 3; k++)
            out[k] = mix8(c->L->c[0][k], c->L->c[1][k], wrap ? tri8(h) : h);
        return;
    case FXC_PICTURE:
        for (int k = 0; k < 3; k++)
            out[k] = c->in->picture ? c->in->picture[i][k] : 0;
        return;
    case FXC_PALETTE: pal_rgb(c->pal, wrap ? tri8(h) : h, out); return;
    default:
        for (int k = 0; k < 3; k++)
            out[k] = c->L->c[0][k];
    }
}

static bool wave_neg; /* layer(): the waves there sum to a trough */

/* The waves of all the presses, added up with their signs, per LED (31.12: "interference for ALL waves, not a mode of its
 * own"): a crest, then a trough; a crest and a trough cancel, two crests make it brighter. A pressed key is a source: it
 * swings while it is being pressed and one train of waves more, so a key hit again and again sends one long train, in
 * step with itself (01.01.2027: a wave for every press filled the whole keyboard with an even light). Ripple, splash,
 * Endless: a train is one wave 8 keys long, 12 keys a second; the big wave 16 keys; waves meet and drops: two waves 5
 * keys long, 5 a second (4 keys were a checkerboard on so few lights). Distances in half keys, Q8 */
static int16_t wave_sum[FX_LEDS];
static uint8_t wave_hue[FX_LEDS];
static uint32_t wave_gain; /* Q8: x1.5, one crest (127) shows at 190 and two in step at full light */
#define WAVE_MAX 232u      /* a stronger sum is scaled down to this, or its dark lines drown in the light; at 255 the crests
                              rose twice as steeply, at 192 everything was a fifth dimmer */

static bool is_wave(uint32_t kind)
{
    return kind == FXR_SPLASH || kind == FXR_RIPPLE || kind == FXR_WAVE || kind == FXR_AUTO || kind == FXR_INTERF;
}

static uint32_t wave_len(uint32_t kind) { return kind == FXR_WAVE ? 8192u : kind == FXR_INTERF ? 2560u : 4096u; }
static uint32_t train_len(uint32_t kind) { return wave_len(kind) * (kind == FXR_INTERF ? 2u : 1u); }
static uint32_t wave_div(uint32_t kind) { return kind == FXR_INTERF ? 38u : 16u; } /* 96 / div = Q8 half keys a ms */

#ifndef FX_WASM
__attribute__((optimize("O2"))) /* the busiest loop of a frame: every wave on the way for every LED */
#endif
static void waves(struct fx_state *S, uint32_t kind, uint32_t life, uint8_t top[FX_LEDS], bool hues)
{
    uint32_t div = wave_div(kind), turn = (256u << 16) / wave_len(kind);
    int len = (int)train_len(kind), reach = (int)(life * 12u); /* how far it gets: the same for the slow and the fast */
    uint32_t per_d = (256u << 12) / (uint32_t)reach, per_end = (256u << 12) / (uint32_t)(len / 4);
    for (int e = 0; e < FX_EVENTS; e++) {
        uint32_t age = S->atime - S->ev[e].t0, since = S->atime - S->ev[e].t1, str = S->ev[e].str;
        uint32_t v = kind == FXR_SPLASH ? 96u * (64u + str) / 192u : 96u;
        if (!S->ev[e].used || since > 65535u)
            continue;
        int tail = (int)(since * v / div) - len; /* where the train ends */
        if (tail >= reach || tail > 32 * 256)    /* gone: 16 keys is past every corner */
            continue;
        uint32_t front = age * v / div, amp = kind == FXR_SPLASH ? 96u + str * 159u / 255u : 255u; /* soft 40 % */
        int ahead = front < (uint32_t)reach ? (int)front : reach;
        uint32_t phase = front % wave_len(kind) + wave_len(kind) * 8u; /* a whole number of waves on, never below 0 */
        if (kind == FXR_AUTO && age < 80u) /* Endless: its own bursts swell in; a press shows at once */
            amp = amp * age / 80u;
        const uint8_t *dist = &key_dist[4 * 32 + 16] - cell[S->ev[e].led];
        for (int i = 0; i < FX_LEDS; i++) {
            int d = dist[cell[i]] << 5;
            if (d >= ahead || d <= tail)
                continue;
            uint32_t far = (uint32_t)d * per_d >> 12, env = (65536u - far * far) >> 8; /* bright most of its way */
            if (d - tail < len / 4) /* the last quarter of the train dies away */
                env = env * ((uint32_t)(d - tail) * per_end >> 12) >> 8;
            int a = sin_tab[(phase - (uint32_t)d) * turn >> 16 & 255u] * (int)(env * amp) >> 16;
            wave_sum[i] = (int16_t)(wave_sum[i] + a);
            if (hues && (a < 0 ? -a : a) >= top[i]) { /* rainbow, a palette: the colour of the strongest wave here */
                top[i] = (uint8_t)(a < 0 ? -a : a);
                wave_hue[i] = S->ev[e].hue;
            }
        }
    }
}

/* the press layer for LED i: brightness 0..255 and its colour */
static uint8_t layer(const struct ctx *c, int kind, uint32_t life, int i, uint8_t mixf, uint8_t rc[3])
{
    const struct fx_in *in = c->in;
    struct fx_state *S = c->S;
    uint32_t lvl = 0;
    uint8_t h = S->glow_h[i];
    switch (kind) {
    case FXR_GLOW:
    case FXR_DARK: lvl = S->glow[i] >> 8; break;
    case FXR_PULSE: lvl = S->pulse >> 8; h = S->hue; break;
    case FXR_DEPTH:
        lvl = in->depth ? in->depth[i] : 0u;
        color_of(c, (uint8_t)lvl, false, i, rc);
        /* A touch of 0.1 mm (6/255) shows at 60, enough after the gamma in apply(); below that it rises from 0 to
         * 60 instead of jumping (31.12): the old step at 1/255 turned the sensors' rest noise and the small offsets
         * some keys sit at into red flashes. Every depth still lights in proportion; light.c averages it in time */
        return (uint8_t)((lvl < 6u ? lvl * 10u : 60u) + lvl * 195u / 255u);
    case FXR_FORCE: { /* soft blue .. hard red; gradient / palette: along them */
        lvl = S->glow[i] >> 8;
        uint8_t s = S->glow_s[i];
        if (c->mode == FXC_GRADIENT || c->mode == FXC_PALETTE)
            color_of(c, s, false, i, rc);
        else
            hue_rgb((uint8_t)(160u - s * 160u / 255u), rc);
        return (uint8_t)lvl;
    }
    case FXR_HEAT:
        lvl = c->P->width == 1u ? S->recent[i] >> 8 : in->heat ? in->heat[i] : 0u;
        color_of(c, (uint8_t)lvl, false, i, rc);
        return (uint8_t)(lvl ? 50u + lvl * 205u / 255u : 0u);
    case FXR_AUDIO: {
        uint32_t band = in->audio ? in->audio[col[i]] : 0u, height = band * 5u >> 8; /* 0..4 rows lit from below */
        if (c->P->width == 1u) /* from the middle row both ways */
            lvl = (uint32_t)(row[i] > 2u ? row[i] - 2u : 2u - row[i]) * 2u < height ? 255u : 0u;
        else
            lvl = 4u - row[i] < height ? 255u : 0u;
        color_of(c, (uint8_t)(85u - (4u - row[i]) * 21u), false, i, rc);
        return (uint8_t)lvl;
    }
    case FXR_SCREEN:
        for (int k = 0; k < 3; k++)
            rc[k] = in->screen ? in->screen[k] : 0;
        return 255;
    case FXR_SPLASH: /* a splash is a wave too: a harder press runs faster and higher */
    case FXR_RIPPLE:
    case FXR_WAVE:
    case FXR_AUTO:
    case FXR_INTERF: {
        int sum = wave_sum[i];
        h = wave_hue[i];
        wave_neg = sum < 0; /* a trough: takes light away from the effect under it; alone, the second colour dimmer */
        lvl = (uint32_t)(sum < 0 ? -sum : sum) * wave_gain >> 8;
        if (c->mode == FXC_RAINBOW || (mixf & FXM_PRESSHUE && c->mode != FXC_SOLID && c->mode != FXC_GRADIENT))
            hue_rgb((uint8_t)(h + (wave_neg ? 128u : 0u)), rc);
        else
            for (int k = 0; k < 3; k++) /* crests in the layer's colour, troughs in the other one */
                rc[k] = c->L->c[(((mixf & FXM_C2) || c->mode == FXC_GRADIENT) ? 1 : 0) ^ wave_neg][k];
        return (uint8_t)(lvl > 255u ? 255u : lvl);
    }
    case FXR_CROSS:
    case FXR_COLUMN:
    case FXR_SPARKS:
        for (int e = 0; e < FX_EVENTS; e++) {
            if (!S->ev[e].used)
                continue;
            uint32_t age = S->atime - S->ev[e].t1;
            if (age >= life)
                continue;
            int j = S->ev[e].led, dx = 2 * (col[i] - col[j]), dy = 2 * (row[i] - row[j]);
            uint32_t fade = 255u - age * 255u / life, d8 = len2(dx, dy) << 8, v = 0;
            if (kind == FXR_COLUMN) { /* up the column from the key, ~0.3 s to the top row */
                int up = (int)row[j] - (int)row[i];
                v = col[i] == col[j] && up >= 0 && (uint32_t)up * 256u <= age * 96u / 22u ? 255u - (uint32_t)up * 30u : 0u;
            } else if (kind == FXR_SPARKS) { /* a fixed random third of the keys within 3 keys */
                uint8_t r = hash8(S->ev[e].t1 * 31u + (uint32_t)i);
                v = d8 <= (6u << 8) && r < 90u ? 140u + r : 0u;
            } else { /* the laser: the row and the column */
                uint32_t far = (uint32_t)(dx < 0 ? -dx : dx) + (uint32_t)(dy < 0 ? -dy : dy);
                v = (dx == 0 || dy == 0) && far * 10u < 255u ? 255u - far * 10u : 0u;
            }
            v = v * fade / 255u;
            if (v > lvl) {
                lvl = v;
                h = S->ev[e].hue;
            }
        }
        break;
    default: return 0;
    }
    if (c->mode == FXC_RAINBOW || (mixf & FXM_PRESSHUE && c->mode != FXC_SOLID && c->mode != FXC_GRADIENT))
        hue_rgb(h, rc);
    else
        for (int k = 0; k < 3; k++)
            rc[k] = c->L->c[(mixf & FXM_C2) || c->mode == FXC_GRADIENT ? 1 : 0][k];
    return (uint8_t)lvl;
}

static void apply(uint8_t o[3], const uint8_t rc[3], uint8_t lvl, int kind, int how)
{
    lvl = gamma8(lvl);
    for (int k = 0; k < 3; k++) {
        if (kind == FXR_DARK)
            o[k] = (uint8_t)(o[k] * (255u - lvl) / 255u);
        else if (how == FXM_ADD) {
            uint32_t v = o[k] + rc[k] * lvl / 255u;
            o[k] = (uint8_t)(v > 255u ? 255u : v);
        } else
            o[k] = mix8(o[k], rc[k], lvl);
    }
}

static uint32_t life_ms(uint32_t fade) { return 3200u / (1u + fade) + 150u; }

void fx_render(struct fx_state *S, const struct fx_look *L, const struct fx_in *in, uint8_t out[FX_LEDS][3])
{
    static const struct fx_prog dark = {0, 0, 0, 0, 0, 0, 0, FXM_ONLY};
    const struct fx_prog *P = fx_program(L->effect, in->user);
    bool off = !P; /* no effect: black, but the hint and the erased keys still show if asked for */
    if (off)
        P = &dark;
    struct ctx c = {P, L, in, S, L->cmode, L->palette, L->speed};
    uint8_t forced = P->mix >> 4;
    if (forced == 1)
        c.mode = FXC_RAINBOW;
    else if (forced == 15)
        c.mode = FXC_PICTURE;
    else if (forced >= 2) {
        c.mode = FXC_PALETTE;
        c.pal = (uint8_t)(forced - 2);
    }
    uint32_t dt = S->last ? in->now - S->last : 0u;
    if (dt > 200u)
        dt = 200u;
    S->last = in->now ? in->now : 1u;
    S->tacc += dt * P->rate * L->speed * 11u; /* Q8 phase: rate 16 at speed 96 = one cycle a second */
    uint16_t tph = (uint16_t)(S->tacc >> 8);
    S->ntime += dt * P->rate * L->speed * 11u / 64u; /* noise: 4 cells a cycle, as the phase */
    uint32_t tn = S->ntime >> 8;

    /* the press layers fade */
    uint32_t kind = P->react & 15u, fade = P->react >> 4, lkind = L->layer, lfade = L->layer_fade;
    if (kind == FXR_RIPPLE && (P->width & FXR_ADDUP))
        kind = FXR_INTERF;
    uint32_t q = dt * (L->speed < 8u ? 8u : L->speed) * 8u / 3u + S->afrac; /* the effect's clock, Q8 ms */
    uint32_t adt = q >> 8;
    S->atime += adt;
    S->afrac = (uint16_t)(q & 255u);
    uint32_t gf = kind == FXR_GLOW || kind == FXR_DARK ? fade : lfade, dec = adt * 22u * (1u + gf);
    for (int i = 0; i < FX_LEDS; i++)
        S->glow[i] = (uint16_t)(S->glow[i] > dec ? S->glow[i] - dec : 0u);
    uint32_t pdec = adt * 22u * (1u + (kind == FXR_PULSE ? fade : lfade));
    S->pulse = (uint16_t)(S->pulse > pdec ? S->pulse - pdec : 0u);
    for (int i = 0; i < FX_LEDS; i++) { /* the minute's heat cools in ~60 s, erased keys fade in ~1.2 s */
        S->recent[i] = (uint16_t)(S->recent[i] > dt ? S->recent[i] - dt : 0u);
        S->err[i] = (uint16_t)(S->err[i] > dt * 54u ? S->err[i] - dt * 54u : 0u);
    }
    if ((kind == FXR_AUTO || (kind == FXR_INTERF && (P->width & 15u))) && (int32_t)(S->atime - S->auto_next) >= 0) {
        S->rnd = S->rnd * 1103515245u + 12345u; /* Endless: bursts on their own; drops on water */
        fx_press(S, (int)((S->rnd >> 16) % FX_LEDS), in->now, (uint8_t)(S->rnd >> 8));
        S->auto_next = S->atime + 900u / (kind == FXR_AUTO ? 1u : P->width & 15u); /* 0.9 s of the effect's clock */
    }

    int opt = P->wave >> 4, wave = P->wave & 15, field = P->field & 31;
    bool back = (P->field & FXF_BACK) != 0;
    if (opt == FXO_REV && (L->option & 1u))
        back = !back;
    if (opt == FXO_AXIS4) {
        field = L->option & 2u ? FXF_Y : FXF_X;
        back = (L->option & 1u) != 0;
    }
    if (opt == FXO_PATH2 && (L->option & 1u))
        field = FXF_SPIRAL;
    uint8_t floor = (uint8_t)((P->hue >> 4) * 17u), hsrc = P->hue & 15u;
    bool base_on = (P->mix & 3u) != FXM_ONLY;

    bool kw = is_wave(kind), lw = lkind != kind && is_wave(lkind) && !off;
    S->hold = 0; /* no waves: every press on its own */
    if (kw || lw) {
        uint8_t top[FX_LEDS];
        uint32_t h = 65535u, peak = S->peak > S->peak / 640u * adt ? S->peak - S->peak / 640u * adt : 0u;
        for (int i = 0; i < FX_LEDS; i++) {
            top[i] = 0;
            wave_sum[i] = 0;
        }
        for (int n = 0; n < 2; n++) {
            uint32_t k = n ? lkind : kind;
            if (n ? !lw : !kw)
                continue;
            waves(S, k, life_ms(n ? lfade : fade), top, c.mode != FXC_SOLID && c.mode != FXC_GRADIENT);
            uint32_t w = train_len(k) * wave_div(k) / 128u; /* three quarters of a train, before it starts to die away */
            h = w < h ? w : h;
        }
        S->hold = (uint16_t)h;
        for (int i = 0; i < FX_LEDS; i++) {
            uint32_t v = (uint32_t)(wave_sum[i] < 0 ? -wave_sum[i] : wave_sum[i]);
            peak = v << 8 > peak ? v << 8 : peak;
        }
        S->peak = peak; /* up at once, down slowly: following every moment made square waves of the smooth ones */
        wave_gain = peak > WAVE_MAX << 8 ? 384u * WAVE_MAX / (peak >> 8) : 384u;
    }
    if (kw && lw) /* the effect's waves and the layer's are one field already */
        lkind = 0;

    for (int i = 0; i < FX_LEDS; i++) {
        uint8_t f = 0;
        uint16_t off = 0;
        switch (field) {
        case FXF_X: f = fx_x[i]; break;
        case FXF_Y: f = fx_y[i]; break;
        case FXF_DIAG: f = (uint8_t)((fx_x[i] + fx_y[i]) / 2u); break;
        case FXF_ANTI: f = (uint8_t)((fx_x[i] + 255u - fx_y[i]) / 2u); break;
        case FXF_RAD: f = fx_rad[i]; break;
        case FXF_ANG: f = fx_ang[i]; break;
        case FXF_HASH: f = fx_hash[i]; break;
        case FXF_PATH: f = fx_path[i]; break;
        case FXF_SPIRAL: f = fx_spiral[i]; break;
        case FXF_MIRX: {
            int m = fx_x[i] - 128;
            m = (m < 0 ? -m : m) * 2;
            f = (uint8_t)(m > 255 ? 255 : m);
            break;
        }
        case FXF_COLRAIN: f = fx_y[i]; off = (uint16_t)(hash8(col[i] + 101u) << 8); break;
        case FXF_ROWRAIN: f = fx_x[i]; off = (uint16_t)(hash8(row[i] + 211u) << 8); break;
        default: break;
        }
        uint16_t p;
        if (field == FXF_CURVE) { /* distance from a moving sine curve */
            int yc = 32 + (sin8((uint8_t)(fx_x[i] * P->scale / 16u + (tph >> 8))) * 3 >> 2);
            int d = fx_y[i] - yc;
            p = (uint16_t)((d < 0 ? -d : d) << 8);
            f = fx_x[i];
        } else {
            uint16_t sp = (uint16_t)(f * P->scale * 16u + off);
            p = (uint16_t)(back ? sp + tph : sp - tph);
        }
        uint32_t lvl = 255;
        uint32_t w16 = (uint32_t)(P->width ? P->width : 1u) << 8;
        uint32_t lead = (uint32_t)key_step[field] * P->scale * 16u; /* one key, in phase */
        uint16_t pe = back ? (uint16_t)(0u - p) : p; /* comets and trains: the head first whichever way they run */
        switch (wave) {
        case FXW_SAW: lvl = 255u - (p >> 8); break;
        case FXW_TRI: lvl = tri8((uint8_t)(p >> 8)); break;
        case FXW_SINE: lvl = sin8((uint8_t)(p >> 8)); break;
        case FXW_COMET: {
            uint32_t d = (uint16_t)(0u - pe); /* how far behind the head */
            if (d < w16)
                lvl = 255u - d * 255u / w16;
            else /* the keys the head comes to brighten over the last two keys of the way */
                lvl = lead && pe < 2u * lead ? 255u - pe * 255u / (2u * lead) : 0u;
            break;
        }
        case FXW_SQUARE: { /* a car: soft front and back, one key each */
            uint32_t q = pe, len = (uint32_t)P->width << 8, e = lead < len / 2u ? lead : len / 2u;
            lvl = q >= len ? 0u : !e ? 255u : q < e ? q * 255u / e : len - q < e ? (len - q) * 255u / e : 255u;
            break;
        }
        case FXW_SPARK: {
            uint32_t cyc = tph + ((uint32_t)fx_hash[i] << 8) * 3u;
            lvl = hash8((cyc >> 16) * 131u + (uint32_t)i) < P->width ? tri8((uint8_t)(cyc >> 8)) : 0u;
            break;
        }
        case FXW_PLASMA: {
            uint32_t t = tph >> 8, v = sin8((uint8_t)(fx_x[i] * 2u + t)) + sin8((uint8_t)(fx_y[i] * 3u + t * 3u / 2u)) +
                                       sin8((uint8_t)(fx_rad[i] * 2u - t / 2u));
            p = (uint16_t)(v * 85u);
            lvl = 64u + (p >> 8) * 3u / 4u; /* one colour: the plasma in brightness */
            break;
        }
        case FXW_NOISE: /* 4 noise cells a cycle (31.12: a new value every 256 of the phase flashed ~8 times a second),
                           on its own time that does not wrap with the phase (it did: a jump once a cycle) */
            lvl = noise8((uint32_t)f * P->scale / 4u + ((uint32_t)off >> 6) + (back ? tn : 0u - tn));
            p = (uint16_t)(lvl << 8);
            break;
        case FXW_AURORA: { /* curtains: bright ridges across that bend and drift slowly, green below going blue and
                              purple up their height, a soft glow between them */
            uint32_t y = fx_y[i];
            uint32_t warp = noise8((uint32_t)fx_x[i] * P->scale / 8u + tn / 4u);  /* where the curtains bend */
            uint32_t ridge = sin8((uint8_t)(fx_x[i] * P->scale / 16u + warp + (tn >> 3)));
            ridge = ridge * ridge >> 8; /* narrower bright bands */
            uint32_t hem = 170u + noise8((uint32_t)fx_x[i] * P->scale / 6u + 90000u + tn / 6u) / 3u; /* 170..255 */
            uint32_t fall = y <= hem ? 255u : 255u - (y - hem) * 3u;
            lvl = (75u + ridge * 180u / 255u) * fall / 255u;
            uint32_t pos = 75u + (255u - y) * 80u / 255u + noise8((uint32_t)fx_x[i] * 2u + 140000u + tn / 10u) / 4u - 32u;
            p = (uint16_t)((pos > 255u ? 255u : pos) >> 1 << 8); /* 0..127: the fold of moving colours runs once */
            break;
        }
        case FXW_INTERF: { /* waves that add up (31.12): bright where they arrive in step, dark along the lines where a
                              crest always meets a trough. Variants: two sources drifting about (partly off the keys),
                              three, a standing wave (two trains running opposite ways), beats (two close lengths) */
            int v = L->option & 3, s = 0, n = v == 1 ? 3 : 2;
            uint32_t t = tph >> 8, kx = (uint32_t)fx_x[i] * P->scale / 16u; /* scale: wavelengths across the keys */
            if (v == 2) /* at half the pace: the whole keyboard goes dark twice a cycle */
                s = (int)sin8((uint8_t)(kx - t / 2u)) + (int)sin8((uint8_t)(0u - kx - t / 2u)) - 256;
            else if (v == 3)
                s = (int)sin8((uint8_t)(kx - t)) + (int)sin8((uint8_t)(kx * 3u / 2u - t * 2u)) - 256;
            else
                for (int k = 0; k < n; k++) {
                    int sx = 240 + sin_q8(tn * 4u + (uint32_t)k * 21760u) / 128, /* 32 a key, ~2 keys a second */
                        sy = 64 + sin_q8(tn * 3u + (uint32_t)k * 35840u) * 3 / 1024;
                    uint32_t d = len2(col[i] * 32 - sx, row[i] * 32 - sy);
                    s += (int)sin8((uint8_t)(d * P->scale * 17u / 512u - t)) - 128;
                }
            lvl = (uint32_t)(s < 0 ? -s : s) * 2u / (uint32_t)n;
            if (lvl > 255u)
                lvl = 255u;
            p = (uint16_t)(((s < 0 ? 128u : 0u) + (tn >> 6)) << 8); /* crests one colour, troughs the opposite one */
            break;
        }
        case FXW_HEART: {
            uint32_t q = tph; /* lub ... dub ... pause */
            lvl = q < 0x1800u ? tri8((uint8_t)(q * 256u / 0x1800u)) :
                  (q >= 0x2800u && q < 0x4000u) ? tri8((uint8_t)((q - 0x2800u) * 256u / 0x1800u)) * 3u / 5u : 0u;
            break;
        }
        case FXW_FIRE: {
            int n = noise8(((uint32_t)fx_hash[i] << 12) + tn) - 128; /* ~5 noise cells a second, its own time */
            int v = f * 5 / 4 - 50 + n;
            lvl = (uint32_t)(v < 0 ? 0 : v > 255 ? 255 : v);
            break;
        }
        case FXW_BAND: {
            int16_t s = (int16_t)p;
            uint32_t a = (uint32_t)(s < 0 ? -s : s), w = (uint32_t)P->width << 7;
            lvl = a < w ? 255u - a * 255u / w : 0u;
            break;
        }
        default: break;
        }
        uint8_t h;
        switch (hsrc) {
        case FXH_FIELD: h = f; break;
        case FXH_TIME: h = (uint8_t)(tph >> 8); break;
        case FXH_HASH: /* each key its colour, drifting slowly on the noise time (on the phase it jumped once a cycle) */
            h = (uint8_t)(fx_hash[i] + (field == FXF_COLRAIN ? hash8(col[i]) : 0u) + (tn >> 6));
            break;
        case FXH_LEVEL: h = (uint8_t)lvl; break;
        case FXH_FIELDT: h = (uint8_t)(f - (tph >> 8)); break;
        case FXH_WPM: h = (uint8_t)(160u - in->wpm * 160u / 255u); break;
        default: h = (uint8_t)(p >> 8); break;
        }
        uint8_t *o = out[i], col_[3];
        static const uint8_t black[3] = {0, 0, 0};
        const uint8_t *bg = off ? black : L->c[2];
        if (base_on) {
            color_of(&c, h, hsrc != FXH_FIELD && hsrc != FXH_LEVEL, i, col_);
            uint8_t l = (uint8_t)(floor + lvl * (255u - floor) / 255u);
            if (hsrc == FXH_LEVEL && c.mode == FXC_PALETTE)
                l = (uint8_t)(lvl ? 255u : 0u); /* the palette already goes dark at the bottom */
            l = gamma8(l);
            for (int k = 0; k < 3; k++)
                o[k] = mix8(bg[k], col_[k], l);
        } else {
            o[0] = bg[0];
            o[1] = bg[1];
            o[2] = bg[2];
        }
        uint8_t rc[3];
        if (kind) { /* a trough darkens the effect under it; with nothing under it, it
                       shows in its colour at half the light: x0.71 before the gamma (x0.5 there was a quarter) */
            wave_neg = false;
            uint8_t lv = layer(&c, (int)kind, life_ms(fade), i, P->mix, rc);
            apply(o, rc, wave_neg && !base_on ? (uint8_t)(lv * 181u >> 8) : lv, wave_neg && base_on ? FXR_DARK : (int)kind,
                  (P->mix & 3u) == FXM_ADD ? FXM_ADD : FXM_TOP);
        }
        if (lkind && lkind != kind && !off) {
            wave_neg = false;
            uint8_t lv = layer(&c, (int)lkind, life_ms(lfade), i, FXM_PRESSHUE, rc);
            apply(o, rc, lv, wave_neg ? FXR_DARK : (int)lkind, FXM_TOP);
        }
        if ((L->over & FXV_HINT) && in->hint && in->hint[i] && in->hint_rgb)
            apply(o, in->hint_rgb, in->hint[i], FXR_GLOW, FXM_TOP);
        if ((L->over & FXV_ERRORS) && S->err[i]) {
            static const uint8_t red[3] = {255, 0, 0};
            apply(o, red, (uint8_t)(S->err[i] >> 8), FXR_GLOW, FXM_TOP);
        }
        uint32_t b = L->bright + 1u;
        o[0] = (uint8_t)(o[0] * b >> 8);
        o[1] = (uint8_t)(o[1] * b >> 8);
        o[2] = (uint8_t)(o[2] * b >> 8);
    }
}

#ifdef FX_WASM
/* WebAssembly: the keytrace app writes the look, the inputs and presses here and reads the colours back */
#define FX_SLOTS 64
static struct fx_state w_state[FX_SLOTS];
static struct fx_look w_look[FX_SLOTS];
static struct fx_prog w_user[FX_USERS];
static uint8_t w_out[FX_LEDS][3], w_depth[FX_LEDS], w_heat[FX_LEDS], w_pic[FX_LEDS][3], w_audio[16], w_screen[3],
    w_hint[FX_LEDS], w_hint_rgb[3] = {0, 140, 255}, w_wpm;
#define EXPORT(name) __attribute__((export_name(#name)))
EXPORT(fx_wasm_init) void fx_wasm_init(void) { fx_init(); }
EXPORT(fx_wasm_look) struct fx_look *fx_wasm_look(int slot) { return &w_look[slot % FX_SLOTS]; }
EXPORT(fx_wasm_user) struct fx_prog *fx_wasm_user(void) { return w_user; }
EXPORT(fx_wasm_out) uint8_t *fx_wasm_out(void) { return &w_out[0][0]; }
EXPORT(fx_wasm_depth) uint8_t *fx_wasm_depth(void) { return w_depth; }
EXPORT(fx_wasm_heat) uint8_t *fx_wasm_heat(void) { return w_heat; }
EXPORT(fx_wasm_picture) uint8_t *fx_wasm_picture(void) { return &w_pic[0][0]; }
EXPORT(fx_wasm_audio) uint8_t *fx_wasm_audio(void) { return w_audio; }
EXPORT(fx_wasm_screen) uint8_t *fx_wasm_screen(void) { return w_screen; }
EXPORT(fx_wasm_hint) uint8_t *fx_wasm_hint(void) { return w_hint; }          /* per LED 0..255 */
EXPORT(fx_wasm_hint_rgb) uint8_t *fx_wasm_hint_rgb(void) { return w_hint_rgb; }
EXPORT(fx_wasm_set_wpm) void fx_wasm_set_wpm(int wpm) { w_wpm = (uint8_t)(wpm < 0 ? 0 : wpm > 255 ? 255 : wpm); }
EXPORT(fx_wasm_erased) void fx_wasm_erased(int slot, int led) { fx_erased(&w_state[slot % FX_SLOTS], led); }
EXPORT(fx_wasm_press) void fx_wasm_press(int slot, int led, uint32_t now, int str)
{
    fx_press(&w_state[slot % FX_SLOTS], led, now, (uint8_t)str);
}
EXPORT(fx_wasm_render) void fx_wasm_render(int slot, uint32_t now)
{
    struct fx_in in = {now, w_depth, w_heat, (const uint8_t(*)[3])w_pic, w_user, w_audio, w_screen, w_hint, w_hint_rgb,
                       w_wpm};
    fx_render(&w_state[slot % FX_SLOTS], &w_look[slot % FX_SLOTS], &in, w_out);
}
EXPORT(fx_wasm_next) int fx_wasm_next(int effect, int dir) { return fx_next(effect, dir); }
EXPORT(fx_wasm_led_x) const uint8_t *fx_wasm_led_x(void) { return led_x; }
EXPORT(fx_wasm_led_y) const uint8_t *fx_wasm_led_y(void) { return led_y; }
EXPORT(fx_wasm_ledmap) const uint8_t *fx_wasm_ledmap(void) { return &ledmap_fun68[0][0]; }
#endif
