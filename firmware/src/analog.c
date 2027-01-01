#include "analog.h"
#include "travel_curve.h"
#include <string.h>
#include "fw.h"
#include "keyboard.h"
#include "keymap_fun68.h"
#include "cold.h"
#include "demos.h"
#include "settings.h"

#define STOCK_REST  0x08032000u /* 126 half-words, its table[row = channel][column = group + 1], ends with 01 55 AA */
#define STOCK_PRESS 0x08032800u
#define DEFAULT_SPAN_Q16 25166u /* 0.384 of rest: the median of the stock calibration on this keyboard */

uint16_t analog_curve[AKEY_CURVE_N];

static int8_t slot_key[SENSOR_GROUPS][SENSOR_CHANNELS];
uint8_t akey_tab_g[AKEYS], akey_tab_c[AKEYS];
#define key_g akey_tab_g
#define key_c akey_tab_c
static bool curve_identity = true;
static uint32_t span_q16[AKEYS];
static uint8_t cal_src[AKEYS];
static int stock_keys;
static bool learning;
static bool cal_on;             /* the wizard: track the deepest press of every key */
static uint16_t cal_seen[AKEYS]; /* its fraction of rest, Q16 */

int32_t akey_v_raw[AKEYS], akey_v_delta[AKEYS], akey_v_speed[AKEYS];
uint32_t akey_v_frac[AKEYS], akey_v_lin[AKEYS], akey_v_um[AKEYS], akey_v_peak[AKEYS];
#define v_raw akey_v_raw
#define v_delta akey_v_delta
#define v_speed akey_v_speed
#define v_frac akey_v_frac
#define v_lin akey_v_lin
#define v_um akey_v_um
#define v_peak akey_v_peak

COLD static bool stock_page_valid(uint32_t page)
{
    const volatile uint8_t *b = (const volatile uint8_t *)page;
    return b[0x7FD] == 0x01 && b[0x7FE] == 0x55 && b[0x7FF] == 0xAA;
}

COLD void analog_init(void)
{
    int k = 0;
    memset(slot_key, -1, sizeof slot_key);
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            if (keyname_fun68(g, c)[0] && k < AKEYS) {
                slot_key[g][c] = (int8_t)k;
                key_g[k] = (uint8_t)g;
                key_c[k] = (uint8_t)c;
                k++;
            }
    for (int i = 0; i < AKEY_CURVE_N; i++)
        analog_curve[i] = travel_curve_glare[i]; /* the stock's own curve for these switches (tools/gen_curve.py) */
    curve_identity = false;

    bool stock = stock_page_valid(STOCK_REST) && stock_page_valid(STOCK_PRESS);
    const volatile uint16_t *sr = (const volatile uint16_t *)STOCK_REST;
    const volatile int16_t *sp = (const volatile int16_t *)STOCK_PRESS;
    stock_keys = 0;
    for (k = 0; k < AKEYS; k++) {
        span_q16[k] = DEFAULT_SPAN_Q16;
        cal_src[k] = AKEY_CAL_DEFAULT;
        if (!stock)
            continue;
        int idx = key_c[k] * 6 + key_g[k] + 1;
        int32_t r = sr[idx], p = sp[idx];
        /* sane factory values only: rest 1500..4000, a press that dropped 20..60 % of it */
        if (r < 1500 || r > 4000 || p <= 0 || p >= r)
            continue;
        uint32_t q = ((uint32_t)(r - p) << 16) / (uint32_t)r;
        if (q < 13107u || q > 39321u)
            continue;
        span_q16[k] = q;
        cal_src[k] = AKEY_CAL_STOCK;
        stock_keys++;
    }
    for (k = 0; k < AKEYS; k++) /* our own wizard's, if done: it measured this very keyboard */
        if (settings.span_cal[k] >= 13107u && settings.span_cal[k] <= 39321u) {
            span_q16[k] = settings.span_cal[k];
            cal_src[k] = AKEY_CAL_USER;
        }
}

/* A key held down at power-up (a finger, a mug left on the keyboard) would take its pressed level as rest: it reads
 * 0 mm under the load and types only past a deeper point once free. The stock's factory rest levels give the pattern:
 * ours = 0.936 x stock with every one of the 68 keys within 0.49 % of that (backups/2026-12-30-stockcal.txt). So a key
 * more than 1 % under the median ratio was pressed at boot; its rest becomes stock x median. */
static uint8_t rest_fixed_n, rest_healed_n;
static uint16_t rest_steps_n;
static int32_t stock_rest[AKEYS], stock_m; /* factory rest per key and the median ours/stock (Q12), from boot */
static bool mul_dirty = true;

COLD int analog_fix_rest(int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS])
{
    rest_fixed_n = 0;
    if (!stock_page_valid(STOCK_REST))
        return 0;
    const volatile uint16_t *sr = (const volatile uint16_t *)STOCK_REST;
    int32_t ratio[AKEYS], sorted[AKEYS];
    int n = 0;
    for (int k = 0; k < AKEYS; k++) {
        int32_t s = sr[key_c[k] * 6 + key_g[k] + 1], o = rest[key_g[k]][key_c[k]];
        ratio[k] = s >= 1500 && s <= 4000 && o > 0 ? (o << 12) / s : 0; /* Q12 */
        if (ratio[k])
            sorted[n++] = ratio[k];
    }
    if (n < AKEYS / 2)
        return 0;
    int32_t m = keyboard_median(sorted, n);
    stock_m = m;
    for (int k = 0; k < AKEYS; k++)
        stock_rest[k] = ratio[k] ? sr[key_c[k] * 6 + key_g[k] + 1] : 0;
    for (int k = 0; k < AKEYS; k++)
        if (ratio[k] && ratio[k] * 100 < m * 99) {
            rest[key_g[k]][key_c[k]] = (sr[key_c[k] * 6 + key_g[k] + 1] * m) >> 12;
            rest_fixed_n++;
        }
    mul_dirty = true;
    return rest_fixed_n;
}

int analog_rest_fixed(void)
{
    return rest_fixed_n;
}

/* Below the 1 % the boot check can tell, a key held lightly at power-up keeps a rest a little under its true one. Once
 * free it reads above that rest, which a key cannot do by moving. So: a key reading > 0.5 % above its rest, steady
 * within 0.5 % for 1.5 s, takes the reading as its rest, but never above its stock pattern + 0.5 %: an outside magnet
 * of the other pole (it raises readings too) cannot push a rest past where the factory says it belongs. Per 1 ms tick. */
void analog_track_rest(int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], const uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS],
                       int32_t scale_q12)
{
    static uint16_t lo[AKEYS], hi[AKEYS], ticks[AKEYS];
    if (!stock_m || scale_q12 <= 0)
        return;
    for (int k = 0; k < AKEYS; k++) {
        if (!stock_rest[k])
            continue;
        int g = key_g[k], c = key_c[k];
        int32_t raw = frame[g][c], rn = (rest[g][c] * scale_q12) >> 12;
        int32_t own = (raw << 12) / scale_q12;                        /* the reading without the supply shift */
        bool above = raw > rn + rn / 200, under_cap = (own << 12) / stock_rest[k] <= stock_m + stock_m / 200;
        if (!above || !under_cap) {
            ticks[k] = 0;
            continue;
        }
        if (!ticks[k] || raw < lo[k])
            lo[k] = (uint16_t)raw;
        if (!ticks[k] || raw > hi[k])
            hi[k] = (uint16_t)raw;
        if (hi[k] - lo[k] > rn / 200) { /* not steady: start again */
            ticks[k] = 0;
            continue;
        }
        if (++ticks[k] >= 1500u) {
            rest[g][c] = (((int32_t)lo[k] + hi[k]) << 11) / scale_q12;
            ticks[k] = 0;
            rest_healed_n++;
            mul_dirty = true;
        }
    }
}

int analog_rest_healed(void)
{
    return rest_healed_n;
}

/* The supply shift goes into the common-mode scale, one for all keys, but it is not quite the same for all. With the
 * cable in after a start on battery (x1.11) a dozen free keys read 0.05..0.13 mm deep; and on battery the five groups
 * (the rows) settle 0.7 % apart once the scan pauses between frames, so the two bottom rows sat at 0.05..0.08 mm. The
 * depth light showed both in dim red (01.01). So every key keeps taking its rest: the mean of 64 readings over 512 ticks,
 * if that is within 1 % of its factory pattern and no reading further than 2 % (the noise does not get there). Off the
 * last rest by more than 0.4 % (~0.1 mm, where a touch begins to show) it is a finger lying on the key and not taken,
 * except once after a supply step: the scale moved by 2 %, or analog_rest_step() told us of one.
 * The supply shift here is the median against the pattern too, never against the last rest levels: a rounding error that
 * adds up would walk them all away. Per 1 ms tick, working in every 8th. */
#define RETAKE_EVERY 8u
#define RETAKE_N     64
static bool rest_step = true; /* the rest from power-up was read before the power profile was set */
static uint32_t rest_hold_until;

void analog_rest_step(void)
{
    rest_step = true;
}

void analog_rest_hold(void)
{
    rest_hold_until = fw_millis() + 5000u;
}

void analog_retake_rest(int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], const uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS],
                        int32_t scale_q12)
{
    static int32_t taken_at = 4096; /* the scale at the last step */
    static int32_t sum[AKEYS];      /* of the distances from the pattern */
    static uint8_t n[AKEYS], stepped[AKEYS];
    static uint32_t phase;
    if (!stock_m || scale_q12 <= 0)
        return;
    int32_t moved = scale_q12 - taken_at;
    if (rest_step || (moved < 0 ? -moved : moved) * 50 > taken_at) {
        rest_step = false;
        taken_at = scale_q12;
        rest_steps_n++;
        memset(stepped, 1, sizeof stepped);
        memset(n, 0, sizeof n);
    }
    if (++phase % RETAKE_EVERY)
        return;
    if (cal_on || demo_get() == DEMO_MAGNET || demo_get() == DEMO_SCALES || (int32_t)(rest_hold_until - fw_millis()) > 0) {
        memset(n, 0, sizeof n); /* the scales and the magnetometer measure from a rest that stands still */
        return;
    }
    int32_t r[AKEYS];
    int rn = 0;
    for (int k = 0; k < AKEYS; k++)
        if (stock_rest[k])
            r[rn++] = ((int32_t)frame[key_g[k]][key_c[k]] << 14) / stock_rest[k];
    uint32_t now_m = (uint32_t)keyboard_median(r, rn); /* stock_m as it is on this supply, Q14 */
    if (!now_m)
        return;
    for (int k = 0; k < AKEYS; k++) {
        if (!stock_rest[k])
            continue; /* no pattern for this key: its rest stays */
        int32_t *at = &rest[key_g[k]][key_c[k]];
        int32_t own = (int32_t)(((uint32_t)frame[key_g[k]][key_c[k]] * (uint32_t)stock_m << 6) / now_m); /* as at boot, x16 */
        int32_t want = (stock_rest[k] * stock_m) >> 8, off = own - want;                                 /* x16 */
        if ((off < 0 ? -off : off) * 50 > want) {
            n[k] = 0;
            continue;
        }
        sum[k] = (n[k] ? sum[k] : 0) + off;
        if (++n[k] < RETAKE_N)
            continue;
        n[k] = 0;
        int32_t mean = sum[k] / RETAKE_N, take = (want + mean + 8) >> 4, d = take - *at;
        if ((mean < 0 ? -mean : mean) * 100 > want || (!stepped[k] && (d < 0 ? -d : d) * 250 > *at))
            continue;
        stepped[k] = 0;
        if (d) {
            *at = take;
            mul_dirty = true;
        }
    }
}

int analog_rest_steps(void)
{
    return rest_steps_n;
}

int akey_from_slot(int g, int c)
{
    return g >= 0 && g < SENSOR_GROUPS && c >= 0 && c < SENSOR_CHANNELS ? slot_key[g][c] : -1;
}

COLD int akey_from_name(const char *name)
{
    for (int k = 0; k < AKEYS; k++) {
        const char *n = keyname_fun68(key_g[k], key_c[k]);
        int i = 0;
        while (n[i] && name[i] && (n[i] | 0x20) == (name[i] | 0x20)) /* case-insensitive for letters */
            i++;
        if (!n[i] && !name[i])
            return k;
    }
    return -1;
}

const char *akey_name(int k) { return keyname_fun68(key_g[k], key_c[k]); }

static uint32_t curve_lookup(uint32_t frac) /* 64 segments of 1024 */
{
    uint32_t i = frac >> 10, f = frac & 0x3FFu;
    if (i >= AKEY_CURVE_N - 1)
        return analog_curve[AKEY_CURVE_N - 1];
    return analog_curve[i] + (((uint32_t)(analog_curve[i + 1] - analog_curve[i]) * f) >> 10);
}

/* Per scan this is one multiply per key: the divisors depend only on the rest level, the common-mode scale and the
 * calibration, and the scale changes once per 1 ms tick. So per tick (or after a calibration change): rest_now =
 * rest * scale and mul = 2^38 / (rest_now * span), in 32-bit steps; per scan: frac = delta * mul >> 6 (Q16).
 * Divisions per key per scan (even 32-bit ones, three of them) held performance mode at 4-6k scans/s instead of 11k.
 * Speed is the depth change over one tick (um/ms), smoothed. */
int32_t akey_v_rest[AKEYS]; /* rest level now: rest x common-mode scale */
#define rest_now akey_v_rest
static uint32_t mul[AKEYS];
static int32_t mul_scale;
static uint32_t um_tick[AKEYS], tick_ms;

static void recompute(const int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], int32_t scale_q12)
{
    for (int k = 0; k < AKEYS; k++) {
        int32_t r = (rest[key_g[k]][key_c[k]] * scale_q12) >> 12; /* < 2^25 */
        rest_now[k] = r;
        if (r <= 0) {
            mul[k] = 0;
            continue;
        }
        uint32_t inv = (1u << 30) / (uint32_t)r;      /* 2^30 / rest: ~380k at rest 2800 */
        mul[k] = (inv << 8) / span_q16[k];            /* 2^38 / (rest * span): ~3900 at rest 2800, span 0.384 */
    }
    mul_scale = scale_q12;
    mul_dirty = false;
}

static void cal_track(void)
{
    for (int k = 0; k < AKEYS; k++) {
        int32_t d = v_delta[k];
        if (d > 0 && rest_now[k] > 0) {
            uint32_t q = ((uint32_t)d << 16) / (uint32_t)rest_now[k];
            if (q > cal_seen[k] && q < 65535u)
                cal_seen[k] = (uint16_t)q;
        }
    }
}

void analog_update(const uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS],
                   const int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], int32_t scale_q12, uint32_t cycles)
{
    (void)cycles;
    if (mul_dirty || scale_q12 != mul_scale)
        recompute(rest, scale_q12);
    uint32_t now = fw_millis();
    bool tick = now != tick_ms;
    tick_ms = now;
    for (int k = 0; k < AKEYS; k++) {
        int32_t raw = frame[key_g[k]][key_c[k]];
        int32_t delta = rest_now[k] - raw;
        v_raw[k] = raw;
        v_delta[k] = delta;
        uint32_t frac = 0;
        if (delta > 0) {
            uint32_t f = ((uint32_t)delta * mul[k]) >> 6; /* delta < 4096, mul < 2^19 */
            if (f > 65535u) {
                if (learning && f < 98304u) {             /* deeper than calibrated (< 1.5x): learn the bottom */
                    span_q16[k] = (uint32_t)(((uint64_t)span_q16[k] * f) >> 16);
                    cal_src[k] = AKEY_CAL_LEARNED;
                    mul_dirty = true;
                }
                f = 65535u;
            }
            frac = f;
        }
        uint32_t lin = curve_identity ? frac : curve_lookup(frac);
        uint32_t um = (lin * AKEY_TRAVEL_UM + 32768u) >> 16; /* rounded: the full depth is 3600, not 3599 */
        if (tick) { /* um per 1 ms tick, smoothed: new = old + (sample - old) / 4 */
            int32_t sample = (int32_t)um - (int32_t)um_tick[k];
            v_speed[k] += (sample - v_speed[k]) / 4;
            um_tick[k] = um;
        }
        v_frac[k] = frac;
        v_lin[k] = lin;
        v_um[k] = um;
        if (um > v_peak[k])
            v_peak[k] = um;
        if (um < 200u) /* 0.2 mm: at the top of the curve the rest noise alone is ~0.1 mm */
            v_peak[k] = 0;
    }
    if (cal_on) /* the wizard only, apart from the loop above: one division per key */
        cal_track();
}

void analog_curve_changed(void)
{
    curve_identity = true;
    for (int i = 0; i < AKEY_CURVE_N; i++)
        if (analog_curve[i] != (i == AKEY_CURVE_N - 1 ? 65535u : (uint32_t)i * 1024u))
            curve_identity = false;
}
uint32_t akey_span_q16(int k) { return span_q16[k]; }
enum akey_cal_src akey_cal_source(int k) { return (enum akey_cal_src)cal_src[k]; }
int analog_stock_cal_keys(void) { return stock_keys; }
void analog_learn(bool on) { learning = on; }

COLD void analog_cal_start(bool on)
{
    if (on)
        memset(cal_seen, 0, sizeof cal_seen);
    cal_on = on;
}

bool analog_cal_running(void) { return cal_on; }
uint32_t analog_cal_seen_q16(int k) { return cal_seen[k]; }

COLD int analog_cal_apply(void)
{
    int n = 0;
    for (int k = 0; k < AKEYS; k++)
        if (cal_seen[k] >= 13107u && cal_seen[k] <= 39321u && /* a press that dropped 20..60 % of rest */
            cal_seen[k] * 100u >= span_q16[k] * 85u) {        /* and near the bottom: a half press is no calibration */
            settings.span_cal[k] = cal_seen[k];
            span_q16[k] = cal_seen[k];
            cal_src[k] = AKEY_CAL_USER;
            n++;
        }
    cal_on = false;
    mul_dirty = true;
    return n;
}

COLD void analog_cal_clear(void)
{
    memset(settings.span_cal, 0, sizeof settings.span_cal);
    analog_init(); /* the stock factory calibration again */
    mul_dirty = true;
}
