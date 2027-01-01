/* The MonsGeek Driver v4 protocol (RongYuan RY5088), so the vendor app can configure our firmware
 * (docs/14-monsgeek-protocol.md). Answers come from and go to our own model (settings, profiles, adv); nothing is ever
 * written to the vendor's flash (0x08028000-0x08037FFF) or the bootloader; factory reset (0x01), flash chip erase
 * (0xAC) and the vendor calibration writes (0x1C/0x1E off) are answered with an echo and do nothing. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define RY_VERSION 0x0505u /* >= 0x500: the driver uses 0.005 mm units; < the vendor's 0x506: its "check update"
                              still offers the stock firmware - the official way back */

void ry_request(const uint8_t req[64], uint8_t resp[64]); /* resp starts as a copy of req (echo) */
void ry_task(uint32_t now_ms);                            /* main loop: deferred flash saves, depth events */
void ry_profile_changed(int p);                           /* from the keyboard (Fn+Z/X/C/V): event 05 01 p */
bool ry_event(uint8_t type, uint8_t a);                   /* event 05 type a (light changed: 0x04) */
int ry_key_of_slot(int slot);                             /* the app's key order (128 slots) -> our key, -1 none */
