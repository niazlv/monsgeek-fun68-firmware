#include "guard.h"
#include "regs.h"

#define GUARD_MAGIC 0x46363847u /* "G86F" */

struct guard_state {
    uint32_t magic, magic_inv;
    uint32_t count, count_inv;
    uint32_t reset_flags;
};

/* Not zeroed by startup: random on cold power-up (magic check fails -> count 0), kept on warm resets. */
__attribute__((section(".noinit"))) static volatile struct guard_state g;

static void guard_store(uint32_t count)
{
    g.count = count;
    g.count_inv = ~count;
    g.magic = GUARD_MAGIC;
    g.magic_inv = ~GUARD_MAGIC;
}

static int guard_valid(void)
{
    return g.magic == GUARD_MAGIC && g.magic_inv == ~GUARD_MAGIC &&
           g.count_inv == ~g.count && g.count <= 1000u;
}

void guard_reset(void)
{
    __asm volatile("dsb");
    SCB_AIRCR = (SCB_AIRCR & 0x700u) | 0x05FA0004u;
    __asm volatile("dsb");
    for (;;) {
    }
}

static int flash_wait(void)
{
    uint32_t timeout = 0x01000000u;
    while ((FLASH_STS & FLASH_STS_OBF) && --timeout) {
    }
    if (!timeout)
        return -1;
    if (FLASH_STS & (FLASH_STS_PRGMERR | FLASH_STS_EPPERR))
        return -2;
    return 0;
}

static void flash_clear_flags(void)
{
    FLASH_STS = FLASH_STS_PRGMERR | FLASH_STS_EPPERR | FLASH_STS_ODF; /* write 1 to clear */
}

static void flash_unlock(void)
{
    if (FLASH_CTRL & FLASH_CTRL_OPLK) { /* keys only from the locked state */
        FLASH_KEYR = FLASH_KEY1;
        FLASH_KEYR = FLASH_KEY2;
    }
    flash_wait();
    flash_clear_flags();
}

static void flash_lock(void)
{
    FLASH_CTRL |= FLASH_CTRL_OPLK;
}

/* Page erase, same order as the stock app: SECERS, ADDR, ERSTR. */
/* the only flash the application may change: the bootloader mailbox page, the application's own region past the
 * header page the bootloader checks (0x08005800..0x08027FFF: example 01 keeps a boot log there) and our pages above
 * the stock's data (0x08038000..0x0803FFFF: pictures, macros, profiles, stats, settings, guard log). Never the
 * bootloader below 0x08004800, the header page 0x08005000, the stock's settings and the factory calibration
 * 0x08028000..0x08037FFF - a wrong address anywhere above fails here instead of costing the way back to the stock */
static int writable(uint32_t addr)
{
    return (addr >= IAP_MAILBOX_ADDR && addr < IAP_MAILBOX_ADDR + 0x800u) || (addr >= 0x08005800u && addr < 0x08028000u) ||
           (addr >= 0x08038000u && addr < 0x08040000u);
}

int guard_flash_erase_page(uint32_t addr)
{
    if (!writable(addr))
        return -9;
    flash_unlock();
    FLASH_CTRL |= FLASH_CTRL_SECERS;
    FLASH_ADDR = addr;
    FLASH_CTRL |= FLASH_CTRL_ERSTR;
    int rc = flash_wait();
    FLASH_CTRL &= ~FLASH_CTRL_SECERS;
    flash_clear_flags();
    flash_lock();
    return rc;
}

int guard_flash_program_word(uint32_t addr, uint32_t value)
{
    if (!writable(addr))
        return -9;
    flash_unlock();
    FLASH_CTRL |= FLASH_CTRL_FPRGM;
    *(volatile uint32_t *)addr = value;
    int rc = flash_wait();
    FLASH_CTRL &= ~FLASH_CTRL_FPRGM;
    flash_clear_flags();
    flash_lock();
    return rc;
}

uint32_t guard_log_count(void)
{
    volatile uint32_t *log = (volatile uint32_t *)GUARD_LOG_PAGE;
    uint32_t n = 0;
    while (n < GUARD_LOG_WORDS && log[n] != 0xFFFFFFFFu)
        n++;
    return n;
}

uint32_t guard_log_entry(uint32_t index)
{
    return index < GUARD_LOG_WORDS ? ((volatile uint32_t *)GUARD_LOG_PAGE)[index] : 0xFFFFFFFFu;
}

static void guard_log_append(uint32_t reason)
{
    uint32_t n = guard_log_count();
    if (n >= GUARD_LOG_WORDS) {
        guard_flash_erase_page(GUARD_LOG_PAGE);
        n = 0;
    }
    guard_flash_program_word(GUARD_LOG_PAGE + 4u * n,
                             (0xF68u << 20) | ((reason & 0xFFu) << 8) | (g.count & 0xFFu));
}

void guard_enter_iap(void)
{
    guard_enter_iap_reason(GUARD_REASON_FAILED_STARTS);
}

void guard_enter_iap_reason(uint32_t reason)
{
    __asm volatile("cpsid i");
    volatile uint32_t *mailbox = (volatile uint32_t *)IAP_MAILBOX_ADDR;
    guard_log_append(reason); /* best effort; the mailbox below is what matters */

    for (int attempt = 0; attempt < 3 && *mailbox != IAP_MAILBOX_MAGIC; attempt++) {
        if (*mailbox != 0xFFFFFFFFu)
            guard_flash_erase_page(IAP_MAILBOX_ADDR);
        guard_flash_program_word(IAP_MAILBOX_ADDR, IAP_MAILBOX_MAGIC);
    }
    guard_store(0);
    guard_reset();
}

void guard_boot(void)
{
    uint32_t flags = CRM_CTRLSTS;
    CRM_CTRLSTS |= CRM_CTRLSTS_RSTFC;

    uint32_t count = guard_valid() ? g.count + 1u : 0u;
    guard_store(count);
    g.reset_flags = flags;

    if (count >= GUARD_MAX_FAILED_STARTS)
        guard_enter_iap();
}

void guard_healthy(void)
{
    guard_store(0);
}

void guard_wdt_start(void)
{
    WDT_CMD = WDT_CMD_ENABLE;   /* starts LICK and the counter */
    WDT_CMD = WDT_CMD_UNLOCK;
    WDT_DIV = 3;                /* /32 -> ~1.25 kHz */
    WDT_RLD = 625;              /* ~0.5 s */
    uint32_t timeout = 0x00100000u;
    while ((WDT_STS & 3u) && --timeout) {
    }
    WDT_CMD = WDT_CMD_RELOAD;
}

void guard_feed(void)
{
    WDT_CMD = WDT_CMD_RELOAD;
}

uint32_t guard_failed_starts(void)
{
    return g.count;
}

uint32_t guard_last_reset_flags(void)
{
    return g.reset_flags;
}
