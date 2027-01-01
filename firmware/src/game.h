/* Gaming set (docs/09-game.md): game mode = rapid trigger on W A S D, Space and the arrows + SOCD on the opposite
 * pairs (A/D, W/S, Left/Right, Up/Down); Fn+G or the console `game`. Plus the measurements for the article: how soon
 * a key lets go after the finger turns up and how little travel a re-press needs (normal vs rapid trigger), the best
 * tap rate, and the latency inside the keyboard from the sensor sample to the host taking the USB report. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "actuation.h"
#include "analog.h"

#define GAME_ON           1u /* settings.game bits */
#define GAME_SOCD_NEUTRAL 2u /* both of a pair held: neither (instead of the last one) */
#define GAME_SOCD_OFF     4u
#define GAME_SOCD_DEEP    8u /* both held: the deeper one ("Rappy Snappy" / snap click) */
#define GAME_RT_UNITS     10u /* rapid trigger of the game keys: 0.20 mm down and up (20 um units) */

void game_init(void);
bool game_on(void);
void game_set(uint8_t bits);                 /* saves to flash */
void game_refresh(void);                     /* after settings.game_first / game_rt / keycfg changed */
extern uint8_t game_rapid[AKEYS];            /* 1: the game mode makes this key rapid trigger now */
const struct key_cfg *game_cfg(int k);       /* the game key config, for actuation_cfg() */
int game_socd_pairs(const int8_t (**pairs)[2]); /* the SOCD pairs as analog key indices */

/* from keyboard.c: every full-path scan, on press, on release (returns the deepest point of that press) */
void game_track(int k, uint32_t um, uint32_t now);
void game_on_press(int k, uint32_t um, uint32_t now, bool rapid);
uint32_t game_on_release(int k, uint32_t um, uint32_t now, bool rapid);
uint32_t game_press_point(int k);             /* where the last press of k triggered, um */
void game_reset_stats(void);
void game_print(void);

/* latency inside the keyboard: sensor sample of the key -> decision -> report queued -> host took it */
void lat_press(uint32_t sample_t, uint32_t decide_t);
void lat_queued(uint32_t t, bool usb);
void lat_sent(uint32_t t);
void lat_print(void);
