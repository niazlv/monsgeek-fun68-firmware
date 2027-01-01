/* 02 — "Hello, world" over USB.
 *
 * The keyboard enumerates at High Speed as a composite device (keyboard, consumer, vendor, serial port)
 * and prints a greeting to the serial port once a second. Nothing else: no keys yet.
 *
 * Check on the Mac:
 *   ls /dev/cu.usbmodem*
 *   screen /dev/cu.usbmodem<…> 115200          (exit: Ctrl-A, then K)
 *   or: python3 tools/serial_term.py
 * Back to the bootloader: python3 -I tools/fun68_flash.py flash <image> --go   (vendor command 7F 55 AA 55 AA)
 */
#include <stdbool.h>
#include "cdc_io.h"
#include "fw.h"
#include "tusb.h"

int main(void)
{
    fw_init();

    uint32_t last = 0, count = 0;
    bool was_connected = false;
    for (;;) {
        fw_poll();

        bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            cdc_puts("\r\nHello from FUN68!\r\n");
            cdc_puts(FW_NAME " v");
            cdc_fmt("%04X", FW_VERSION);
            cdc_puts(", AT32F405 (RongYuan RY5088) at 216 MHz, USB High Speed\r\n");
            last = fw_millis();
        }
        was_connected = connected;

        if (connected && fw_millis() - last >= 1000u) {
            last = fw_millis();
            cdc_puts("hello #");
            cdc_putu(++count);
            cdc_puts("  uptime ");
            cdc_putu(last);
            cdc_puts(" ms\r\n");
        }
        cdc_flush();
    }
}
