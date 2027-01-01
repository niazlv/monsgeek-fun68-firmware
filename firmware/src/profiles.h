/* Four profiles (docs/15-advanced-keys.md): everything per key - actuation, rapid trigger, roles, DKS, advanced keys,
 * remap, the Fn layer - and the game mode. The active one is the working set in `settings`; each profile also has its
 * own 2 KB flash page at 0x0803A000 + n * 0x800 (free: the stock keeps nothing above 0x08037FFF), written whenever the
 * settings are saved. Switching stores the current one and loads the other. Fn+Z/X/C/V or `profile N`. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PROFILES 4
#define PROFILE_NAME_BYTES 23

#include "settings.h"
struct profile_page { /* one profile as stored in its page */
    uint32_t magic;
    uint16_t version, size;
    char name[PROFILE_NAME_BYTES + 1];
    struct key_cfg keycfg[68];
    struct { uint8_t depth, code; } dks[68];
    struct adv_key adv[68];
    uint8_t remap[68], fnmap[68];
    uint8_t game, game_first, game_rt, rt_dz;
    struct fx_look light; /* v7: older pages end before it and get the default lighting */
    uint8_t act[2][68];   /* v8: functions on keys (actions.h); older pages: none, the stock layout */
    uint8_t os;           /* v9: 1 Windows, 2 Mac (LOCK_MAC); 0 / older pages: whatever is on now */
    uint8_t frow;         /* v9: Fn + the number row, 1 F1..F12, 2 the media row; 0 / older: media on a Mac */
    uint8_t pad[2];
};

void profiles_init(void);                      /* after settings_load: the active page is created if missing */
int profile_switch(int n);                     /* 0..3; saves */
int profile_reset(int n);                      /* that profile back to defaults */
int profile_drop(int n);                       /* an inactive profile back to an empty slot (tools/sim_test.py) */
int profile_copy(int from, int to);
int profile_set_name(int n, const char *utf8);
bool profile_used(int n);                      /* has a page */
const char *profile_name(int n, char buf[PROFILE_NAME_BYTES + 1]);
void profiles_sync(void);
const struct profile_page *profile_peek(int n);  /* the page as stored, 0 = none */                      /* settings were saved: write the active profile's page */
