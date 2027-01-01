/* 07 — per-key RGB under our control, on top of the keyboard from 06.
 *
 *   Fn + L        next lighting mode: white (start-up) -> white-balance grid -> rainbow wave -> reactive ->
 *                 key test -> off
 *   in white:     Fn+Q / Fn+A green up/down, Fn+W / Fn+S blue up/down (5% steps, red stays 100%) until it looks
 *                 white; the console prints the values and every effect uses the same balance.
 *                 The grid: red 100%, green 100%->25% left to right, blue 100%->40% top to bottom.
 *   Fn + Up/Down  brightness 0..255; the whole frame never exceeds the stock's full white (see leds.c)
 *   typing, Fn+1..= (F1..F12), Fn+H ("Hello, world"), Esc at plug-in: as in 06
 *
 * The console logs mode changes and, every 2 s, the largest sensor deviation among released keys:
 * the LED supply shifts the hall readings (docs/03-sensors.md), this shows whether brightness does too.
 * Check: python3 -I tools/serial_term.py --seconds 0
 */
#include <stdbool.h>
#include "cdc_io.h"
#include "fw.h"
#include "keyboard.h"
#include "keymap_fun68.h"
#include "leds.h"
#include "tusb.h"

#define HID_KEY_L    0x0F
#define HID_KEY_UP   0x52
#define HID_KEY_DOWN 0x51
#define HID_KEY_Q    0x14
#define HID_KEY_A    0x04
#define HID_KEY_W    0x1A
#define HID_KEY_S    0x16

enum { MODE_WHITE, MODE_WBGRID, MODE_RAINBOW, MODE_REACTIVE, MODE_KEYTEST, MODE_OFF, MODE_COUNT };
static const char *const mode_name[MODE_COUNT] = {"white", "white-balance grid", "rainbow wave", "reactive",
                                                  "key test", "off"};

static int mode = MODE_WHITE;
/* Red is much weaker than green and blue on these LEDs (R=G=B looks cyan, R100/G100/B40 green, R100/G25/B40
 * pink-purple on the grid). Tuned by eye: G 40% / B 40% of red (35% read as ivory). Same as the leds.c default. */
static int wb_green = 40, wb_blue = 40; /* percent of red */

/* grid: physical column x (0..15) -> green %, row y (1..5) -> blue % */
static uint8_t grid_green(int x) { return (uint8_t)(100 - x * 5); }
static uint8_t grid_blue(int y) { return (uint8_t)(100 - (y - 1) * 15); }
static uint8_t flash[LED_COUNT]; /* reactive: per-LED fade */

static void hsv(uint8_t h, uint8_t *r, uint8_t *g, uint8_t *b)
{
    uint8_t region = h / 43, rem = (uint8_t)((h - region * 43) * 6);
    uint8_t q = (uint8_t)(255 - rem), t = rem;
    switch (region) {
    case 0: *r = 255; *g = t; *b = 0; break;
    case 1: *r = q; *g = 255; *b = 0; break;
    case 2: *r = 0; *g = 255; *b = t; break;
    case 3: *r = 0; *g = q; *b = 255; break;
    case 4: *r = t; *g = 0; *b = 255; break;
    default: *r = 255; *g = 0; *b = q; break;
    }
}

static void say_wb(void)
{
    cdc_puts("white balance: R 100% G ");
    cdc_putu((uint32_t)wb_green);
    cdc_puts("% B ");
    cdc_putu((uint32_t)wb_blue);
    cdc_puts("%\r\n");
}

static int clamp_pct(int v)
{
    return v < 5 ? 5 : v > 100 ? 100 : v;
}

static void say_mode(void)
{
    cdc_puts("mode: ");
    cdc_puts(mode_name[mode]);
    cdc_puts(", brightness ");
    cdc_putu(leds_brightness);
    cdc_puts("\r\n");
}

static bool on_key(int g, int c, bool down, bool fn)
{
    uint8_t code = keymap_fun68[g][c];
    if (down && fn && code == HID_KEY_L) {
        mode = (mode + 1) % MODE_COUNT;
        say_mode();
        return true;
    }
    if (down && fn && (code == HID_KEY_UP || code == HID_KEY_DOWN)) {
        int b = leds_brightness + (code == HID_KEY_UP ? 16 : -16);
        leds_brightness = (uint8_t)(b < 0 ? 0 : b > 255 ? 255 : b);
        say_mode();
        return true;
    }
    if (down && fn && mode == MODE_WHITE &&
        (code == HID_KEY_Q || code == HID_KEY_A || code == HID_KEY_W || code == HID_KEY_S)) {
        if (code == HID_KEY_Q || code == HID_KEY_A)
            wb_green = clamp_pct(wb_green + (code == HID_KEY_Q ? 5 : -5));
        else
            wb_blue = clamp_pct(wb_blue + (code == HID_KEY_W ? 5 : -5));
        say_wb();
        return true;
    }
    if (down && ledmap_fun68[g][c] != 0xFF)
        flash[ledmap_fun68[g][c]] = 255;
    return false;
}

static void render(uint32_t t)
{
    leds_wb[0] = 256;
    leds_wb[1] = (uint16_t)(mode == MODE_WBGRID ? 256 : wb_green * 256 / 100);
    leds_wb[2] = (uint16_t)(mode == MODE_WBGRID ? 256 : wb_blue * 256 / 100);
    for (int i = 0; i < LED_COUNT; i++) {
        uint8_t r = 0, g = 0, b = 0;
        switch (mode) {
        case MODE_WBGRID:
            r = 255;
            g = (uint8_t)(255 * grid_green(led_x[i]) / 100);
            b = (uint8_t)(255 * grid_blue(led_y[i]) / 100);
            break;
        case MODE_RAINBOW:
            hsv((uint8_t)(led_x[i] * 16 + led_y[i] * 8 + t / 8), &r, &g, &b);
            break;
        case MODE_REACTIVE:
            r = g = flash[i];
            b = (uint8_t)(flash[i] > 40 ? flash[i] : 40);
            break;
        case MODE_WHITE:
            r = g = b = 255;
            break;
        default:
            break;
        }
        leds_set(i, r, g, b);
    }
    if (mode == MODE_KEYTEST)
        for (int gr = 0; gr < 5; gr++)
            for (int c = 0; c < 15; c++)
                if (keyboard_is_held(gr, c) && ledmap_fun68[gr][c] != 0xFF)
                    leds_set(ledmap_fun68[gr][c], 0, 255, 0);
    for (int i = 0; i < LED_COUNT; i++)
        flash[i] = (uint8_t)(flash[i] > 8 ? flash[i] - 8 : 0);
}

int main(void)
{
    fw_init();
    leds_brightness = 128; /* white with green and blue cut back is dim at the driver default 48 */
    leds_init();              /* LED supply on first: rest levels must be taken in that state */
    int rc = keyboard_init();
    keyboard_set_hook(on_key);

    bool was_connected = false;
    uint32_t last_frame = 0, last_report = 0;
    for (;;) {
        fw_poll();
        bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            cdc_puts("\r\nFUN68 RGB (example 07). Fn+L mode, Fn+Up/Down brightness. Typing works as in 06.\r\n");
            if (rc)
                cdc_puts("sensor init failed\r\n");
            say_mode();
            say_wb();
            cdc_puts("in white: Fn+Q/A green up/down, Fn+W/S blue up/down\r\n");
        }
        was_connected = connected;

        keyboard_task();

        uint32_t now = fw_millis();
        if (now - last_frame >= 16u) {     /* ~60 frames per second */
            render(now);
            if (leds_show())
                last_frame = now;
        }
        if (connected && now - last_report >= 2000u) {
            last_report = now;
            cdc_puts("rest noise ");
            cdc_putu((uint32_t)keyboard_rest_noise());
            cdc_puts(" (");
            cdc_puts(mode_name[mode]);
            cdc_puts(", brightness ");
            cdc_putu(leds_brightness);
            cdc_puts(", LED load ");
            cdc_putu(leds_load_percent());
            cdc_puts("% of stock max)\r\n");
        }
        cdc_flush();
    }
}
