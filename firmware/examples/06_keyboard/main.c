/* 06 — a real keyboard: keys reach the computer, Fn layer, "Hello, world" macro.
 *
 *   all 68 keys      -> USB HID boot keyboard (6 keys + modifiers), sent only on change, 125 us interval
 *   Fn + 1..0 - =    -> F1..F12
 *   Fn + H           -> types "Hello, world" (needs an English input source on the computer)
 *   Esc held while plugging in -> straight to the vendor bootloader (recovery without any software)
 *
 * The logic lives in src/keyboard.c (shared with example 07); this file only starts it.
 * The serial console logs presses and the macro: python3 -I tools/serial_term.py --seconds 0
 */
#include <stdbool.h>
#include "cdc_io.h"
#include "fw.h"
#include "keyboard.h"
#include "tusb.h"

int main(void)
{
    fw_init();
    int rc = keyboard_init(); /* LED supply stays off (fw_init), rest levels match that state */

    bool was_connected = false;
    for (;;) {
        fw_poll();
        bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            cdc_puts("\r\nFUN68 keyboard (example 06). Fn+1..= -> F1..F12, Fn+H -> \"Hello, world\".\r\n");
            if (rc)
                cdc_puts("sensor init failed\r\n");
        }
        was_connected = connected;
        keyboard_task();
        cdc_flush();
    }
}
