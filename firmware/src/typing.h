/* Typing statistics since power-up or `stats reset` (RAM only, docs/10-typing.md): per key presses, presses down to
 * the bottom, keys erased by Backspace (= errors) and what was typed instead (confusion pairs), speed, distance the
 * keys travelled and how much of it was past the point where they typed, spring work. Also the stream of key events
 * and the JSON the app (app/) reads. */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "analog.h"

#define TYPING_BOTTOM_UM 3300u /* deeper than this = bottomed out (full depth 3.6 mm) */

void typing_key(int k, uint8_t hid_code, bool down, bool fn); /* every press that reaches the host, every release */
void typing_on_release(int k, uint32_t peak_um, uint32_t typed_at_um);
uint32_t typing_presses(int k);
int typing_erased_key(uint32_t *events);      /* the key the last Backspace took back (-1 none), and a counter */
uint32_t typing_bottoms(int k);
uint32_t typing_erased(int k);
void typing_reset(void);                      /* zero and save */
void typing_load(void);                       /* at start: the counters from flash */
int typing_save(void);                        /* to flash now (one of two pages, in turn) */
void typing_save_if_dirty(void);              /* before the bootloader, before sleep */
void typing_task(uint32_t now_ms);            /* every ms: saves every 10 min of new typing, when idle */
void typing_print(void);
void typing_json(void);
extern bool typing_stream; /* `stream on`: one line per key release, K {...} */
uint32_t typing_last_peak(int k, uint32_t *released_ms); /* the deepest point of the key's last press */
