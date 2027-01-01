/* What a key does on each layer (docs/15-advanced-keys.md, «Таблица действий»).
 *
 * settings.act[layer][key] overrides the built-in behaviour: 0 = none (the key as configured: its code, remap,
 * advanced role; on the Fn layer its fnmap code or macro, else the built-in Fn+ function of its label),
 * ACT_OFF = nothing at all, ACT_BT1.. = a built-in function, which can sit on any key of either layer.
 * The defaults are the stock's Fn+ keys by label (keyboard_label), so moved keycaps take them along.
 * Two things are always kept: one Fn key (keyboard.c) and each connection function (Bluetooth 1-3, 2.4 GHz, USB) at
 * least once - remove the last and it comes back on its home key (actions_keep_connections). Safe mode (Fn held at
 * power-up) runs everything as the factory default without touching what is saved. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum {
    ACT_NONE = 0, ACT_OFF,
    ACT_BT1, ACT_BT2, ACT_BT3, ACT_DONGLE, ACT_USB,
    ACT_PROFILE1, ACT_PROFILE2, ACT_PROFILE3, ACT_PROFILE4,
    ACT_BATTERY, ACT_BATTERY_HOLD, ACT_GAME, ACT_TUNE, ACT_MACRO_REC, ACT_LIGHT_MENU, ACT_WINLOCK, ACT_OS,
    ACT_LIGHTS, ACT_EFFECT_NEXT, ACT_EFFECT_PREV, ACT_BRIGHT_UP, ACT_BRIGHT_DOWN, ACT_SPEED_DOWN, ACT_SPEED_UP,
    ACT_COLOR, ACT_VARIANT, ACT_REACT_PREV, ACT_REACT_NEXT,
    ACT_DEPTH, ACT_MAGNET, ACT_SCALES, ACT_SNAKE, ACT_PREDICT, ACT_HEAT, ACT_SOFT, ACT_HELLO,
    ACT_TEXT_FIX, ACT_TEXT_BACK, ACT_MODE_LAYOUT, ACT_MODE_CLIP, ACT_MODE_DQD, ACT_MODE_TACHYON, ACT_MODE_ALL, /* text.h: on no key by default */
    /* media and system keys (consumer control, sent by USB and the radio while held): the Apple top row */
    ACT_SCREEN_DOWN, ACT_SCREEN_UP, ACT_MISSION, ACT_LAUNCHPAD, ACT_SPOTLIGHT, ACT_DICTATION,
    ACT_PREV_TRACK, ACT_PLAY, ACT_NEXT_TRACK, ACT_MUTE, ACT_VOL_DOWN, ACT_VOL_UP,
    ACT_FROW, /* Fn + the number row: F1..F12 <-> the media row (settings.frow, per profile); Fn+Esc by default */
    ACT_COUNT
};

extern bool keyboard_safe;                  /* safe mode: Fn held at power-up, everything as the factory default */

const char *action_name(int a);             /* "bt1", "effect_next" ...; "" for none */
int action_of_name(const char *n);          /* -1 if unknown */
int action_default(const char *label);      /* the built-in Fn+ function of a key name (stock layout), or ACT_NONE */
int action_fn(int k);                       /* what Fn+key does as a built-in: an ACT_*, ACT_NONE when it sends a
                                               code or plays a macro (keyboard.c) or does nothing */
int action_main(int k);
uint16_t action_consumer(int a);            /* the consumer usage a media function sends, 0 for the others */                     /* the main-layer override: ACT_NONE, ACT_OFF or a function */
int action_key_of(int a);                   /* the first key whose Fn layer has this function, -1 if none */
int actions_keep_connections(void);         /* restores missing connection functions on their home keys;
                                               returns a mask of what came back (bit = ACT_* - ACT_BT1) */
void actions_put_kept(int mask);            /* " note: bt1 back on Fn+E (the last one)" for an answer */
void actions_command(const char *args);     /* console: act KEY [fn] NAME|off|default */
void layout_command(const char *args);      /* console: layout json | layout reset */
void swap_command(const char *args);        /* console: swap A B - two keys trade places like keycaps */
