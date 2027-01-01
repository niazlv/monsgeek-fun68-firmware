/* Lighting effects: one small engine, effects are data (docs/17-lighting.md).
 *
 * An effect is an 8-byte program: which coordinate drives it (a field: across, down, round the centre, along the
 * LED chain, random per key...), how a phase turns into brightness (a wave: sine, comet with a tail, sparkle...),
 * where the colour comes from, and a layer that reacts to key presses (glow, ripple, laser, depth of the key).
 * The 24 MonsGeek effects and ours are rows of a table of such programs; the user's own effects are 4 more
 * programs in the settings. The same file is built for the keyboard, for the Mac (tools/fx_preview.c, tests)
 * and to WebAssembly for the keytrace preview (tools/build_fx_wasm.sh), so the preview is the keyboard.
 * No hardware, no floats (the FPU is off: -mfloat-abi=soft), no division in the per-key loop where avoidable. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FX_LEDS 68

enum { /* fields: the coordinate a program runs along, 0..255 across the keyboard */
    FXF_FLAT, FXF_X, FXF_Y, FXF_DIAG, FXF_ANTI, FXF_RAD, FXF_ANG, FXF_HASH, FXF_PATH, FXF_SPIRAL,
    FXF_MIRX,    /* distance from the middle column */
    FXF_COLRAIN, /* down each column, every column at its own offset */
    FXF_ROWRAIN, /* along each row, every row at its own offset */
    FXF_CURVE,   /* distance from a sine curve that moves */
    FXF_COUNT
};
#define FXF_BACK 0x80u /* in prog.field: time runs the other way */

enum { /* waves: phase -> brightness */
    FXW_CONST, FXW_SAW, FXW_TRI, FXW_SINE, FXW_COMET, FXW_SQUARE, FXW_SPARK, FXW_PLASMA, FXW_NOISE, FXW_HEART,
    FXW_FIRE, FXW_BAND,
    FXW_AURORA, /* curtains: soft bands across, a wavy lower hem, the colour drifting both ways */
    FXW_INTERF, /* waves that add up: point sources drifting, a standing wave, beats (option FXO_WAVES) */
    FXW_COUNT
};
enum { FXO_NONE, FXO_REV, FXO_AXIS4, FXO_PATH2, FXO_WAVES }; /* what the option does: prog.wave >> 4 */

enum { /* where a rainbow / gradient / palette takes its position from: prog.hue & 15 */
    FXH_PHASE, FXH_FIELD, FXH_TIME, FXH_HASH, FXH_LEVEL, FXH_FIELDT,
    FXH_WPM, /* typing speed: blue slow .. red fast */
    FXH_COUNT
};

enum { /* the key-press layer: prog.react & 15 (and look.layer) */
    FXR_NONE, FXR_GLOW, FXR_DARK, FXR_RIPPLE, FXR_CROSS, FXR_SPLASH, FXR_DEPTH,
    FXR_HEAT,   /* typing counts; with prog.width 1: the last minute only */
    FXR_AUTO, FXR_AUDIO, FXR_SCREEN, FXR_PULSE,
    FXR_FORCE,  /* the pressed key in the colour of how hard: blue soft .. red hard */
    FXR_COLUMN, /* a fountain up the pressed key's column */
    FXR_SPARKS, /* sparks around the pressed key */
    FXR_WAVE,   /* one wide wave over the whole keyboard */
    FXR_INTERF, /* every press sends waves that add up with the others. A program's react has 4 bits, all taken: there
                   it is FXR_RIPPLE with prog.width | FXR_ADDUP (width & 15: drops a beat on their own); look.layer
                   is a whole byte and takes 16 as it is */
    FXR_COUNT
};
#define FXR_ADDUP 0x80u
#define FXV_HINT   0x01u /* look.over: the likeliest next keys (the predictor) over any effect */
#define FXV_ERRORS 0x02u /* look.over: the key you just erased flashes red */
#define FXV_RAW    0x04u /* look.over: no white balance (leds.c): mixed colours brighter, their hue off to cyan / green */
#define FXV_ALL    0x07u

enum { FXM_ADD, FXM_TOP, FXM_ONLY }; /* prog.mix & 3: the layer on the base, over it, or alone */
#define FXM_C2      0x04u /* the layer in the second colour */
#define FXM_PRESSHUE 0x08u /* rainbow: every press its own colour */
/* prog.mix >> 4: colour the program insists on: 0 the user's, 1 rainbow, 2.. palette (n - 2) */

enum { FXC_SOLID, FXC_RAINBOW, FXC_GRADIENT, FXC_PICTURE, FXC_PALETTE, FXC_COUNT };
enum { FXP_FIRE, FXP_OCEAN, FXP_MATRIX, FXP_SUNSET, FXP_FOREST, FXP_ICE, FXP_LAVA, FXP_NEON, FXP_HEAT, FXP_AURORA,
       FXP_COUNT };

struct fx_prog {
    uint8_t field; /* FXF_*, | FXF_BACK */
    uint8_t wave;  /* FXW_* | FXO_* << 4 */
    uint8_t scale; /* cycles across the keyboard, in 1/16 */
    uint8_t rate;  /* cycles a second at the middle speed, in 1/16 */
    uint8_t width; /* pulse / tail length, sparkle density: of 256 */
    uint8_t hue;   /* FXH_* | floor << 4 (dim base where the wave is dark: 0..15 x 17) */
    uint8_t react; /* FXR_* | fade << 4 (0 slow .. 15 fast) */
    uint8_t mix;   /* FXM_* | FXM_C2 | FXM_PRESSHUE | forced colour << 4 */
};

struct fx_look { /* what the user picked; in the settings, so per profile (20 bytes) */
    uint8_t effect;  /* 0 off, 1..24 the MonsGeek effects (the app's numbers), 32.. ours, 64..67 the user's */
    uint8_t speed;   /* 0..255, 96 = as designed */
    uint8_t bright;  /* 0..255 */
    uint8_t option;  /* direction / variant: the app's "Animation Mode" */
    uint8_t cmode;   /* FXC_* */
    uint8_t palette; /* FXP_* for FXC_PALETTE */
    uint8_t layer;   /* our press layer on top of any effect: FXR_*, 0 = none */
    uint8_t layer_fade;
    uint8_t c[3][3]; /* c1 main, c2 second, c3 background */
    uint8_t over;    /* FXV_*: layers over any effect */
    uint8_t pad[2];
};

struct fx_in {
    uint32_t now;                 /* ms */
    const uint8_t *depth;         /* per LED, 0..255 of the travel; NULL = none */
    const uint8_t *heat;          /* per LED, 0..255; NULL = none */
    const uint8_t (*picture)[3];  /* per LED colours for FXC_PICTURE; NULL = black */
    const struct fx_prog *user;   /* the 4 programs of effects 64..67 */
    const uint8_t *audio;         /* 16 bands 0..255; NULL = silence */
    const uint8_t *screen;        /* RGB; NULL = black */
    const uint8_t *hint;          /* per LED 0..255: how likely the next key (FXV_HINT); NULL = none */
    const uint8_t *hint_rgb;      /* its colour (the keyboard: blue English, orange Russian) */
    uint8_t wpm;                  /* typing speed 0..255 (FXH_WPM) */
};

#define FX_OURS  32
#define FX_USER  64
#define FX_USERS 4
#define FX_EVENTS 48 /* press waves on their way at once; a key pressed again while its wave still starts only makes that
                        wave longer, so this is keys, not presses. 8 presses were too few (01.01.2027): the ninth took
                        the place of a wave half way, 224 of 255 in one frame */

struct fx_state { /* what an effect remembers between frames; one per preview in the app, one on the keyboard */
    uint32_t last, tacc, auto_next, rnd;
    uint32_t ntime; /* noise time, Q8 of the noise coordinate: never wraps within an effect's cycle (31.12: it did, and
                       every column of "aurora" jumped once a cycle) */
    uint32_t atime; /* the effect's own clock, ms at the middle speed: presses, waves and fades run on it, so the speed
                       slows all of them alike (31.12: on real time a slow wave died before it got anywhere) */
    uint16_t afrac; /* its Q8 remainder */
    uint16_t glow[FX_LEDS];   /* press layer per key, Q8, fades */
    uint8_t glow_h[FX_LEDS];  /* its colour (rainbow: every press its own) */
    uint16_t recent[FX_LEDS]; /* presses of the last minute or so, Q8 (FXR_HEAT, width 1) */
    uint16_t err[FX_LEDS];    /* erased keys, fading (FXV_ERRORS) */
    uint8_t glow_s[FX_LEDS];  /* how hard the last press was (FXR_FORCE) */
    uint16_t pulse;
    uint8_t hue;
    uint32_t peak;            /* the strongest sum of waves lately, Q8: what the light is scaled to */
    uint16_t hold;            /* a press this soon after the last one of the same key goes on with its wave, ms */
    struct { uint32_t t0, t1; uint8_t led, str, hue, used; } ev[FX_EVENTS]; /* the first press and the last one */
};

void fx_init(void);
void fx_press(struct fx_state *S, int led, uint32_t now, uint8_t strength); /* a key went down */
void fx_erased(struct fx_state *S, int led);                                 /* Backspace took this key back */
void fx_render(struct fx_state *S, const struct fx_look *L, const struct fx_in *in, uint8_t out[FX_LEDS][3]);
const struct fx_prog *fx_program(int effect, const struct fx_prog *user); /* NULL: off or no such effect */
int fx_next(int effect, int dir); /* the next effect that exists, wrapping (Fn+\) */
void fx_defaults(struct fx_look *L);
