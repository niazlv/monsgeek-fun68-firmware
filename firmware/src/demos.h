/* Backlight demos built on the analog key layer (docs/08-demos.md). Each reads only analog.h values and draws a frame:
 *   depth    every key glows by how deep it is (green -> yellow -> red), full brightness past its actuation point;
 *            typing works as usual
 *   magnet   the 68 Hall sensors as a magnetometer: a magnet over the keyboard paints its field, red = like a pressed
 *            key's magnet, blue = the opposite pole; keys do not type (a magnet would press them)
 *   scales   keys are springs (Akko Glare: 25 gf preload, ~7.5 gf/mm): the weight of what lies on the keycaps, digits
 *            on the number row (hundreds red, tens green, units blue); keys do not type
 *   snake    snake on the LED grid; arrows or WASD steer, the deeper you press the faster it goes; keys do not type
 *   predict  while typing, the 4 likeliest next keys light up (brightness = probability); the keyboard also guesses
 *            the layout from the letter statistics: orange = Russian, blue = English (predict.c); typing works
 *   heat     typing heat map since `stats reset` (typing.c): brightness = how often a key was pressed, colour = how
 *            often it went to the bottom (green: never .. red: always); Fn+K again: errors (keys erased by
 *            Backspace, red = often); typing works
 *   host     the app (app/) paints the keys (`light ...`): the typing trainer lights the next key; typing works
 *   soft     light-touch training (Fn+L): a key goes green past the point where it types, red at the bottom, and
 *            after the release keeps that colour for 0.4 s: stop before red; typing works
 * Fn+D / Fn+M / Fn+W / Fn+S / Fn+P / Fn+K switch a demo on or off, Esc leaves the ones that take the keys. Console: `demo`. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum demo { DEMO_OFF, DEMO_DEPTH, DEMO_MAGNET, DEMO_SCALES, DEMO_SNAKE, DEMO_PREDICT, DEMO_HEAT, DEMO_HOST, DEMO_SOFT,
            DEMO_COUNT };

#define SPRING_PRELOAD_MGF 25000u /* force at the very top of the travel, milligram-force (Akko; `weigh cal` refits) */
#define SPRING_K_MGF_PER_MM 7500u /* (40 - 25) gf over 2.0 mm */
#define SCALES_MIN_UM       180u  /* a key counts as moved from 0.18 mm (rest noise ~0.1 mm at the top of the curve) */

void demo_set(int d);
void demo_toggle(int which);                       /* a demo on / off (heat: map, errors, off) */
int demo_get(void);
const char *demo_name(int d);
bool demo_takes_keys(void);                        /* magnet, scales, snake: keys do not type */
bool demo_key(int group, int pos, bool down, bool fn); /* key hook; true = consumed */
void demo_render(uint32_t now);                    /* draws the frame (leds_set), every ~16 ms */

/* scales. A preloaded spring does not move at all under less than the preload: a key the object touches with less
 * than ~25 g is invisible. Keys that did not move but sit between moved ones (in a row or a column) are taken as
 * touched and carrying half the preload, +- half: the estimate and its range */
struct weight {
    uint32_t min_mg, est_mg, max_mg; /* moved keys only / + half the preload per hidden key / + the whole preload */
    int moved, hidden;
};
void demo_weigh(struct weight *w);
bool demo_moved(int k);                            /* past SCALES_MIN_UM */
bool demo_hidden(int k);                           /* touched, as far as the footprint tells, but not moved */
uint32_t demo_preload_mg(void);
int demo_weigh_cal(uint32_t grams);                /* add the known weight now on the keys, refit the preload: 0 = saved */
int demo_weigh_cal_count(void);                    /* placements in the fit (RAM) */
void demo_weigh_cal_reset(void);
int demo_weigh_set_preload(uint32_t mg);           /* 0 = back to the Akko figure; 0 = saved */
int32_t demo_field_permille(int k);                /* magnet: reading vs rest, per mille, + = like a pressed key */
extern uint16_t demo_magnet_fs;                    /* magnet: per mille for full colour (default 40) */
uint32_t demo_snake_score(void);
void demo_light(int k, uint8_t r, uint8_t g, uint8_t b); /* host overlay; k < 0 = all keys; switches to DEMO_HOST */
void demo_light_clear(void);
