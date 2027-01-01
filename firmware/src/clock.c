/* Clocks and USB hardware bring-up for the FUN68 (AT32F405, 12 MHz crystal).
 *
 * Every register write below is copied from the stock v506 firmware and checked against its
 * disassembly (Ghidra's decompiler drops some of these stores). Addresses of the stock functions are
 * given next to each block; the reasoning is in docs/02-usb-bringup.md. */
#include "clock.h"
#include "regs.h"

uint32_t system_core_clock = 8000000u; /* HICK after reset */

#define CRM_CTRL    REG32(0x40023800)
#define CRM_PLLCFG  REG32(0x40023804)
#define CRM_CFG     REG32(0x40023808)
#define CRM_CLKINT  REG32(0x4002380C)
#define CRM_AHB1RST REG32(0x40023810)
#define CRM_AHB1EN  REG32(0x40023830)
#define CRM_APB1EN  REG32(0x40023840)
#define CRM_MISC1   REG32(0x400238A0)
#define CRM_MISC2   REG32(0x400238A4)
#define FLASH_PSR   REG32(0x40023C00)
#define PWC_LDOOV   REG32(0x40007010)
#define OTGHS_GCCFG REG32(0x40040038)

/* The stock code spins forever on these flags. We give up after a bounded time instead: a hang here
 * would only be caught by the watchdog, a timeout lets the caller count a failed start right away. */
static int wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t want)
{
    for (uint32_t t = 0; t < 0x00400000u; t++)
        if ((*reg & mask) == want)
            return 0;
    return -1;
}

int clock_init_216mhz(void)
{
    /* crm_reset() @0x08014E18: back to HICK, PLL/HEXT off, registers at reset values. */
    CRM_MISC2 |= 0x30u;
    CRM_CTRL |= 1u;                                      /* HICKEN */
    if (wait_bits(&CRM_CTRL, 1u << 1, 1u << 1))          /* HICKSTBL */
        return -1;
    CRM_CFG &= ~3u;                                      /* SCLKSEL = HICK */
    if (wait_bits(&CRM_CFG, 3u << 2, 0u))                /* SCLKSTS = HICK */
        return -2;
    CRM_CFG = 0x40000000u;
    CRM_CTRL &= ~(0xD0000u | (1u << 24));                /* HEXTEN, HEXTBYPS, CFDEN, PLLEN off */
    CRM_PLLCFG = 0x7C1u;
    CRM_MISC1 &= 0x5000u;
    CRM_MISC1 |= 0xF0000u;
    CRM_CLKINT = 0x9F0000u;                              /* clear ready flags */
    CRM_MISC2 &= ~0x30u;
    system_core_clock = 8000000u;

    /* system_clock_config() @0x080180D0 */
    FLASH_PSR = 0x156u;                                  /* 6 wait states for 216 MHz */
    CRM_APB1EN |= 1u << 28;                              /* PWC clock */
    PWC_LDOOV |= 3u;                                     /* core LDO 1.3 V */
    CRM_CTRL |= 1u << 16;                                /* HEXTEN, 12 MHz crystal */
    if (wait_bits(&CRM_CTRL, 1u << 17, 1u << 17))        /* HEXTSTBL */
        return -3;
    /* crm_pll_config(HEXT, ns=72, ms=1, fp=4) @0x08014DAC: 12 * 72 / 1 = 864 MHz VCO, /4 = 216 MHz */
    CRM_PLLCFG = (CRM_PLLCFG & 0xBFF08030u) | (1u << 30) | (72u << 6) | 1u | (2u << 16);
    /* crm_pllu_div_set(FU_18) @0x08014DF8: 864 / 18 = 48 MHz for USB */
    CRM_PLLCFG = (CRM_PLLCFG & 0xFF8FFFFFu) | (5u << 20);
    CRM_CTRL |= 1u << 24;                                /* PLLEN */
    if (wait_bits(&CRM_CTRL, 1u << 25, 1u << 25))        /* PLLSTBL */
        return -4;
    /* crm_ahb_div_set(1) @0x08014A84 wraps the field write in MISC2 |= 0x30 ... &= ~0x30 */
    CRM_MISC2 |= 0x30u;
    CRM_CFG &= ~(0xFu << 4);
    CRM_MISC2 &= ~0x30u;
    CRM_CFG &= ~(7u << 13);                              /* APB2 /1 = 216 MHz (@0x08014ABC) */
    CRM_CFG = (CRM_CFG & ~(7u << 10)) | (4u << 10);      /* APB1 /2 = 108 MHz, max 120 (@0x08014AAC) */
    CRM_MISC2 |= 0x30u;                                  /* auto step on (@0x08014ACC) */
    /* crm_sysclk_switch(PLL) @0x08014E9C, same MISC2 wrap */
    CRM_MISC2 |= 0x30u;
    CRM_CFG = (CRM_CFG & ~3u) | 2u;
    CRM_MISC2 &= ~0x30u;
    if (wait_bits(&CRM_CFG, 3u << 2, 2u << 2))           /* SCLKSTS = PLL */
        return -5;
    CRM_MISC2 &= ~0x30u;                                 /* auto step off */
    system_core_clock = 216000000u;
    return 0;
}

int clock_sleep_hick(void)
{
    CRM_MISC2 |= 0x30u;                                  /* auto step, as crm_sysclk_switch() */
    CRM_CFG &= ~3u;                                      /* SCLKSEL = HICK */
    int rc = wait_bits(&CRM_CFG, 3u << 2, 0u);
    CRM_MISC2 &= ~0x30u;
    if (rc)
        return -1;
    CRM_CFG &= ~((7u << 10) | (7u << 13));               /* APB1, APB2 /1: 8 MHz everywhere */
    CRM_CTRL &= ~(1u << 24);                             /* PLL off (PLLU with it) */
    CRM_CTRL &= ~(1u << 16);                             /* crystal off */
    system_core_clock = 8000000u;
    return 0;
}

int clock_wake_216mhz(void)
{
    int rc = clock_init_216mhz();                        /* starts from HICK itself */
    if (rc)
        return rc;
    CRM_PLLCFG |= 1u << 29;                              /* PLLU output again: clock_init rewrote PLLCFG */
    return wait_bits(&CRM_CTRL, 1u << 26, 1u << 26) ? -10 : 0;
}

int usb_hw_init(void)
{
    /* Stock USB init FUN_08014548 (called from main @0x08016368) */
    CRM_AHB1RST |= 1u << 29;                             /* reset OTGHS */
    CRM_AHB1RST &= ~(1u << 29);
    CRM_AHB1EN |= 1u << 29;                              /* OTGHS clock */
    CRM_PLLCFG |= 1u << 29;                              /* PLLU output on (@0x08014E08) */
    if (wait_bits(&CRM_CTRL, 1u << 26, 1u << 26))        /* PLLU stable */
        return -1;
    CRM_MISC2 &= ~(1u << 10);                            /* USB clock = PLLU (@0x08014ED4 with 0) */
    /* No VBUS sense pin on the board: ignore VBUS. Stock sets the same bit in usbd init FUN_08019a3c, and so does
     * TinyUSB's AT-START-F405 board file (board_vbus_sense_init). The PHY power bit (16) is set by
     * TinyUSB itself in dwc2_phy_update(); stock does it in FUN_08018B84 (GCCFG |= 1<<16). */
    OTGHS_GCCFG |= 1u << 21;
    return 0;
}
