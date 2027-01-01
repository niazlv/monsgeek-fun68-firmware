/* M0: safety-net test. No USB, no keys. Proves, without opening the keyboard, that:
 *  - the vendor bootloader accepts our header and jumps to our vector table,
 *  - our code runs (VTOR, startup),
 *  - the watchdog resets a hung firmware,
 *  - after repeated failed starts we write the IAP mailbox and the bootloader reappears (3151:502A).
 *
 * Two independent counters reach the bootloader:
 *  - RAM guard (normal mechanism): 3rd warm start   -> IAP   (~1.5 s after flashing with a working WDT)
 *  - flash boot log (test-only backstop, in case RAM is not retained over resets): one word per start in
 *    the last app page 0x08027800, which the bootloader erases at every flash; 6th start -> IAP (~3 s).
 * The host tells the cases apart by how long the bootloader takes to come back. */
#include "guard.h"

#define BOOTLOG_PAGE  0x08027800u
#define BOOTLOG_WORDS 512u
#define BOOTLOG_LIMIT 6u

static uint32_t bootlog_append(void)
{
    volatile uint32_t *log = (volatile uint32_t *)BOOTLOG_PAGE;
    uint32_t n = 0;
    while (n < BOOTLOG_WORDS && log[n] != 0xFFFFFFFFu)
        n++;
    if (n < BOOTLOG_WORDS)
        guard_flash_program_word(BOOTLOG_PAGE + 4u * n, 0x4D30u + n); /* "M0" + index */
    return n + 1u;
}

int main(void)
{
    if (bootlog_append() >= BOOTLOG_LIMIT)
        guard_enter_iap_reason(GUARD_REASON_BOOTLOG);
    guard_boot();          /* RAM guard: 3rd failed start -> IAP mailbox -> bootloader */
    guard_wdt_start();     /* never fed below: simulates a hung firmware */

    /* Fallback if the watchdog did not start: software reset after a long spin
     * (~1.5 s at 216 MHz, up to ~40 s at 8 MHz). */
    for (volatile uint32_t i = 0; i < 50000000u; i++) {
    }
    guard_reset();
}
