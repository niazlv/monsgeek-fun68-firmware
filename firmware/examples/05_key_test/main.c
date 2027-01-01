/* 05 — key tester: which key is pressed.
 *
 * Uses the sensor scan from example 04 and the FUN68 key map (src/keymap_fun68.h, generated from the
 * MonsGeek driver by tools/gen_keymap.py). Every press and release is printed with the key name, its
 * position in the sensor matrix and how far the reading moved; the last line shows the keys held now.
 * Nothing is sent to the computer as keystrokes yet — that is example 06.
 *
 * Check: python3 -I tools/serial_term.py --seconds 0, then press keys on the keyboard.
 */
#include <stdbool.h>
#include "cdc_io.h"
#include "fw.h"
#include "keymap_fun68.h"
#include "sensors.h"
#include "tusb.h"

#define PRESS_DELTA   300 /* |reading - rest| to count as pressed (rest noise is about +-20) */
#define RELEASE_DELTA 150 /* hysteresis */

static uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS];
static int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS];
static int32_t peak[SENSOR_GROUPS][SENSOR_CHANNELS];
static bool held[SENSOR_GROUPS][SENSOR_CHANNELS];
static uint32_t presses;

static int32_t iabs(int32_t v)
{
    return v < 0 ? -v : v;
}

static void put_int(int32_t v)
{
    if (v < 0) {
        cdc_puts("-");
        v = -v;
    }
    cdc_putu((uint32_t)v);
}

static void calibrate_rest(void)
{
    static int32_t acc[SENSOR_GROUPS][SENSOR_CHANNELS];
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            acc[g][c] = 0;
    for (int n = 0; n < 64; n++) {
        fw_poll();
        sensors_scan(frame);
        for (int g = 0; g < SENSOR_GROUPS; g++)
            for (int c = 0; c < SENSOR_CHANNELS; c++)
                acc[g][c] += frame[g][c];
    }
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            rest[g][c] = acc[g][c] / 64;
}

static void print_held(void)
{
    cdc_puts("  held: ");
    bool any = false;
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            if (held[g][c]) {
                if (any)
                    cdc_puts("+");
                cdc_puts(keyname_fun68(g, c));
                any = true;
            }
    if (!any)
        cdc_puts("(none)");
    cdc_puts("\r\n");
}

static void report(int g, int c, bool down, int32_t delta)
{
    cdc_puts(down ? "DOWN " : "UP   ");
    cdc_puts(keyname_fun68(g, c));
    cdc_puts("   grp");
    cdc_putu((uint32_t)g + 1u);
    cdc_puts(" pos");
    cdc_putu((uint32_t)c);
    cdc_puts(" (ADC ch");
    cdc_putu(sensor_adc_channel[c]);
    cdc_puts(")  ");
    cdc_puts(down ? "delta " : "max delta ");
    put_int(delta);
    if (!down) {
        cdc_puts("  presses ");
        cdc_putu(presses);
    }
    cdc_puts("\r\n");
    print_held();
}

int main(void)
{
    fw_init();
    int rc = sensors_init();
    if (!rc)
        calibrate_rest();

    bool was_connected = false;
    for (;;) {
        fw_poll();
        bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            cdc_puts("\r\nFUN68 key tester. Press keys; rest levels were taken at start-up.\r\n");
            if (rc) {
                cdc_puts("sensor init failed: ");
                put_int(rc);
                cdc_puts("\r\n");
            }
        }
        was_connected = connected;
        if (rc)
            continue;

        if (sensors_scan(frame) != 0)
            continue;
        for (int g = 0; g < SENSOR_GROUPS; g++)
            for (int c = 0; c < SENSOR_CHANNELS; c++) {
                if (!keyname_fun68(g, c)[0])
                    continue; /* empty position */
                int32_t d = (int32_t)frame[g][c] - rest[g][c];
                if (!held[g][c] && iabs(d) > PRESS_DELTA) {
                    held[g][c] = true;
                    peak[g][c] = d;
                    presses++;
                    report(g, c, true, d);
                } else if (held[g][c]) {
                    if (iabs(d) > iabs(peak[g][c]))
                        peak[g][c] = d;
                    if (iabs(d) < RELEASE_DELTA) {
                        held[g][c] = false;
                        report(g, c, false, peak[g][c]);
                    }
                }
            }
        cdc_flush();
    }
}
