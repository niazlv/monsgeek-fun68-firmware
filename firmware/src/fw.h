/* Common runtime for the USB examples: guard, clocks, 1 ms tick, TinyUSB, health and IAP requests. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define FW_VERSION 0x0505u /* bcdDevice and vendor command 0x8F (stock v506 = 0x0506): >= 0x500 makes the MonsGeek
                              driver use the stock's 0.005 mm units, < 0x506 keeps its "update" to the stock offered -
                              the official way back (docs/14-monsgeek-protocol.md). Was 0x0001 until 31.12 */
#define FW_NAME    "FUN68 custom firmware"

/* Development rule: a firmware that is not configured by a host within this time counts as a failed
 * start (reset). Three in a row -> bootloader. Without it, a firmware with broken USB but a fed
 * watchdog would never be reflashable without opening the case. See DESIGN.md. */
#define FW_MOUNT_TIMEOUT_MS 15000u
#define FW_HEALTHY_AFTER_MS 3000u

void fw_init(void);           /* guard, watchdog, 216 MHz, SysTick, USB. Call first in main(). */
void fw_poll(void);           /* call often (< 0.5 s): USB task, watchdog, health, pending IAP */
uint32_t fw_millis(void);
bool fw_cable(void);          /* USB power present (PC13 low) */
extern uint32_t fw_cpu_mhz;   /* 216, or 8 while asleep: for DWT cycle timing */
void fw_set_cpu_mhz(uint32_t mhz); /* after a clock switch: SysTick stays 1 ms */
bool fw_healthy(void);
void fw_before_iap(void); /* weak hook, called right before the jump to the bootloader */
void fw_request_iap(uint32_t reason); /* go to the vendor bootloader after USB replied (~50 ms) */

void fw_settings_changed(void); /* weak: settings or macros were saved (main: what USB shows may change) */
