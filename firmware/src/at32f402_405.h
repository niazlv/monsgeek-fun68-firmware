/* Minimal stand-in for Artery's at32f402_405.h, only what TinyUSB's AT32 port needs
 * (src/portable/synopsys/dwc2/dwc2_at32.h): IRQ numbers and NVIC enable/disable.
 * We do not pull in Artery's firmware library; IRQ 77 = OTGHS is confirmed by the vendor bootloader,
 * which clears exactly IRQ 77 before jumping to the app (@0x08001214). */
#pragma once
#include <stdint.h>

/* Declared by Artery's system_at32f402_405.h in the real header; defined in clock.c. */
extern uint32_t system_core_clock;

typedef enum {
    OTGFS1_IRQn = 67,
    OTGHS_IRQn = 77,
} IRQn_Type;

static inline void NVIC_EnableIRQ(IRQn_Type irq)
{
    *(volatile uint32_t *)(0xE000E100u + 4u * ((uint32_t)irq >> 5)) = 1u << ((uint32_t)irq & 31u);
}

static inline void NVIC_DisableIRQ(IRQn_Type irq)
{
    *(volatile uint32_t *)(0xE000E180u + 4u * ((uint32_t)irq >> 5)) = 1u << ((uint32_t)irq & 31u);
    __asm volatile("dsb\n isb" ::: "memory");
}
