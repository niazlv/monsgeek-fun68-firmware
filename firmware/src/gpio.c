/* one copy: inline it was in five files (31.12) */
#include "gpio.h"

void gpio_config(uint32_t port, uint32_t pins, uint32_t mode, uint32_t pull, uint32_t drive)
{
    for (uint32_t pin = 0; pin < 16; pin++) {
        if (!(pins & (1u << pin)))
            continue;
        uint32_t sh = 2u * pin;
        REG32(port + 0x00) = (REG32(port + 0x00) & ~(3u << sh)) | (mode << sh);
        REG32(port + 0x04) &= ~(1u << pin);
        REG32(port + 0x08) = (REG32(port + 0x08) & ~(3u << sh)) | (drive << sh);
        REG32(port + 0x0C) = (REG32(port + 0x0C) & ~(3u << sh)) | (pull << sh);
    }
}
