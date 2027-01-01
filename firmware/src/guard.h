/* Boot guard: keeps the keyboard reflashable over USB without opening it. See DESIGN.md. */
#pragma once
#include <stdint.h>

#define GUARD_MAX_FAILED_STARTS 3u

/* Call first thing in main(). Counts warm starts; on the 3rd failed start in a row it writes the
 * vendor IAP mailbox and resets, so the bootloader waits for a new image. */
void guard_boot(void);

/* Firmware is healthy (e.g. USB configured for a few seconds): forget previous failed starts. */
void guard_healthy(void);

/* Start the independent watchdog (~0.5 s). Must be fed with guard_feed() from the main loop. */
void guard_wdt_start(void);
void guard_feed(void);

/* Why we went to the bootloader; logged to GUARD_LOG_PAGE so the next firmware can report it. */
enum guard_reason {
    GUARD_REASON_FAILED_STARTS = 1, /* RAM counter reached GUARD_MAX_FAILED_STARTS */
    GUARD_REASON_BOOTLOG = 2,       /* test-only flash boot-log backstop (example 01) */
    GUARD_REASON_USB_CMD = 3,       /* vendor command 7F 55 AA 55 AA */
    GUARD_REASON_SHELL = 4,         /* "iap" typed in a serial shell */
    GUARD_REASON_ESC_AT_BOOT = 5,   /* Esc held while plugging in (example 06 on) */
};
#define GUARD_LOG_PAGE  0x0803F800u /* last flash page: not erased by the bootloader, unused by stock */
#define GUARD_LOG_WORDS 512u

/* Write 0x55AA55AA to the IAP mailbox and reset into the vendor bootloader. Does not return. */
__attribute__((noreturn)) void guard_enter_iap_reason(uint32_t reason);
__attribute__((noreturn)) void guard_enter_iap(void); /* reason GUARD_REASON_FAILED_STARTS */

/* Log entries: 0xF68 << 20 | reason << 8 | failed-start count. Returns how many are stored. */
uint32_t guard_log_count(void);
uint32_t guard_log_entry(uint32_t index);

__attribute__((noreturn)) void guard_reset(void);

/* Flash helpers (same register sequence as the stock app). Return 0 on success. */
int guard_flash_erase_page(uint32_t addr);
int guard_flash_program_word(uint32_t addr, uint32_t value);

uint32_t guard_failed_starts(void);
uint32_t guard_last_reset_flags(void);
