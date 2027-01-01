/* Our own settings in flash: one 2 KB page at 0x0803F000, right below the guard log.
 * Neither the vendor bootloader (erases 0x08005000-0x08027FFF only) nor the stock firmware (0x08028000,
 * 0x08032000-0x08037000) touches it, so settings survive reflashing and a round trip to stock.
 *
 * Layout: struct settings as is, then a CRC-32 of everything before it. `size` is the struct size at the time
 * of writing: a later version appends fields, reads older pages and fills the missing tail with defaults.
 * After the CRC comes a journal of the last wireless channel, one word per switch (see settings_save_radio_mode):
 * channel switches are frequent, so they are appended into erased words and the page is erased only when the
 * journal is full (~490 switches) or the names change. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "actuation.h"
#include "adv.h"
#include "fx.h"

#define SETTINGS_PAGE    0x0803F000u
#define SETTINGS_MAGIC   0x53383646u /* "F68S" */
#define SETTINGS_VERSION 9u /* 1: names only (80 bytes); 2: + radio_mode, sleep_after_s (84); 3: + keycfg (492) */

#define BT_CHANNELS    3
#define BT_NAME_BYTES  20 /* UTF-8 bytes; the 0x94 frame has room for 31, a BLE advertising packet for ~20 */

struct settings {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    char bt_name[BT_CHANNELS][BT_NAME_BYTES + 4]; /* NUL-terminated UTF-8; "" = default "FUN68 BTn" */
    uint8_t radio_mode;                           /* last wireless channel: 0..2 Bluetooth, 5 dongle (v2) */
    uint8_t game;                                 /* game mode bits (game.h); was reserved and zero = off */
    uint16_t sleep_after_s;                       /* idle seconds on battery before sleep; 0 = default 300 (v2:
                                                     was reserved and zero, so old pages read as the default) */
    struct key_cfg keycfg[68];                    /* v3: per-key actuation and role, all zero = defaults */
    uint16_t scale_preload_cg;                    /* v4: spring preload from `weigh cal`, centigram-force; 0 = the
                                                     Akko figure, 25 gf */
    uint16_t reserved2;
    /* v5 (zero = default, so older pages read as the defaults) */
    uint8_t game_first;                           /* game keys: first press, 20 um units (0 = 1.0 mm) */
    uint8_t game_rt;                              /* game keys: rapid trigger step, 20 um units (0 = 0.20 mm) */
    uint8_t rt_dz;                                /* rapid trigger bottom dead zone, 20 um units (0 = 0.40 mm) */
    uint8_t reserved3;
    struct { uint8_t depth, code; } dks[68];      /* deeper than depth (20 um units, 0 = off): send code instead
                                                     (a modifier code E0..E7 is sent together with the key) */
    /* v6: profiles, advanced keys, remap, our own calibration (zero = default) */
    uint8_t profile;                              /* active profile 0..3 (profiles.c keeps the others in flash) */
    uint8_t locks;                                /* LOCK_*: Fn+L lights off, Fn+LGui Win lock (all profiles) */
    uint8_t frow;                                 /* Fn + the number row: 0 F1..F12, 1 the media row (per profile) */
    uint8_t reserved4;
    struct adv_key adv[68];                       /* advanced key: Mod-Tap, Toggle, DKS with 4 points (adv.h) */
    uint8_t remap[68];                            /* HID code instead of the printed one, 0 = as printed */
    uint8_t fnmap[68];                            /* with Fn held: HID code, 0 = built in (F-keys, our Fn+ keys) */
    uint16_t span_cal[68];                        /* full press as a fraction of rest, Q16, from `cal apply`;
                                                     0 = the stock factory calibration */
    /* v7: lighting (fx.h, light.c); `light` is per profile (profiles.c), the user's effects are shared */
    struct fx_look light;
    struct fx_prog user_fx[FX_USERS];
    /* v8: what each key does on the main and the Fn layer (actions.h): 0 = as configured, 1 = nothing, 2.. = a
     * built-in function; per profile (profiles.c). Older pages end before it: all zero, the stock layout */
    uint8_t act[2][68];
    /* v9: text.h (zero = off / default), for all profiles */
    uint8_t cheats;                               /* CHEAT_* */
    uint8_t layout_how;                           /* LAYOUT_*: how a Russian letter reaches the computer */
    uint8_t layout_key;                           /* SWITCH_*: the computer's own layout switch */
    uint8_t tachyon;                              /* how sure to be: 0 = 80 %, 1 = 70 %, 2 = 50 % */
    uint8_t clip_act, dqd_act;                    /* 20 um units: 0 = 0.5 mm, 3.0 mm */
    uint8_t layout_wait, reserved5[1];
};

#define LOCK_LIGHTS_OFF 0x01u
#define LOCK_WIN        0x02u
#define LOCK_NO_SERIAL  0x04u /* `usb serial off`: no console port on USB */
#define LOCK_MAC        0x08u /* Mac mode (Fn+O held 3 s, as the stock): Option and Command swapped with Win and Alt */

extern struct settings settings;

uint32_t crc32(const uint8_t *p, uint32_t n); /* of every page kept in flash: settings, profiles, statistics */
void settings_load(void);                 /* from flash, defaults if the page is empty or damaged */
int settings_save(void);                  /* erase + program the page; 0 = ok, <0 = flash error / verify failed */
bool settings_name_valid(const char *s);  /* 1..BT_NAME_BYTES bytes of printable, well-formed UTF-8 */
const char *settings_bt_name(int ch, char buf[BT_NAME_BYTES + 4]); /* current name, default filled in */
int settings_save_radio_mode(uint8_t mode); /* one journal word; erases only when the journal is full */
