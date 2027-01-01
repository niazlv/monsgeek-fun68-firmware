/* Advanced keys (docs/15-advanced-keys.md), per key in settings.adv:
 *   Mod-Tap  tapped (released within `ms`, nothing else pressed meanwhile): sends `tap`; held: sends `hold`
 *   Toggle   each press flips it: `code` (0 = the key itself) stays down until the next press
 *   DKS      four points on the travel: 1 = down past d1, 2 = down past d2 (bottom), 3 = up from d2, 4 = up past d1;
 *            up to four codes, each with a mask: bit 0 tap at point 1, bit 1 held 1->2, bit 2 tap at 2,
 *            bit 3 held 2->3, bit 4 tap at 3, bit 5 held 3->4, bit 6 tap at 4. A key that never reaches d2 goes 1 -> 4.
 * The key's own code is not sent while it has an advanced role. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { ADV_NONE = 0, ADV_MODTAP = 1, ADV_TOGGLE = 2, ADV_DKS = 3, ADV_MACRO = 4 }; /* macro: a = which, b = how (macro.h) */

struct adv_key {
    uint8_t type;
    uint8_t a, b;          /* Mod-Tap: tap, hold codes; Toggle: a = code; DKS: d1, d2 in 20 um units (0 = 1.0 / 3.3) */
    uint8_t ms10;          /* Mod-Tap: hold time, 10 ms units (0 = 200 ms) */
    uint8_t code[4];       /* DKS codes (0 = unused) */
    uint8_t mask[4];       /* DKS masks */
};

extern int adv_count;                                     /* keys with an advanced role: 0 = skip it all */
extern int adv_live;                                      /* keys not at rest + taps: 0 = nothing to send */
void adv_reset(void);                                     /* forget states (profile switch, settings change) */
void adv_key(int k, uint32_t now_ms);                     /* a key on the full scan path (moved): DKS, timer */
void adv_scan(uint32_t now_ms);                           /* while adv_live: every key not at rest */
void adv_press(int k, bool down, uint32_t now_ms);        /* the key's own press / release (Mod-Tap, Toggle) */
void adv_other_press(void);                               /* another key went down (Mod-Tap: hold now) */
int adv_codes(uint8_t *mod, uint8_t *keys, int n, int max); /* add what advanced keys send now; returns n */
void adv_sent(void);                                      /* the report went out: taps are released next time */
