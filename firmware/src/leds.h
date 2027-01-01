/* WS2812 per-key RGB, 68 LEDs in a serpentine chain (see keymap_fun68.h: ledmap_fun68, led_x/led_y).
 * Same path as the stock firmware (docs/04-leds.md): PB13 = LED supply, PA10 = SPI2 MOSI (AF5) at 6.75 MHz,
 * one SPI byte per WS2812 bit (0 -> 0xC0, 1 -> 0xF0), GRB, MSB first, DMA1 channel 1 (DMAMUX 0x0D). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define LED_COUNT 68

void leds_init(void);                 /* supply on, SPI2 + DMA, sends an all-black frame */
void leds_set(int index, uint8_t r, uint8_t g, uint8_t b); /* brightness, white balance and the
                                                           stock power envelope are applied in leds_show() */
void leds_fill(uint8_t r, uint8_t g, uint8_t b);
const uint8_t *leds_get(int index);   /* what the frame asks of LED index: R, G, B before brightness */
bool leds_show(void);                 /* start sending the frame; false if the previous one is still going */
void leds_power(bool on);             /* PB13 */
uint32_t leds_load_percent(void);     /* last frame vs stock full white, before limiting (>100 = limited) */
extern bool leds_balanced;           /* leds_wb in use (FXV_RAW in the look switches it off) */
extern uint16_t leds_wb[3];          /* white balance R, G, B in 1/256 */
extern uint8_t leds_brightness;       /* 0..255, applied in leds_show, default 48 */
