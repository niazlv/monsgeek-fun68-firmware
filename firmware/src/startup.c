/* Startup for the FUN68 firmware behind the vendor bootloader.
 * The bootloader loads MSP from 0x08005200 and jumps to the reset vector without touching VTOR,
 * and may leave SysTick/NVIC state behind, so we clean that up first. */
#include <stdint.h>
#include "regs.h"
#include "guard.h"

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;
int main(void);

/* Checked by the vendor bootloader: 14 bytes "AT32F405 8KMKB" at 0x08005000 (rest of 512 B is zero). */
__attribute__((section(".app_header"), used))
const char app_header[16] = "AT32F405 8KMKB  ";

void Reset_Handler(void);
void Fault_Handler(void);
/* Examples that use them override these; anything else lands in Fault_Handler (= failed start). */
void SysTick_Handler(void) __attribute__((weak, alias("Fault_Handler")));
void OTGHS_IRQHandler(void) __attribute__((weak, alias("Fault_Handler")));
void DMA1_Channel6_IRQHandler(void) __attribute__((weak, alias("Fault_Handler")));

__attribute__((section(".isr_vector"), used))
void (*const vector_table[128])(void) = {
    [0] = (void (*)(void))(&_estack),
    [1] = Reset_Handler,
    [2 ... 127] = Fault_Handler,   /* NMI, faults and every IRQ: count as a failed start */
    [15] = SysTick_Handler,
    [16 + 16] = DMA1_Channel6_IRQHandler, /* IRQ 16: sensor ADC DMA, the stock's app_irq16 */
    [16 + 77] = OTGHS_IRQHandler,  /* IRQ 77, the one the vendor bootloader masks before jumping */
};

void Fault_Handler(void)
{
    guard_reset();
}

void Reset_Handler(void)
{
    __asm volatile("cpsid i");
    SCB_VTOR = 0x08005200u;
    SYST_CSR = 0;
    for (int n = 0; n < 8; n++) {
        NVIC_ICER(n) = 0xFFFFFFFFu;
        NVIC_ICPR(n) = 0xFFFFFFFFu;
    }

    uint32_t *src = &_sidata;
    for (uint32_t *dst = &_sdata; dst < &_edata;)
        *dst++ = *src++;
    for (uint32_t *dst = &_sbss; dst < &_ebss;)
        *dst++ = 0;

    main();
    guard_reset();
}
