/* 03 — serial echo and a tiny shell.
 *
 * Everything typed into the serial port is echoed back; Enter runs a command:
 *   help   list commands
 *   info   firmware version, uptime, guard counters, reset flags, last guard log entries
 *   iap    go to the vendor bootloader (same path as the USB command), ready for a new image
 *   reboot software reset
 *
 * Check: screen /dev/cu.usbmodem<…> 115200, or python3 tools/serial_term.py --send "info"
 */
#include <stdbool.h>
#include <string.h>
#include "cdc_io.h"
#include "fw.h"
#include "guard.h"
#include "tusb.h"

static char line[64];
static uint32_t line_len;

static void prompt(void)
{
    cdc_puts("fun68> ");
}

static void cmd_info(void)
{
    cdc_puts(FW_NAME " v");
    cdc_fmt("%04X", FW_VERSION);
    cdc_puts("\r\nuptime ms:        ");
    cdc_putu(fw_millis());
    cdc_puts("\r\nhealthy:          ");
    cdc_puts(fw_healthy() ? "yes" : "not yet");
    cdc_puts("\r\nfailed starts:    ");
    cdc_putu(guard_failed_starts());
    cdc_puts("\r\nlast reset flags: 0x");
    cdc_fmt("%08X", guard_last_reset_flags());
    uint32_t n = guard_log_count();
    cdc_puts("\r\nguard log:        ");
    cdc_putu(n);
    cdc_puts(" entries");
    for (uint32_t i = 0; i < n && i < 4; i++) {
        cdc_puts("\r\n  0x");
        cdc_fmt("%08X", guard_log_entry(n - 1 - i));
    }
    cdc_puts("\r\n");
}

static void run(const char *cmd)
{
    if (!strcmp(cmd, "help")) {
        cdc_puts("help  info  iap  reboot\r\n");
    } else if (!strcmp(cmd, "info")) {
        cmd_info();
    } else if (!strcmp(cmd, "iap")) {
        cdc_puts("going to the vendor bootloader (3151:502A)...\r\n");
        cdc_flush();
        fw_request_iap(GUARD_REASON_SHELL);
    } else if (!strcmp(cmd, "reboot")) {
        cdc_puts("rebooting\r\n");
        cdc_flush();
        guard_healthy(); /* a requested reboot is not a failure */
        guard_reset();
    } else if (cmd[0]) {
        cdc_puts("unknown command: ");
        cdc_puts(cmd);
        cdc_puts("  (try help)\r\n");
    }
}

int main(void)
{
    fw_init();

    bool was_connected = false;
    for (;;) {
        fw_poll();

        bool connected = tud_cdc_connected();
        if (connected && !was_connected) {
            cdc_puts("\r\nFUN68 serial echo. Type, Enter runs a command (help).\r\n");
            prompt();
            line_len = 0;
        }
        was_connected = connected;

        while (connected && tud_cdc_available()) {
            int32_t ch = tud_cdc_read_char();
            if (ch == '\r' || ch == '\n') {
                cdc_puts("\r\n");
                line[line_len] = 0;
                run(line);
                line_len = 0;
                prompt();
            } else if ((ch == 0x7F || ch == 0x08) && line_len) {
                line_len--;
                cdc_puts("\b \b");
            } else if (ch >= 0x20 && ch < 0x7F && line_len < sizeof(line) - 1) {
                line[line_len++] = (char)ch;
                char echo[2] = {(char)ch, 0};
                cdc_puts(echo);
            }
        }
        cdc_flush();
    }
}
