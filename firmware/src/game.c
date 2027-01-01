#include "game.h"
#include <string.h>
#include "cdc_io.h"
#include "cold.h"
#include "fw.h"
#include "settings.h"
#include "words.h"

uint8_t game_rapid[AKEYS];
static struct key_cfg rt_cfg = {KEY_MODE_RAPID, RT_FIRST_UM / KEY_UNIT_UM, GAME_RT_UNITS, GAME_RT_UNITS,
                                 KEY_ROLE_HID, 0}; /* first press 1.0 mm, then 0.20 mm down / up; settings override */
static const char game_names[] = "A\0D\0W\0S\0Left\0Right\0Up\0Down\0Space\0"; /* the first 8: the SOCD pairs */
static int8_t pairs[4][2];
static bool in_set[AKEYS];

COLD static void refresh(void)
{
    rt_cfg.act = settings.game_first ? settings.game_first : RT_FIRST_UM / KEY_UNIT_UM;
    rt_cfg.rt_down = rt_cfg.rt_up = settings.game_rt ? settings.game_rt : GAME_RT_UNITS;
    for (int k = 0; k < AKEYS; k++) {
        const struct key_cfg *c = &settings.keycfg[k];
        game_rapid[k] = game_on() && in_set[k] && c->mode == KEY_MODE_NORMAL && !c->act && c->role == KEY_ROLE_HID;
    }
}

COLD void game_init(void)
{
    memset(in_set, 0, sizeof in_set);
    for (unsigned i = 0; i < 9; i++) {
        int k = akey_from_name(word_at(game_names, (int)i));
        if (k >= 0)
            in_set[k] = true;
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 2; j++)
            pairs[i][j] = (int8_t)akey_from_name(word_at(game_names, 2 * i + j));
    refresh();
}

bool game_on(void)
{
    return settings.game & GAME_ON;
}

COLD void game_set(uint8_t bits)
{
    settings.game = bits;
    refresh();
    settings_save();
}

COLD void game_refresh(void)
{
    refresh();
}

const struct key_cfg *game_cfg(int k)
{
    return game_rapid[k] ? &rt_cfg : &settings.keycfg[k];
}

int game_socd_pairs(const int8_t (**p)[2])
{
    *p = (const int8_t (*)[2])pairs;
    return 4;
}

/* ---- release / re-press measurements ---- */
static uint16_t mx[AKEYS], mn[AKEYS], press_pt[AKEYS];
static uint32_t mx_t[AKEYS], mn_t[AKEYS];
static bool mn_valid[AKEYS];

#define RING 64
struct ring {
    uint16_t v[RING];
    uint8_t n, i;
};
static void push(struct ring *r, uint32_t v)
{
    r->v[r->i] = (uint16_t)(v > 65535u ? 65535u : v);
    r->i = (uint8_t)((r->i + 1u) % RING);
    if (r->n < RING)
        r->n++;
}
COLD static uint32_t median(const struct ring *r)
{
    uint16_t s[RING];
    int n = r->n;
    memcpy(s, r->v, sizeof s);
    for (int i = 1; i < n; i++) {
        uint16_t x = s[i];
        int j = i - 1;
        while (j >= 0 && s[j] > x) {
            s[j + 1] = s[j];
            j--;
        }
        s[j + 1] = x;
    }
    return n ? s[n / 2] : 0;
}

/* [0] normal, [1] rapid trigger */
static struct ring rel_us[2], rel_um[2], rep_us[2], rep_um[2];
static uint32_t presses[2], best_rate[2];
static int spam_k = -1;
static uint32_t spam_t[16];
static uint8_t spam_n, spam_i;

static uint32_t us(uint32_t cycles)
{
    return cycles / fw_cpu_mhz;
}

/* the deepest point since the press and the LAST time the key was there (within 30 um), so a key held at the bottom
 * counts from when the finger started up, not from when it first got down (first version: "65.5 ms", the ring's
 * ceiling, for every release); the same for the shallowest point since the release */
void game_track(int k, uint32_t um, uint32_t now)
{
    if (um > mx[k])
        mx[k] = (uint16_t)um;
    if (um + 30u >= mx[k])
        mx_t[k] = now;
    if (mn_valid[k]) {
        if (um < mn[k])
            mn[k] = (uint16_t)um;
        if (um <= mn[k] + 30u)
            mn_t[k] = now;
    }
}

void game_on_press(int k, uint32_t um, uint32_t now, bool rapid)
{
    int m = rapid;
    presses[m]++;
    press_pt[k] = (uint16_t)um;
    /* a re-press without going back to the top: from the shallowest point since the release */
    if (mn_valid[k] && mn[k] >= 300u) {
        push(&rep_us[m], us(now - mn_t[k]));
        push(&rep_um[m], um - mn[k]);
    }
    mn_valid[k] = false;
    mx[k] = (uint16_t)um;
    mx_t[k] = now;
    /* tap rate: presses of the same key within the last second */
    if (k != spam_k) {
        spam_k = k;
        spam_n = spam_i = 0;
    }
    spam_t[spam_i] = now;
    spam_i = (uint8_t)((spam_i + 1u) % 16u);
    if (spam_n < 16)
        spam_n++;
    uint32_t in_1s = 0;
    for (int i = 0; i < spam_n; i++)
        if (us(now - spam_t[i]) < 1000000u)
            in_1s++;
    if (in_1s > best_rate[m])
        best_rate[m] = in_1s;
}

uint32_t game_on_release(int k, uint32_t um, uint32_t now, bool rapid)
{
    int m = rapid;
    uint32_t peak = mx[k];
    /* how soon after the finger turned up the key let go, and how far it had to come up */
    push(&rel_us[m], us(now - mx_t[k]));
    push(&rel_um[m], peak > um ? peak - um : 0);
    mn[k] = (uint16_t)um;
    mn_t[k] = now;
    mn_valid[k] = true;
    mx[k] = 0;
    return peak;
}

uint32_t game_press_point(int k)
{
    return press_pt[k];
}

COLD void game_reset_stats(void)
{
    memset(rel_us, 0, sizeof rel_us);
    memset(rel_um, 0, sizeof rel_um);
    memset(rep_us, 0, sizeof rep_us);
    memset(rep_um, 0, sizeof rep_um);
    memset(presses, 0, sizeof presses);
    memset(best_rate, 0, sizeof best_rate);
}

COLD void game_print(void)
{
    for (int m = 0; m < 2; m++) {
        cdc_fmt("%s: presses %u, best %u taps/s on one key\r\n  release after the finger turned up: %.1u ms, %.2u mm "
                "up (median of %u)\r\n  re-press without going back to the top: %.1u ms, %.2u mm down (median of "
                "%u)\r\n", m ? "rapid trigger" : "normal keys", presses[m], best_rate[m], median(&rel_us[m]) / 100u,
                median(&rel_um[m]) / 10u, rel_us[m].n, median(&rep_us[m]) / 100u, median(&rep_um[m]) / 10u,
                rep_us[m].n);
        cdc_flush();
    }
}

/* ---- latency ---- */
static struct ring l_dec, l_queue, l_host, l_total;
static uint32_t l_sample, l_decide, l_queued_t, l_n, l_mhz, l_dropped;
static uint8_t l_state; /* 0 idle, 1 decided, 2 queued */

void lat_press(uint32_t sample_t, uint32_t decide_t)
{
    if (l_state)
        return; /* one press at a time */
    l_sample = sample_t;
    l_decide = decide_t;
    l_mhz = fw_cpu_mhz; /* the cycle counter runs at the core clock: a switch in between makes the sample meaningless */
    l_state = 1;
}

void lat_queued(uint32_t t, bool usb)
{
    if (l_state != 1)
        return;
    l_queued_t = t;
    l_state = 2;
    if (!usb)
        lat_sent(t); /* radio: handed to the PAN1080, its air time is not ours to see */
}

void lat_sent(uint32_t t)
{
    if (l_state != 2)
        return;
    if (fw_cpu_mhz != l_mhz) {
        l_dropped++;
        l_state = 0;
        return;
    }
    push(&l_dec, us(l_decide - l_sample));
    push(&l_queue, us(l_queued_t - l_decide));
    push(&l_host, us(t - l_queued_t));
    push(&l_total, us(t - l_sample));
    l_n++;
    l_state = 0;
}

COLD void lat_print(void)
{
    uint16_t lo = 65535, hi = 0;
    for (int i = 0; i < l_total.n; i++) {
        lo = l_total.v[i] < lo ? l_total.v[i] : lo;
        hi = l_total.v[i] > hi ? l_total.v[i] : hi;
    }
    cdc_fmt("latency, median of the last %u presses (%u measured, %u dropped across a clock change): sensor sample -> "
            "decision %u us, -> report queued %u us, -> host took it %u us; total %u us (%u us..%u us), plus up to "
            "one sensor frame (~57 us) for when the key crossed the point between two samples\r\n", l_total.n, l_n,
            l_dropped, median(&l_dec), median(&l_queue), median(&l_host), median(&l_total), l_total.n ? lo : 0, hi);
}
