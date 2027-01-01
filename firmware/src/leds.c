#include "leds.h"
#include "cold.h"
#include "fw.h"
#include "gpio.h"
#include "regs.h"

#define CRM_AHB1EN REG32(0x40023830)
#define CRM_APB1EN REG32(0x40023840)

#define SPI2_CTRL1   REG32(0x40003800)
#define SPI2_CTRL2   REG32(0x40003804)
#define SPI2_STS     REG32(0x40003808)
#define SPI2_DT      0x4000380Cu
#define SPI2_I2SCTRL REG32(0x4000381C)

#define DMA1_STS    REG32(0x40026000)
#define DMA1_CLR    REG32(0x40026004)
#define DMA1C1_CTRL REG32(0x40026008)
#define DMA1C1_CNT  REG32(0x4002600C)
#define DMA1C1_PADR REG32(0x40026010)
#define DMA1C1_MADR REG32(0x40026014)
#define DMAMUX_EN   REG32(0x40026100)
#define DMAMUX_C1   REG32(0x40026104)
#define DMA_C1_FDT  (1u << 1)
#define DMA_C1_ALL  0xFu

#define SYM0 0xC0u /* 2 of 8 bits high at 6.75 MHz = 0.30 us (WS2812 T0H) */
#define SYM1 0xF0u /* 4 of 8 bits high = 0.59 us (T1H) */

uint8_t leds_brightness = 48;
static uint8_t rgb[LED_COUNT][3];     /* what the effects asked for */
static uint8_t frame[LED_COUNT * 24]; /* encoded SPI bytes, only touched while DMA is idle */
static uint32_t last_load; /* percent of the stock maximum, before limiting */

/* White balance, x/256 per channel (R, G, B). The stock ratio (FUN_08007220: red x1/120, green and blue x1/140,
 * i.e. G and B at 86% of R) looks cyan on these LEDs, on the stock firmware too. Tuned by eye on the keyboard with
 * example 07 (2026-12-30): G and B at 40% of R look white on the legends; the glow around the caps stays bluish.
 * The balance sets the mix, not the light: afterwards the colour is brought back to the level it was asked at (its
 * strongest channel). Before 01.01 a pure blue or green at full brightness came out at 101 of 255, dimmer than the
 * stock's 136. White stays as it was. */
uint16_t leds_wb[3] = {256, 102, 102};
bool leds_balanced = true;

/* Power envelope = the stock's own maximum: brightness table @0x0802224A = {0,20,40,60,75}, colour x k/120
 * (red) and x k/140 (green, blue) -> stock full white is R=159, G=B=136 per LED. We never send a frame whose
 * total is above 68 x (159+136+136); the whole frame is scaled down instead. The manufacturer sized the board
 * and USB power for that; we have no current measurement of our own. */
#define STOCK_MAX_UNITS (LED_COUNT * (159u + 136u + 136u))
static uint32_t last_start_ms;
static bool started;

COLD void leds_power(bool on)
{
    if (on)
        gpio_high(GPIOB, 1u << 13);
    else
        gpio_low(GPIOB, 1u << 13);
}

static void encode(uint8_t *p, uint8_t v)
{
    for (int bit = 7; bit >= 0; bit--)
        *p++ = (uint8_t)((v >> bit) & 1u ? SYM1 : SYM0);
}

void leds_set(int index, uint8_t r, uint8_t g, uint8_t b)
{
    if (index < 0 || index >= LED_COUNT)
        return;
    rgb[index][0] = r;
    rgb[index][1] = g;
    rgb[index][2] = b;
}

const uint8_t *leds_get(int index)
{
    return rgb[index < 0 || index >= LED_COUNT ? 0 : index];
}

uint32_t leds_load_percent(void)
{
    return last_load;
}

/* brightness + white balance, then scale the whole frame down if it is above the stock maximum */
static void build_frame(void)
{
    static uint8_t out[LED_COUNT][3];
    uint32_t sum = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        uint32_t v[3], asked = 0, top = 0;
        for (int c = 0; c < 3; c++) {
            uint32_t a = rgb[i][c] * leds_brightness / 255u;
            v[c] = a * (leds_balanced ? leds_wb[c] : 256u); /* x256: the small values keep their mix */
            asked = a > asked ? a : asked;
            top = v[c] > top ? v[c] : top;
        }
        for (int c = 0; c < 3; c++) {
            out[i][c] = (uint8_t)(top ? v[c] * asked / top : 0u);
            sum += out[i][c];
        }
    }
    uint32_t scale = sum > STOCK_MAX_UNITS ? (STOCK_MAX_UNITS * 256u) / sum : 256u;
    last_load = sum * 100u / STOCK_MAX_UNITS;
    for (int i = 0; i < LED_COUNT; i++) {
        uint8_t r = (uint8_t)(out[i][0] * scale / 256u);
        uint8_t g = (uint8_t)(out[i][1] * scale / 256u);
        uint8_t b = (uint8_t)(out[i][2] * scale / 256u);
        uint8_t *p = &frame[i * 24];
        encode(p, g);      /* WS2812 order: G, R, B (stock FUN_08007220) */
        encode(p + 8, r);
        encode(p + 16, b);
    }
}

void leds_fill(uint8_t r, uint8_t g, uint8_t b)
{
    for (int i = 0; i < LED_COUNT; i++)
        leds_set(i, r, g, b);
}

bool leds_show(void)
{
    if (started) {
        if (!(DMA1_STS & DMA_C1_FDT))
            return false; /* still sending */
        /* 1632 bytes take ~1.9 ms; keep >0.3 ms low between frames (WS2812 reset). */
        if (fw_millis() - last_start_ms < 3u)
            return false;
    }
    build_frame();
    DMA1C1_CTRL &= ~1u;
    DMA1_CLR = DMA_C1_ALL;
    DMA1C1_CNT = sizeof(frame);
    DMA1C1_PADR = SPI2_DT;
    DMA1C1_MADR = (uint32_t)frame;
    /* mem -> periph (bit 4), memory increment (bit 7), 8-bit both sides, priority 2: stock FUN_08014F8C */
    DMA1C1_CTRL = (1u << 4) | (1u << 7) | (2u << 12);
    DMA1C1_CTRL |= 1u;
    started = true;
    last_start_ms = fw_millis();
    return true;
}

COLD void leds_init(void)
{
    /* clocks: GPIOA/B, DMA1 (AHB1EN 0,1,22), SPI2 (APB1EN 14) = stock (0x40000E), (0x300016) */
    CRM_AHB1EN |= (1u << 0) | (1u << 1) | (1u << 22);
    CRM_APB1EN |= 1u << 14;

    /* PB13 (LED supply) is already an output from fw_init(). */
    /* PA10 = SPI2 MOSI: alternate function 5, pull-up, moderate drive (stock FUN_08018234). */
    REG32(GPIOA + 0x24) = (REG32(GPIOA + 0x24) & ~(0xFu << 8)) | (5u << 8);
    gpio_config(GPIOA, 1u << 10, GPIO_AF, GPIO_PULL_UP, GPIO_DRIVE_MODERATE);

    /* SPI2 = stock spi_init(0x40003800, {0x30103, 0x1010000}) @0x080173E8 decoded:
     * SPI mode (I2SCTRL bit 11 = 0); one-line transmit (CTRL1 bits 15,14); software CS high (bits 9,8);
     * master (bit 2); clock /16 (bits 5:3 = 3) -> 108 MHz / 16 = 6.75 MHz; 8-bit MSB first; CPOL 0, CPHA 1. */
    SPI2_I2SCTRL &= ~(1u << 11);
    SPI2_CTRL1 = (1u << 15) | (1u << 14) | (1u << 9) | (1u << 8) | (3u << 3) | (1u << 2) | (1u << 0);
    SPI2_CTRL2 &= ~((1u << 9) | (1u << 8));
    SPI2_CTRL2 |= (1u << 2) | (1u << 1);          /* @0x080173BC, @0x080173D0: CS output, TX DMA */
    SPI2_CTRL1 |= 1u << 6;                        /* SPI enable, @0x080173B2 */

    DMAMUX_EN |= 1u;
    DMAMUX_C1 = (DMAMUX_C1 & ~0x7Fu) | 0x0Du;     /* SPI2_TX, stock FUN_0801523A(0x40026104, 0xD) */

    leds_fill(0, 0, 0);
    leds_power(true);
    leds_show();
    uint32_t t0 = fw_millis();
    while (!leds_show() && fw_millis() - t0 < 100u) /* wait (bounded) until the black frame is out */
        fw_poll();
}
