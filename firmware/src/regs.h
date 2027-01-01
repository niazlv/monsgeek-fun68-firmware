/* Minimal AT32F405 / Cortex-M4 register map used by the FUN68 firmware.
 * Values cross-checked against the stock v506 image (see re/FINDINGS.md). */
#pragma once
#include <stdint.h>

#define REG32(a) (*(volatile uint32_t *)(a))

/* Cortex-M4 core */
#define SCB_VTOR    REG32(0xE000ED08)
#define SCB_AIRCR   REG32(0xE000ED0C)
#define SYST_CSR    REG32(0xE000E010)
#define SYST_RVR    REG32(0xE000E014)
#define SYST_CVR    REG32(0xE000E018)
#define NVIC_ICER(n) REG32(0xE000E180 + 4 * (n))
#define NVIC_ICPR(n) REG32(0xE000E280 + 4 * (n))

/* Flash controller (0x40023C00), same sequence as the stock app */
#define FLASH_KEYR  REG32(0x40023C04)
#define FLASH_STS   REG32(0x40023C0C)
#define FLASH_CTRL  REG32(0x40023C10)
#define FLASH_ADDR  REG32(0x40023C14)
#define FLASH_KEY1  0x45670123u
#define FLASH_KEY2  0xCDEF89ABu
#define FLASH_STS_OBF     (1u << 0)
#define FLASH_STS_PRGMERR (1u << 2)
#define FLASH_STS_EPPERR  (1u << 4)
#define FLASH_STS_ODF     (1u << 5)
#define FLASH_CTRL_FPRGM  (1u << 0)
#define FLASH_CTRL_SECERS (1u << 1)
#define FLASH_CTRL_ERSTR  (1u << 6)
#define FLASH_CTRL_OPLK   (1u << 7)

/* Clock/reset controller: reset flags (informational only) */
#define CRM_CTRLSTS REG32(0x40023874)
#define CRM_CTRLSTS_RSTFC (1u << 24)

/* Independent watchdog (LICK ~40 kHz) */
#define WDT_CMD     REG32(0x40003000)
#define WDT_DIV     REG32(0x40003004)
#define WDT_RLD     REG32(0x40003008)
#define WDT_STS     REG32(0x4000300C)
#define WDT_CMD_UNLOCK 0x5555u
#define WDT_CMD_RELOAD 0xAAAAu
#define WDT_CMD_ENABLE 0xCCCCu

/* Vendor IAP bootloader contract */
#define IAP_MAILBOX_ADDR  0x08004800u
#define IAP_MAILBOX_MAGIC 0x55AA55AAu
