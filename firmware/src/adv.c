#include "adv.h"
#include "cold.h"
#include "macro.h"
#include <string.h>
#include "analog.h"
#include "settings.h"
#include "keyboard.h"

#define DKS_D1_DEFAULT 50u   /* 1.0 mm in 20 um units */
#define DKS_D2_DEFAULT 165u  /* 3.3 mm */
#define DKS_HYST_UM 200u
#define MT_MS_DEFAULT 200u

static int8_t list[AKEYS]; /* keys with an advanced role */
static int nlist;
int adv_count, adv_live;
static uint8_t phase[AKEYS];   /* DKS: 0 above d1, 1 between, 2 at the bottom, 3 coming up */
static uint8_t mt_state[AKEYS]; /* Mod-Tap: 0 idle, 1 pending, 2 hold */
static uint32_t mt_t0[AKEYS];
static bool latched[AKEYS];    /* Toggle */

/* taps: one code goes out in one report and is taken back in the next; one at a time */
#define TAPS 8
static uint8_t taps[TAPS];
static int ntaps;
static uint8_t tap_state; /* 0: the head is to be sent, 1: sent, the next report takes it back */

static void relive(void) /* after any change of state */
{
    int n = ntaps;
    for (int i = 0; i < nlist; i++) {
        int k = list[i];
        n += phase[k] || mt_state[k] || latched[k];
    }
    adv_live = n;
}

static void tap(uint8_t code)
{
    if (code && ntaps < TAPS)
        taps[ntaps++] = code;
}

COLD void adv_reset(void)
{
    nlist = 0;
    for (int k = 0; k < AKEYS; k++) {
        phase[k] = mt_state[k] = 0;
        latched[k] = false;
        if (settings.adv[k].type != ADV_NONE)
            list[nlist++] = (int8_t)k;
    }
    adv_count = nlist;
    adv_live = 0;
    ntaps = 0;
    tap_state = 0;
}

static void dks_point(const struct adv_key *a, int point) /* 1..4 */
{
    uint8_t bit = (uint8_t)(1u << (2 * (point - 1)));
    for (int j = 0; j < 4; j++)
        if (a->code[j] && (a->mask[j] & bit))
            tap(a->code[j]);
}

void adv_key(int k, uint32_t now)
{
    const struct adv_key *a = &settings.adv[k];
    uint8_t ph = phase[k], mt = mt_state[k];
    if (a->type == ADV_DKS) {
        uint32_t um = akey_v_um[k];
        uint32_t d1 = (a->a ? a->a : DKS_D1_DEFAULT) * KEY_UNIT_UM, d2 = (a->b ? a->b : DKS_D2_DEFAULT) * KEY_UNIT_UM;
        switch (ph) {
        case 0:
            if (um >= d1) {
                dks_point(a, 1);
                phase[k] = 1;
            }
            break;
        case 1:
        case 3:
            if (um >= d2) {
                dks_point(a, 2);
                phase[k] = 2;
            } else if (um + DKS_HYST_UM < d1) {
                dks_point(a, 4);
                phase[k] = 0;
            }
            break;
        default:
            if (um + DKS_HYST_UM < d2) {
                dks_point(a, 3);
                phase[k] = 3;
            }
            break;
        }
    } else if (a->type == ADV_MODTAP && mt == 1 && now - mt_t0[k] >= (a->ms10 ? a->ms10 * 10u : MT_MS_DEFAULT)) {
        mt_state[k] = 2; /* held long enough: the hold code */
    }
    if (phase[k] != ph || mt_state[k] != mt)
        relive();
}

void adv_scan(uint32_t now)
{
    for (int i = 0; i < nlist; i++) {
        int k = list[i];
        if (phase[k] || mt_state[k] == 1)
            adv_key(k, now);
    }
}

void adv_press(int k, bool down, uint32_t now)
{
    const struct adv_key *a = &settings.adv[k];
    if (a->type == ADV_MODTAP) {
        if (down) {
            mt_state[k] = 1;
            mt_t0[k] = now;
        } else {
            if (mt_state[k] == 1)
                tap(a->a); /* released before the hold time: a tap */
            mt_state[k] = 0;
        }
    } else if (a->type == ADV_TOGGLE && down) {
        latched[k] = !latched[k];
    } else if (a->type == ADV_MACRO) {
        macro_press(a->a, a->b, down);
    }
    relive();
}

void adv_other_press(void)
{
    for (int i = 0; i < nlist; i++)
        if (mt_state[list[i]] == 1)
            mt_state[list[i]] = 2; /* another key while it is down: it was meant as a modifier */
    relive();
}

static int add(uint8_t code, uint8_t *mod, uint8_t *keys, int n, int max)
{
    if (code >= 0xE0 && code <= 0xE7) {
        *mod |= (uint8_t)(1u << (code - 0xE0));
        return n;
    }
    if (!code)
        return n;
    for (int i = 0; i < n; i++)
        if (keys[i] == code)
            return n;
    if (n < max)
        keys[n++] = code;
    return n;
}

int adv_codes(uint8_t *mod, uint8_t *keys, int n, int max)
{
    static const uint8_t held_bit[4] = {0, 1u << 1, 1u << 3, 1u << 5};
    for (int i = 0; i < nlist; i++) {
        int k = list[i];
        const struct adv_key *a = &settings.adv[k];
        if (a->type == ADV_DKS) {
            uint8_t bit = held_bit[phase[k] & 3u];
            for (int j = 0; j < 4 && bit; j++)
                if (a->code[j] && (a->mask[j] & bit))
                    n = add(a->code[j], mod, keys, n, max);
        } else if (a->type == ADV_MODTAP && mt_state[k] == 2) {
            n = add(a->b, mod, keys, n, max);
        } else if (a->type == ADV_TOGGLE && latched[k]) {
            uint8_t c = a->a ? a->a : keymap_code(k);
            n = add(c, mod, keys, n, max);
        }
    }
    if (ntaps && tap_state == 0)
        n = add(taps[0], mod, keys, n, max);
    return n;
}

void adv_sent(void)
{
    if (!ntaps)
        return;
    if (tap_state == 0) {
        tap_state = 1; /* pressed: the next report takes it back */
    } else {
        memmove(taps, taps + 1, (size_t)(ntaps - 1));
        ntaps--;
        tap_state = 0;
        relive();
    }
}
