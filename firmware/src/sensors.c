/* Register writes below mirror the stock firmware; source functions are named next to each block.
 * See docs/03-sensors.md for the full table and reasoning. */
#include "sensors.h"
#include "cold.h"
#include "gpio.h"
#include "regs.h"
#include "analog.h"
#include <string.h>

#define CRM_AHB1EN REG32(0x40023830)
#define CRM_APB1EN REG32(0x40023840)
#define CRM_APB2EN REG32(0x40023844)

#define ADC1      0x40012000u
#define ADC_STS   REG32(ADC1 + 0x00)
#define ADC_CTRL1 REG32(ADC1 + 0x04)
#define ADC_CTRL2 REG32(ADC1 + 0x08)
#define ADC_SPT1  REG32(ADC1 + 0x0C) /* sample time ch10..17 */
#define ADC_SPT2  REG32(ADC1 + 0x10) /* sample time ch0..9 */
#define ADC_OSQ1  REG32(ADC1 + 0x2C) /* length [23:20], seq 13..16 */
#define ADC_OSQ2  REG32(ADC1 + 0x30) /* seq 7..12 */
#define ADC_OSQ3  REG32(ADC1 + 0x34) /* seq 1..6 */
#define ADC_ODT   (ADC1 + 0x4C)
#define ADC_CCTRL REG32(0x40012304)

#define TMR3       0x40000400u
#define TMR3_CTRL1 REG32(TMR3 + 0x00)
#define TMR3_CTRL2 REG32(TMR3 + 0x04)
#define TMR3_SWEVT REG32(TMR3 + 0x14)
#define TMR3_DIV   REG32(TMR3 + 0x28)
#define TMR3_PR    REG32(TMR3 + 0x2C)

#define DMA1_STS    REG32(0x40026000)
#define DMA1_CLR    REG32(0x40026004)
#define DMA1C6_CTRL REG32(0x4002606C)
#define DMA1C6_CNT  REG32(0x40026070)
#define DMA1C6_PADR REG32(0x40026074)
#define DMA1C6_MADR REG32(0x40026078)
#define DMAMUX_EN   REG32(0x40026100)
#define DMAMUX_C6   REG32(0x40026118)
#define DMA_C6_FDT  (1u << 21)       /* channel 6 full-data-transfer flag */
#define DMA_C6_ALL  (0xFu << 20)

#define DWT_CTRL   REG32(0xE0001000)
#define DWT_CYCCNT REG32(0xE0001004)
#define DEMCR      REG32(0xE000EDFC)

const uint8_t sensor_adc_channel[SENSOR_CHANNELS] = {10, 11, 12, 13, 0, 1, 2, 3, 4, 5, 6, 7, 14, 15, 8};

static uint32_t last_cycles;

/* Group select lines, one-hot high (stock FUN_08015E6C, cases 1..5): PC6, PC7, PC8, PC9, PA8. By port, not line by line
 * from a table: this runs 85 000 times a second. */
#define GROUPS_C 0x3C0u
#define GROUPS_A (1u << 8)
static inline __attribute__((always_inline)) void group_select(int g)
{
    if (g < 4) {
        gpio_low(GPIOA, GROUPS_A);
        gpio_low(GPIOC, GROUPS_C & ~(1u << (6 + g)));
        gpio_high(GPIOC, 1u << (6 + g));
    } else {
        gpio_low(GPIOC, GROUPS_C);
        gpio_high(GPIOA, GROUPS_A);
    }
}

static void adc_channel_slot(uint32_t ch, uint32_t seq, uint32_t sample)
{
    /* adc_ordinary_channel_set @0x080142E0 */
    if (ch < 10)
        ADC_SPT2 = (ADC_SPT2 & ~(7u << (3 * ch))) | (sample << (3 * ch));
    else
        ADC_SPT1 = (ADC_SPT1 & ~(7u << (3 * (ch - 10)))) | (sample << (3 * (ch - 10)));
    if (seq <= 6)
        ADC_OSQ3 = (ADC_OSQ3 & ~(0x1Fu << (5 * (seq - 1)))) | (ch << (5 * (seq - 1)));
    else if (seq <= 12)
        ADC_OSQ2 = (ADC_OSQ2 & ~(0x1Fu << (5 * (seq - 7)))) | (ch << (5 * (seq - 7)));
    else
        ADC_OSQ1 = (ADC_OSQ1 & ~(0x1Fu << (5 * (seq - 13)))) | (ch << (5 * (seq - 13)));
}

COLD static int wait_clear(volatile uint32_t *reg, uint32_t mask)
{
    for (uint32_t t = 0; t < 0x00100000u; t++)
        if (!(*reg & mask))
            return 0;
    return -1;
}

COLD int sensors_init(void)
{
    /* clocks: GPIOA/B/C (AHB1EN 0..2), DMA1 (AHB1EN 22), TMR3 (APB1EN 1), ADC1 (APB2EN 8)
     * = stock crm_periph_clock_enable(0x300000..2 / 0x300016 / 0x400001 / 0x440008) */
    CRM_AHB1EN |= (1u << 0) | (1u << 1) | (1u << 2) | (1u << 22);
    CRM_APB1EN |= 1u << 1;
    CRM_APB2EN |= 1u << 8;

    /* PB13 is NOT sensor power: it switches the WS2812 LED supply (the stock turns it off before sleep and
     * whenever all LEDs are dark, FUN_080145D0 / FUN_080121D8, while keys keep working). Left to fw_init(). */

    /* Group select lines: outputs, all low (FUN_08018234). */
    gpio_config(GPIOC, 0x3C0u, GPIO_OUT, GPIO_PULL_NONE, GPIO_DRIVE_MODERATE);
    gpio_config(GPIOA, 1u << 8, GPIO_OUT, GPIO_PULL_NONE, GPIO_DRIVE_MODERATE);
    gpio_low(GPIOC, GROUPS_C);
    gpio_low(GPIOA, GROUPS_A);

    /* Analog inputs: PC0-5, PA0-7, PB0 (ADC init FUN_08013FFC). */
    gpio_config(GPIOC, 0x3Fu, GPIO_ANALOG, GPIO_PULL_NONE, GPIO_DRIVE_STRONG);
    gpio_config(GPIOA, 0xFFu, GPIO_ANALOG, GPIO_PULL_NONE, GPIO_DRIVE_STRONG);
    gpio_config(GPIOB, 0x01u, GPIO_ANALOG, GPIO_PULL_NONE, GPIO_DRIVE_STRONG);

    /* TMR3: 216 MHz timer clock / 216 = 1 MHz, period 5 -> 5 us; one-pulse; TRGOUT on overflow.
     * tmr_base_init @0x08018718, @0x08018730, @0x08018772, @0x0801877C, @0x08018790 (FUN_080185FC).
     * Configured before the ADC is enabled, so the load event below cannot start a conversion. */
    TMR3_CTRL1 = 0;
    TMR3_PR = 4;
    TMR3_DIV = 215;
    TMR3_SWEVT |= 1u;                               /* load DIV */
    TMR3_CTRL1 = (TMR3_CTRL1 & ~(7u << 4)) | (1u << 3) | (1u << 2); /* up, one-pulse, overflow-only */
    TMR3_CTRL2 = (TMR3_CTRL2 & ~(7u << 4)) | (2u << 4);             /* TRGOUT = overflow */

    /* DMAMUX on, channel 6 <- request 5 (ADC1): FUN_0801522C, FUN_0801523A(0x40026118, 5). */
    DMAMUX_EN |= 1u;
    DMAMUX_C6 = (DMAMUX_C6 & ~0x7Fu) | 5u;

    /* ADC1 (FUN_08013FFC): clock divider 1 in the common register, sequence mode, 15 conversions,
     * stock channel order, sample time code 2, trigger 3 (TMR3 TRGOUT on this chip) enabled, DMA, enable,
     * then the two-step calibration. */
    ADC_CCTRL = (ADC_CCTRL & ~(0xFu << 16)) | (1u << 16);
    ADC_CTRL1 |= 1u << 8;                           /* sequence mode */
    ADC_CTRL2 &= ~((1u << 1) | (1u << 11));         /* single, right-aligned */
    ADC_OSQ1 = (ADC_OSQ1 & ~(0xFu << 20)) | ((SENSOR_CHANNELS - 1u) << 20);
    for (uint32_t i = 0; i < SENSOR_CHANNELS; i++)
        adc_channel_slot(sensor_adc_channel[i], i + 1u, 2u);
    ADC_CTRL2 = (ADC_CTRL2 & ~(7u << 17)) | (3u << 17) | (1u << 20); /* @0x08014456(adc, 3, 1) */
    ADC_CTRL2 |= 1u << 8;                           /* DMA */
    ADC_CTRL2 |= 1u << 0;                           /* ADC enable */
    ADC_CTRL2 |= 1u << 3;                           /* calibration init */
    if (wait_clear(&ADC_CTRL2, 1u << 3))
        return -1;
    ADC_CTRL2 |= 1u << 2;                           /* calibration */
    if (wait_clear(&ADC_CTRL2, 1u << 2))
        return -2;
    (void)ADC_STS;

    DEMCR |= 1u << 24; /* DWT for scan timing */
    DWT_CYCCNT = 0;
    DWT_CTRL |= 1u;
    return 0;
}

static uint32_t frame_tg[SENSOR_GROUPS]; /* when each group of the frame last handed out was sampled (DWT) */

uint32_t sensors_sample_time(int g)
{
    return frame_tg[g];
}

int sensors_scan(uint16_t out[SENSOR_GROUPS][SENSOR_CHANNELS])
{
    uint32_t t0 = DWT_CYCCNT;
    for (int g = 0; g < SENSOR_GROUPS; g++) {
        group_select(g);
        /* DMA channel 6: periph->mem, 16-bit both sides, memory increment, priority very high.
         * Fields as the stock dma_init @0x0801513C fills them; addresses as app_irq16 @0x08007190. */
        DMA1C6_CTRL &= ~1u;
        DMA1_CLR = DMA_C6_ALL;
        DMA1C6_CNT = SENSOR_CHANNELS;
        DMA1C6_PADR = ADC_ODT;
        DMA1C6_MADR = (uint32_t)&out[g][0];
        DMA1C6_CTRL = (1u << 7) | (1u << 8) | (1u << 10) | (3u << 12);
        DMA1C6_CTRL |= 1u;
        TMR3_CTRL1 |= 1u;                           /* 5 us settle, then TRGOUT -> ADC sequence */
        uint32_t t = 0;
        while (!(DMA1_STS & DMA_C6_FDT)) {
            if (++t > 200000u) {
                DMA1C6_CTRL &= ~1u;
                return -(g + 1);
            }
        }
        DMA1_CLR = DMA_C6_ALL;
        frame_tg[g] = DWT_CYCCNT;
    }
    gpio_low(GPIOC, GROUPS_C);
    gpio_low(GPIOA, GROUPS_A);
    last_cycles = DWT_CYCCNT - t0;
    return 0;
}

uint32_t sensors_last_scan_cycles(void)
{
    return last_cycles;
}

void sensors_idle(void)
{
    gpio_low(GPIOC, GROUPS_C);
    gpio_low(GPIOA, GROUPS_A);
}

void sensors_set_timer_mhz(uint32_t mhz)
{
    /* DIV is buffered: it takes effect at the next overflow, i.e. after the first scan with the new clock (that one
     * settles longer, harmless). No SWEVT here: its update event would pulse TRGOUT and start an ADC sequence with
     * no DMA armed */
    TMR3_DIV = mhz - 1u; /* 1 MHz ticks, 5 of them = the stock's 5 us settle */
}

/* ---- background scanning (performance mode) ----
 * The same chain as sensors_scan() (group line -> TMR3 5 us -> ADC 15 channels -> DMA), but the next group is started
 * from the DMA interrupt, as the stock does in app_irq16 @0x08007190, into two frame buffers taken in turns. The CPU
 * processes the last complete frame meanwhile: the rate is then set by the sensors (55 us a frame), not by the
 * processing (~50 us) plus the sensors. */
#define NVIC_ISER0 REG32(0xE000E100)
#define NVIC_ICER0 REG32(0xE000E180)
#define DMA_FDTIEN (1u << 1)

static uint16_t bg_buf[2][SENSOR_GROUPS][SENSOR_CHANNELS];
static volatile uint8_t bg_fill, bg_group;
static volatile uint32_t bg_frames;
static volatile bool bg_run, bg_busy;
static volatile uint32_t bg_t0, bg_cycles;
static volatile uint32_t bg_tg[2][SENSOR_GROUPS]; /* when each group of each buffer finished (DWT) */
static uint32_t bg_taken;

FROM_RAM static void bg_start_group(void)
{
    int g = bg_group;
    group_select(g);
    DMA1C6_CTRL &= ~1u;
    DMA1_CLR = DMA_C6_ALL;
    DMA1C6_CNT = SENSOR_CHANNELS;
    DMA1C6_PADR = ADC_ODT;
    DMA1C6_MADR = (uint32_t)&bg_buf[bg_fill][g][0];
    DMA1C6_CTRL = (1u << 7) | (1u << 8) | (1u << 10) | (3u << 12) | DMA_FDTIEN;
    DMA1C6_CTRL |= 1u;
    TMR3_CTRL1 |= 1u;
}

/* ---- oscilloscope and mains hum, fed every frame from the interrupt below (uniform ~17.3 kHz sampling) ---- */
#define SCOPE_RING 1024u
static volatile int16_t scope_slot = -2; /* -2 off, -1 the sum of all keys, else group * 15 + pos */
static volatile uint16_t scope_div, scope_cnt;
static uint32_t scope_acc; /* the frames between two samples are averaged: no aliasing from above rate/2 */
static uint32_t scope_ring[SCOPE_RING];
static volatile uint32_t scope_w;
static uint32_t scope_r;
static volatile bool hum_on;
static volatile uint32_t hum_n, hum_target;
static int32_t hum_c[2];                  /* 2 cos(2 pi f / fs), Q30, for 50 and 100 Hz */
static int32_t hum_s1[2][AKEYS], hum_s2[2][AKEYS];
static uint16_t hum_base[AKEYS];

static __attribute__((noinline)) void frame_done(const uint16_t f[SENSOR_GROUPS][SENSOR_CHANNELS])
{
    if (scope_slot > -2) {
        uint32_t v = 0;
        if (scope_slot >= 0) {
            v = f[scope_slot / SENSOR_CHANNELS][scope_slot % SENSOR_CHANNELS];
        } else {
            for (int k = 0; k < AKEYS; k++)
                v += f[akey_tab_g[k]][akey_tab_c[k]];
        }
        scope_acc += v;
        if (++scope_cnt >= scope_div) {
            scope_ring[scope_w % SCOPE_RING] = (scope_acc + scope_div / 2u) / scope_div;
            scope_w++;
            scope_cnt = 0;
            scope_acc = 0;
        }
    }
    if (hum_on) { /* Goertzel at 50 and 100 Hz for every sensor: s = x + c s1 - s2 */
        bool first = hum_n == 0;
        for (int k = 0; k < AKEYS; k++) {
            int32_t raw = f[akey_tab_g[k]][akey_tab_c[k]];
            if (first)
                hum_base[k] = (uint16_t)raw;
            int32_t x = raw - hum_base[k];
            for (int q = 0; q < 2; q++) {
                int32_t s = x + (int32_t)(((int64_t)hum_c[q] * hum_s1[q][k] + (1 << 29)) >> 30) - hum_s2[q][k];
                hum_s2[q][k] = hum_s1[q][k];
                hum_s1[q][k] = s;
            }
        }
        if (++hum_n >= hum_target)
            hum_on = false;
    }
}

COLD void sensors_scope_start(int slot, uint32_t div)
{
    scope_div = (uint16_t)(div ? div : 1);
    scope_cnt = 0;
    scope_acc = 0;
    scope_r = scope_w;
    scope_slot = (int16_t)slot;
}

COLD void sensors_scope_stop(void)
{
    scope_slot = -2;
}

COLD int sensors_scope_read(uint32_t *out, int max)
{
    int n = 0;
    uint32_t w = scope_w;
    if (w - scope_r > SCOPE_RING) /* fell behind: skip to what is still there */
        scope_r = w - SCOPE_RING;
    while (scope_r != w && n < max)
        out[n++] = scope_ring[scope_r++ % SCOPE_RING];
    return n;
}

uint32_t sensors_frame_cycles(void)
{
    return bg_cycles;
}

COLD void sensors_hum_start(uint32_t frames, int32_t c50_q30, int32_t c100_q30)
{
    hum_on = false;
    memset(hum_s1, 0, sizeof hum_s1);
    memset(hum_s2, 0, sizeof hum_s2);
    hum_c[0] = c50_q30;
    hum_c[1] = c100_q30;
    hum_n = 0;
    hum_target = frames;
    hum_on = true;
}

bool sensors_hum_busy(void)
{
    return hum_on;
}

COLD void sensors_hum_state(int q, int k, int32_t *s1, int32_t *s2)
{
    *s1 = hum_s1[q][k];
    *s2 = hum_s2[q][k];
}

FROM_RAM void DMA1_Channel6_IRQHandler(void)
{
    DMA1_CLR = DMA_C6_ALL;
    bg_tg[bg_fill][bg_group] = DWT_CYCCNT;
    if (++bg_group >= SENSOR_GROUPS) {
        if (scope_slot > -2 || hum_on)
            frame_done((const uint16_t (*)[SENSOR_CHANNELS])bg_buf[bg_fill]);
        bg_group = 0;
        bg_fill ^= 1u;
        bg_frames++;
        uint32_t now = DWT_CYCCNT;
        bg_cycles = now - bg_t0;
        bg_t0 = now;
        if (!bg_run) {
            DMA1C6_CTRL &= ~(DMA_FDTIEN | 1u);
            sensors_idle();
            bg_busy = false;
            return;
        }
    }
    bg_start_group();
}

COLD void sensors_background(bool on)
{
    if (on && !bg_busy) {
        bg_run = true;
        bg_busy = true;
        bg_group = 0;
        bg_t0 = DWT_CYCCNT;
        NVIC_ISER0 = 1u << 16;
        bg_start_group();
    } else if (!on && bg_busy) {
        bg_run = false;                       /* the interrupt stops after the frame in progress (<= 60 us) */
        for (uint32_t t = 0; bg_busy && t < 2000000u; t++)
            ;
        NVIC_ICER0 = 1u << 16;
        bg_busy = false;
    }
}

bool sensors_background_on(void)
{
    return bg_busy;
}

uint32_t sensors_frames(void)
{
    return bg_frames;
}

int sensors_take(uint16_t out[SENSOR_GROUPS][SENSOR_CHANNELS])
{
    for (int tries = 0; tries < 2; tries++) {
        uint32_t f = bg_frames;
        if (f == bg_taken)
            return 0;
        memcpy(out, bg_buf[bg_fill ^ 1u], sizeof bg_buf[0]); /* the complete one: not the buffer being filled */
        for (int g = 0; g < SENSOR_GROUPS; g++)
            frame_tg[g] = bg_tg[bg_fill ^ 1u][g];
        if (bg_frames == f) {                 /* no swap during the copy: consistent */
            bg_taken = f;
            last_cycles = bg_cycles;
            return 1;
        }
    }
    return 0;
}
