#include "vendor_cmd.h"
#include <string.h>
#include "fw.h"
#include "guard.h"
#include "aircon.h"
#include "rycompat.h"

#define DEV_ID_FUN68 2811u

static uint8_t resp[64];
uint8_t vendor_log[32][2]; /* the last commands from the host: command byte, sub (byte 1) - `vlog` */
uint32_t vendor_log_n, vendor_gets;

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void vendor_set_report(const uint8_t *buf, uint16_t len)
{
    uint8_t req[64] = {0};
    memcpy(req, buf, len > sizeof(req) ? sizeof(req) : len);
    vendor_log[vendor_log_n % 32u][0] = req[0];
    vendor_log[vendor_log_n % 32u][1] = req[1];
    vendor_log_n++;
    memcpy(resp, req, sizeof(resp));

    uint8_t sum = 0;
    for (int i = 0; i < 8; i++)
        sum = (uint8_t)(sum + req[i]);
    const int checksum_ok = sum == 0xFF; /* Bit7: byte 7 = 255 - sum(bytes 0..6) */

    if (aircon_request(req, resp)) /* 0xF1: the console over HID (keytrace without the serial port) */
        return;
    switch (req[0]) {
    case 0x8F: /* GET_INFOR: what the driver's getCommonDeviceId() reads */
        put32(&resp[1], DEV_ID_FUN68);
        resp[7] = (uint8_t)FW_VERSION;
        resp[8] = (uint8_t)(FW_VERSION >> 8);
        break;
    case 0x7F: /* enter bootloader: driver boot_usb() and tools/fun68_flash.py */
        if (checksum_ok && req[1] == 0x55 && req[2] == 0xAA && req[3] == 0x55 && req[4] == 0xAA)
            fw_request_iap(GUARD_REASON_USB_CMD);
        break;
    case 0xF0: { /* diagnostics (not in stock) */
        memset(resp, 0, sizeof(resp));
        resp[0] = 0xF0;
        memcpy(&resp[1], "F68M", 4);
        resp[5] = (uint8_t)guard_failed_starts();
        resp[6] = fw_healthy() ? 1 : 0;
        put32(&resp[8], guard_last_reset_flags());
        put32(&resp[12], fw_millis());
        uint32_t n = guard_log_count();
        put32(&resp[16], n);
        for (uint32_t i = 0; i < 4; i++)
            put32(&resp[20 + 4 * i], n > i ? guard_log_entry(n - 1 - i) : 0xFFFFFFFFu);
        put32(&resp[36], FW_VERSION);
        break;
    }
    default:
        ry_request(req, resp); /* the MonsGeek driver's protocol; unknown and dangerous ones: the echo */
        break;
    }
}

uint16_t vendor_get_report(uint8_t *buf, uint16_t reqlen)
{
    vendor_gets++;
    uint16_t n = reqlen > sizeof(resp) ? sizeof(resp) : reqlen;
    memcpy(buf, resp, n);
    return n;
}
