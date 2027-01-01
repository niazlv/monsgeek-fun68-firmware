/* AT32F405 GPIO, register layout from the stock gpio_init @0x08015D98 and bit set/clear @0x08015D80/7C:
 *   +0x00 CFGR  mode, 2 bits/pin (0 in, 1 out, 2 alternate, 3 analog)
 *   +0x04 OMODE output type, 1 bit/pin (0 push-pull)
 *   +0x08 ODRVR drive, 2 bits/pin (1 stronger, 2 moderate — the stock uses 2 for these pins)
 *   +0x0C PULL  2 bits/pin (0 none, 1 up, 2 down)
 *   +0x10 IDT   input data
 *   +0x18 SCR   write 1 = set pin high
 *   +0x28 CLR   write 1 = set pin low
 *   +0x20/0x24 MUXL/MUXH alternate function, 4 bits/pin */
#pragma once
#include <stdint.h>
#include "regs.h"

#define GPIOA 0x40020000u
#define GPIOB 0x40020400u
#define GPIOC 0x40020800u
#define GPIOD 0x40020C00u
#define GPIOF 0x40021400u

enum { GPIO_IN = 0, GPIO_OUT = 1, GPIO_AF = 2, GPIO_ANALOG = 3 };
enum { GPIO_PULL_NONE = 0, GPIO_PULL_UP = 1, GPIO_PULL_DOWN = 2 };
enum { GPIO_DRIVE_STRONG = 1, GPIO_DRIVE_MODERATE = 2 };

void gpio_config(uint32_t port, uint32_t pins, uint32_t mode, uint32_t pull, uint32_t drive);

static inline void gpio_high(uint32_t port, uint32_t pins)
{
    REG32(port + 0x18) = pins;
}

static inline void gpio_low(uint32_t port, uint32_t pins)
{
    REG32(port + 0x28) = pins;
}

static inline uint32_t gpio_read(uint32_t port)
{
    return REG32(port + 0x10);
}
