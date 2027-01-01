/* 04 — live hall-sensor values.
 *
 * Scans all 5 groups x 15 ADC channels (75 positions, 68 keys) and draws them in the serial terminal
 * ten times a second. Press a key on the keyboard and watch its cell move.
 *
 * Terminal keys:  d — delta from the resting baseline (default)   r — raw ADC values (0..4095)
 *                 b — take a new baseline (do not touch the keys)  m — machine-readable frame (for scripts)
 * Check: python3 -I tools/serial_term.py --seconds 0     (or screen /dev/cu.usbmodem* 115200)
 */
#include <stdbool.h>
#include "cdc_io.h"
#include "fw.h"
#include "sensors.h"
#include "tusb.h"

#define PRESS_THRESHOLD 120 /* ADC counts away from baseline to highlight a cell */

static uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS];
static int32_t base[SENSOR_GROUPS][SENSOR_CHANNELS];
static int init_rc, scan_rc;
static uint32_t scans;

static void take_baseline(void)
{
    static int32_t acc[SENSOR_GROUPS][SENSOR_CHANNELS];
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            acc[g][c] = 0;
    for (int n = 0; n < 32; n++) {
        fw_poll();
        sensors_scan(frame);
        for (int g = 0; g < SENSOR_GROUPS; g++)
            for (int c = 0; c < SENSOR_CHANNELS; c++)
                acc[g][c] += frame[g][c];
    }
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            base[g][c] = acc[g][c] / 32;
}

static void put_cell(int32_t v, bool hot)
{
    char s[8];
    int i = 0;
    bool neg = v < 0;
    uint32_t u = (uint32_t)(neg ? -v : v);
    char digits[6];
    int n = 0;
    do {
        digits[n++] = (char)('0' + u % 10u);
        u /= 10u;
    } while (u && n < 5);
    for (int pad = 5 - n - (neg ? 1 : 0); pad > 0; pad--)
        s[i++] = ' ';
    if (neg)
        s[i++] = '-';
    while (n)
        s[i++] = digits[--n];
    s[i] = 0;
    if (hot)
        cdc_puts("\033[7m");
    cdc_puts(s);
    if (hot)
        cdc_puts("\033[0m");
}

static void draw(bool raw)
{
    cdc_puts("\033[H");
    cdc_puts("FUN68 hall sensors, " );
    cdc_puts(raw ? "RAW ADC (0..4095)     " : "DELTA from baseline   ");
    cdc_puts("[d]elta [r]aw [b]aseline [m]achine\033[K\r\n");
    cdc_puts("scan ");
    cdc_putu(sensors_last_scan_cycles() / 216u);
    cdc_puts(" us, scans ");
    cdc_putu(scans);
    if (init_rc || scan_rc) {
        cdc_puts("  ERROR init=");
        cdc_putu((uint32_t)(-init_rc));
        cdc_puts(" scan=");
        cdc_putu((uint32_t)(-scan_rc));
    }
    cdc_puts("\033[K\r\n\r\n     ");
    for (int c = 0; c < SENSOR_CHANNELS; c++) {
        cdc_puts("  ch");
        if (sensor_adc_channel[c] < 10)
            cdc_puts("0");
        cdc_putu(sensor_adc_channel[c]);
    }
    cdc_puts("\033[K\r\n");
    for (int g = 0; g < SENSOR_GROUPS; g++) {
        cdc_puts("grp");
        cdc_putu((uint32_t)g + 1u);
        cdc_puts(" ");
        for (int c = 0; c < SENSOR_CHANNELS; c++) {
            int32_t d = (int32_t)frame[g][c] - base[g][c];
            bool hot = d > PRESS_THRESHOLD || d < -PRESS_THRESHOLD;
            put_cell(raw ? (int32_t)frame[g][c] : d, hot);
            cdc_puts(" ");
        }
        cdc_puts("\033[K\r\n");
    }
    cdc_puts("\r\nhighlighted: |delta| > ");
    cdc_putu(PRESS_THRESHOLD);
    cdc_puts("\033[K\r\n");
}

static void dump_machine(void)
{
    /* One line per frame: "F <g>:<v>,<v>,... " — easy to parse from a script. */
    cdc_puts("F");
    for (int g = 0; g < SENSOR_GROUPS; g++) {
        cdc_puts(" ");
        cdc_putu((uint32_t)g + 1u);
        cdc_puts(":");
        for (int c = 0; c < SENSOR_CHANNELS; c++) {
            cdc_putu(frame[g][c]);
            if (c != SENSOR_CHANNELS - 1)
                cdc_puts(",");
        }
    }
    cdc_puts("\r\n");
}

int main(void)
{
    fw_init();
    init_rc = sensors_init();
    if (!init_rc)
        take_baseline();

    bool raw = false, machine = false, was_connected = false;
    uint32_t last_draw = 0;
    for (;;) {
        fw_poll();
        if (!init_rc) {
            scan_rc = sensors_scan(frame);
            scans++;
        }

        bool connected = tud_cdc_connected();
        if (connected && !was_connected)
            cdc_puts("\033[2J");
        was_connected = connected;

        while (connected && tud_cdc_available()) {
            int32_t ch = tud_cdc_read_char();
            if (ch == 'r') raw = true, machine = false;
            if (ch == 'd') raw = false, machine = false;
            if (ch == 'm') machine = true;
            if (ch == 'b') take_baseline();
            cdc_puts("\033[2J");
        }

        if (connected && fw_millis() - last_draw >= 100u) {
            last_draw = fw_millis();
            if (machine)
                dump_machine();
            else
                draw(raw);
        }
        cdc_flush();
    }
}
