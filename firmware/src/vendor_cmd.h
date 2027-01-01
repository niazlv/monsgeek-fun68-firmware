/* Vendor HID protocol (interface 2, feature report 0, 64 bytes), compatible with the stock subset:
 *   0x8F GET_INFOR   -> bytes 1..4 dev_id 2811 (LE), bytes 7..8 firmware version (LE)
 *   0x7F 55 AA 55 AA -> enter the vendor bootloader (Bit7 checksum required, as the driver sends it)
 *   0xF0 (ours)      -> diagnostics: guard counters, reset flags, guard log, uptime
 * Anything else is echoed back, like the stock firmware does for commands it does not support. */
#pragma once
#include <stdint.h>

void vendor_set_report(const uint8_t *buf, uint16_t len);
uint16_t vendor_get_report(uint8_t *buf, uint16_t reqlen);
