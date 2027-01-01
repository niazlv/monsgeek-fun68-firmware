#pragma once
#include <stdint.h>

/* Core clock in Hz, read by TinyUSB's AT32 port (dwc2_at32.h, remote-wakeup delay). */
extern uint32_t system_core_clock;

/* HEXT 12 MHz -> PLL 864 MHz VCO -> 216 MHz SYSCLK, 48 MHz PLLU. Same register sequence as the stock
 * system_clock_config @0x080180D0 (see docs/02-usb-bringup.md). Returns 0, or <0 on a timeout. */
int clock_init_216mhz(void);

/* OTGHS reset + clock, PLLU as USB clock, VBUS sensing off. Stock USB init FUN_08014548. */
int usb_hw_init(void);

/* Sleep on battery: core from HICK 8 MHz, AHB/APB /1, PLL and the crystal off (the stock deep sleep FUN_080164b8
 * switches to HICK the same way before WFI). USB has no clock meanwhile. clock_wake_216mhz() brings PLL, PLLU and
 * 216 MHz back. Both return 0 or <0 on a timeout. */
int clock_sleep_hick(void);
int clock_wake_216mhz(void);
