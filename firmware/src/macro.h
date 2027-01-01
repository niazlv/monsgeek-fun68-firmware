/* Macros (docs/18-macros.md), in the MonsGeek app's own format so its Macro page works too: 256 bytes each, 16 of
 * them in our flash 0x0803C000..0x0803CFFF (free: above the stock's pages, below our stats).
 *   bytes 0..1  how many times (u16, little-endian; mode "once" plays it this many times, 0 = 1)
 *   then events: [code, 0x80 | delay] press, [code, delay] release, delay 1..127 ms after the event;
 *                [code, 0x80 or 0x00, lo, hi] the same with any other delay;
 *                code E0..E7 modifiers, F0..F4 mouse buttons, [F9, 0, dx, dy] mouse move; four zeros end it.
 * A macro is bound to a key as an advanced key (ADV_MACRO: which, and how: once / on-off / while held) or to the Fn
 * layer (fnmap 0xF0 + which). Only bound macros count for what the keyboard shows to the computer (usb_parts). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define MACROS 16
#define MACRO_BYTES 256
#define MACRO_PAGE 0x0803C000u
#define MACRO_FN 0xF0u /* fnmap codes 0xF0..0xFF: macro 0..15 on the Fn layer */

enum { MACRO_ONCE = 0, MACRO_TOGGLE = 1, MACRO_HOLD = 2 }; /* the app's modes: N times, on / off, while held */

extern bool macro_live;                              /* playing: macro_codes has something to add */
const uint8_t *macro_data(int i);                    /* its 256 bytes in flash, NULL when empty */
int macro_write(int i, const uint8_t *data);         /* 256 bytes to flash; 0 = ok */
bool macro_uses_mouse(int i);                        /* has mouse events: the mouse must exist on USB */
void macro_press(int i, int mode, bool down);        /* a key bound to macro i went down / up */
void macro_task(uint32_t now);                       /* plays it */
int macro_codes(uint8_t *mod, uint8_t *keys, int n, int max); /* what it holds down now, into the report */
void macro_command(const char *args);                /* console: macro ... */
void macro_ry_get(const uint8_t *req, uint8_t *resp); /* MonsGeek 8B idx page: 64 raw bytes */
/* recording on the keyboard itself (Fn+Q): what the computer gets is recorded with its timing; Fn+Q again stops,
 * then the next key (or Fn+key) gets it; an empty recording takes a macro off that key; Fn+Q a third time cancels */
enum { REC_OFF = 0, REC_ON = 1, REC_BIND = 2 };
extern uint8_t macro_rec;                            /* REC_* */
void macro_rec_toggle(void);
void macro_rec_report(uint8_t mod, const uint8_t *keys); /* every report while recording (keyboard.c) */
int macro_rec_bind(int k, bool fn);                  /* the key that gets it; 0 = done, <0 = no free slot */
void macro_ry_set(const uint8_t *req);               /* MonsGeek 0B idx chunk len last 00 00 ck data[56] */
