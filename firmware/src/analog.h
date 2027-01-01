/* Analog key layer: the one place a key's position comes from. Everything above it (digital press with its own
 * actuation point, rapid trigger, gamepad axes, MIDI velocity, LED depth gauge, scales) reads these values and never
 * the ADC, so calibration and linearisation can change here without touching the users.
 *
 * Pipeline per key and scan (docs/07-analog.md):
 *   raw      ADC counts as read (falls when the key goes down)
 *   delta    rest * scale - raw: counts of travel, + = pressed, common-mode supply shift already removed
 *   frac     delta / span, 0..65535 = 0..100 % of the calibrated travel (span = rest - full press), not linearised
 *   lin      frac through the travel curve (65 points): the stock's own curve for Akko Glare, a fraction of the depth
 *   um       lin * AKEY_TRAVEL_UM: depth from the top in micrometres
 *   speed    um per ms, smoothed, + = going down
 * Calibration (span) per key, best first: learned on this keyboard (deepest press seen), the stock's factory
 * calibration (0x08032000 rest / 0x08032800 full press, its 21 x 6 table: row = our channel, column = group + 1),
 * or a default. Spans are kept as a fraction of the rest level, which a supply change does not move. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "sensors.h"

#define AKEYS          68
#define AKEY_TRAVEL_UM 3600 /* full depth of the stock's Glare curve (0x08019FEA, 720 x 0.005 mm); Akko: 25 gf at the top, 40 +- 5 gf at 2.0 mm */
#define AKEY_CURVE_N   65   /* travel curve points: depth at frac = i / 64 */
#define AKEY_Q16       65536u

enum akey_cal_src { AKEY_CAL_DEFAULT, AKEY_CAL_STOCK, AKEY_CAL_LEARNED, AKEY_CAL_USER };

void analog_init(void);  /* key index tables and the stock calibration; after the rest levels are known */
/* every scan, from keyboard.c: frame, rest levels, common-mode scale (Q12), DWT time */
void analog_update(const uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS],
                   const int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], int32_t scale_q12, uint32_t cycles);

/* key index 0..67 <-> sensor slot and name */
int akey_from_slot(int group, int pos);   /* -1: empty slot */
int akey_from_name(const char *name);     /* "W", "Space", "LShift" ...; -1 if none */
const char *akey_name(int k);

/* values of the last scan: arrays for the per-scan loops (read-only outside analog.c), getters for everyone else */
extern int32_t akey_v_raw[AKEYS], akey_v_delta[AKEYS], akey_v_speed[AKEYS];
extern uint32_t akey_v_frac[AKEYS], akey_v_lin[AKEYS], akey_v_um[AKEYS], akey_v_peak[AKEYS];
extern uint8_t akey_tab_g[AKEYS], akey_tab_c[AKEYS];
extern int32_t akey_v_rest[AKEYS];                                   /* rest level now (x common-mode scale) */
static inline int32_t akey_raw(int k) { return akey_v_raw[k]; }
static inline int32_t akey_delta(int k) { return akey_v_delta[k]; }   /* + = pressed */
static inline uint32_t akey_frac(int k) { return akey_v_frac[k]; }    /* Q16, clamped to 0..65535 */
static inline uint32_t akey_lin(int k) { return akey_v_lin[k]; }      /* Q16 */
static inline uint32_t akey_um(int k) { return akey_v_um[k]; }        /* 0..AKEY_TRAVEL_UM */
static inline int32_t akey_speed(int k) { return akey_v_speed[k]; }   /* um/ms */
static inline uint32_t akey_peak_um(int k) { return akey_v_peak[k]; } /* deepest point of the current press */
static inline int akey_group(int k) { return akey_tab_g[k]; }
static inline int akey_pos(int k) { return akey_tab_c[k]; }


/* calibration */
uint32_t akey_span_q16(int k);          /* full press as a fraction of the rest level, Q16 (stock: 0.35..0.42) */
enum akey_cal_src akey_cal_source(int k);
int analog_stock_cal_keys(void);         /* how many keys got their span from the stock page */
void analog_learn(bool on);              /* learn spans from the deepest presses (bottom-out) */
/* calibration wizard: `cal start`, press every key to the bottom, `cal apply` (saved in settings.span_cal) */
void analog_cal_start(bool on);
bool analog_cal_running(void);
uint32_t analog_cal_seen_q16(int k);     /* deepest press since start, as a fraction of rest (Q16); 0 = not yet */
int analog_cal_apply(void);              /* keys with a sane deepest press take it as their span; returns how many */
void analog_cal_clear(void);             /* back to the stock factory calibration */
/* at boot, after analog_init: rest levels of keys held down at power-up replaced from the stock factory pattern */
int analog_fix_rest(int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS]);
int analog_rest_fixed(void);             /* how many keys were held down at boot */
/* per 1 ms tick from keyboard.c: a free key reading above its rest raises it (up to the stock pattern) */
void analog_track_rest(int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], const uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS],
                       int32_t scale_q12);
int analog_rest_healed(void);
/* per 1 ms tick too: the free keys follow their rest level, each its own (bounded by the stock pattern) */
void analog_retake_rest(int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS], const uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS],
                        int32_t scale_q12);
void analog_rest_step(void);             /* the supply or the scan pacing has changed: take every rest anew, once */
void analog_rest_hold(void);             /* the rest stands still for 5 s: somebody measures small differences from it */
int analog_rest_steps(void);             /* supply steps since power-up */
extern uint16_t analog_curve[AKEY_CURVE_N]; /* frac 0, 1/64 .. 64/64 -> fraction of the depth, Q16; stock Glare curve */
void analog_curve_changed(void);         /* call after writing analog_curve (identity is skipped per scan) */
