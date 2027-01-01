/* The console without the serial port: over HID feature reports, the way the MonsGeek driver talks to the keyboard.
 * USB: our vendor interface (64-byte feature report: SET, then GET the answer).
 * Bluetooth: the radio's vendor collection 0xFF55 has report 6 (65 bytes) in and out. The host writes
 * [0x55, 64 bytes] (the radio passes reports that start with 0x55 to us as frame 0x00, echoes others back and keeps
 * 0xAA ones for itself - never send those); our answer goes up as 0x81 [6, 64 bytes] and arrives as [0x55, 64 bytes]
 * (docs/12-wireless-app.md).
 *   host -> keyboard  [0xF1, seq, n, n bytes of console input (<= 61)]
 *   keyboard -> host  [0xF2, seq, n, n bytes of console output (<= 61)]   n == 61: more is waiting
 * The same seq again (the reply got lost) gets the same reply; input is taken once. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AIRCON_CMD 0xF1
#define AIRCON_ANS 0xF2 /* not 0xF1: an echo of the request can never pass for an answer */

bool aircon_request(const uint8_t req[64], uint8_t resp[64]); /* false: not ours */
void aircon_put(char c);                                       /* console output, kept while a host polls */
int aircon_getc(void);                                         /* console input, -1 = none */
bool aircon_active(void);                                      /* polled in the last 10 s */
