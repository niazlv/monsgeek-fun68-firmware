#include "radio.h"
#include <string.h>
#include "cdc_io.h"
#include "cold.h"
#include "fw.h"
#include "gpio.h"
#include "regs.h"
#include "settings.h"
#include "aircon.h"
#include "rycompat.h"

#define CRM_AHB1EN REG32(0x40023830)
#define CRM_APB1EN REG32(0x40023840)
#define GPIOD      0x40020C00u

#define SPI3_CTRL1   REG32(0x40003C00)
#define SPI3_CTRL2   REG32(0x40003C04)
#define SPI3_STS     REG32(0x40003C08)
#define SPI3_DT      REG32(0x40003C0C)
#define SPI3_I2SCTRL REG32(0x40003C1C)
#define STS_RDBF (1u << 0)
#define STS_TDBE (1u << 1)
#define STS_BF   (1u << 7)

#define DWT_CYCCNT REG32(0xE0001004) /* enabled by sensors_init() */
#define US(n)      ((uint32_t)(n) * fw_cpu_mhz) /* 216 cycles per us, 8 while asleep */

#define CS_HIGH() gpio_high(GPIOA, 1u << 15)
#define CS_LOW()  gpio_low(GPIOA, 1u << 15)
#define DATA_READY() (!(gpio_read(GPIOD) & (1u << 2))) /* PD2 low = PAN1080 has something for us */

bool radio_log = true;

static struct radio_status st;
/* the host's 64-byte report over the air (frame 0x00 / 0x11) and our 0x91 answer, which the radio keeps for the
 * host to read: the stock answers the MonsGeek driver this way (DAT_20008b52, DAT_200079c0 -> 0x91, 0x40 bytes) */
static uint8_t host_resp[64];
static bool host_pending, host_report_pending;
uint32_t radio_host_frames;
uint8_t radio_host_last[8];
uint8_t radio_other[8][8]; /* the last replies of other types: type, len, 6 bytes */
uint32_t radio_other_n;
uint32_t radio_odd;          /* replies too long or with a bad sum */

void radio_host_send(const uint8_t d[64], bool feature_too) /* input report 6 to the host (and 0x91 if asked) */
{
    memcpy(host_resp, d, 64);
    host_report_pending = true;
    host_pending = feature_too;
}
uint8_t radio_odd_raw[12];
static uint8_t mode = RADIO_MODE_USB;
static bool mode_pending;     /* 0x93 to send now */
static bool mode_unconfirmed; /* sent, the radio has not reported this mode yet */
static uint32_t mode_sent;
static uint8_t mode_tries;   /* unanswered 0x93 frames for this switch */
static bool pair_pending;
static bool cancel_pending;   /* 0x94 [4]: stop pairing before leaving the channel */
static uint8_t battery_pct, battery_sent = 0xFF; /* 0x90 [percent]: the radio reports it to the host */
static uint32_t cancel_sent;
static bool cancel_wait;      /* hold 0x93 until the radio leaves the pairing state (or 0.5 s) */
static uint32_t last_xfer, last_cmd, last_read, last_report;
static uint8_t tx[96], rx[96];

/* The dongle: a report sent into a hole of the link is gone, and a lost release is a key that types on. A request from
 * the computer (keytrace, the MonsGeek program) makes a hole of up to 5 ms, and at times the air does it alone: 5 of 3000
 * reports in one minute, none of 78 000 in another (docs/05-radio.md). The dongle passes only changes on and counts the
 * lost report as passed on, so the same one again does not help: the state goes out again in another form, 4, 12 and
 * 28 ms later, unless a newer one has. The keys: in other places of the six. None: first six times 01, by the HID
 * standard "cannot tell, keep the last state", then none. A media key: only its release, first as usage 1 (the control
 * itself, no key).
 * Bluetooth passes everything on, a state twice changes nothing. The radio chip drops a report that it gets just before a
 * request of the computer comes in (0.3 ms, one key of 800 with keytrace open): the same goes again at once. And at the
 * pace the channel just takes, one of 5000 got lost: the last state goes once more when 30 ms brought no newer one. */
#define AGAIN 6u /* three times two reports */
#define LATER 254u /* `left`: once more as it was, after 30 ms */
#define SAME 255u  /* the same, now */
#define DROPPED_US 1500u
#define AGAIN_US(left) ((left) & 1u ? 0 : US(4000u << (3u - (left) / 2u)))
static struct again { uint8_t d[8], len, left; uint32_t at; } again[2]; /* keys, media */

COLD static void log_hex(const char *what, const uint8_t *p, int n)
{
    if (!radio_log)
        return;
    cdc_puts(what);
    for (int i = 0; i < n; i++) {
        cdc_fmt(" %02X", p[i]);
    }
    cdc_fmt("\r\n");
}

static bool since(uint32_t t, uint32_t cycles)
{
    return DWT_CYCCNT - t >= cycles;
}

/* full duplex, blocking: ~1.2 us per byte at 6.75 MHz */
static bool xfer(int n)
{
    CS_LOW();
    for (int i = 0; i < n; i++) {
        uint32_t guard = 0;
        while (!(SPI3_STS & STS_TDBE))
            if (++guard > 10000u)
                goto fail;
        SPI3_DT = tx[i];
        guard = 0;
        while (!(SPI3_STS & STS_RDBF))
            if (++guard > 10000u)
                goto fail;
        rx[i] = (uint8_t)SPI3_DT;
    }
    for (uint32_t guard = 0; SPI3_STS & STS_BF; )
        if (++guard > 10000u)
            goto fail;
    CS_HIGH();
    last_xfer = DWT_CYCCNT;
    return true;
fail:
    CS_HIGH();
    last_xfer = DWT_CYCCNT;
    return false;
}

/* [type, len, data..., sum], padded with zeros to a multiple of 4 like the stock DMA length */
static bool send_frame(uint8_t type, const uint8_t *data, uint8_t len)
{
    if (!since(last_xfer, US(125)))
        return false;
    /* the radio has something for us: read it first (radio_task, the next pass). A frame sent now would clock it out
     * and drop it: the computer's request was lost and came again 0.4 s later. Not for ever: a line stuck low */
    static uint32_t wait_from;
    static bool waiting;
    if (!DATA_READY()) {
        waiting = false;
    } else {
        if (!waiting)
            wait_from = DWT_CYCCNT;
        waiting = true;
        if (!since(wait_from, US(5000)))
            return false;
    }
    memset(tx, 0, sizeof(tx));
    tx[0] = type;
    tx[1] = len;
    uint8_t sum = 0;
    for (int i = 0; i < len; i++) {
        tx[2 + i] = data[i];
        sum = (uint8_t)(sum + data[i]);
    }
    tx[2 + len] = sum;
    int n = (len + 3 + 3) & ~3;
    return xfer(n);
}

static void parse_reply(void)
{
    uint8_t len = rx[1];
    if (len == 0)
        return; /* nothing queued on the PAN1080 side */
    if (len > 77) {
        radio_odd++;
        memcpy(radio_odd_raw, rx, sizeof radio_odd_raw);
        return;
    }
    uint8_t sum = 0;
    for (int i = 0; i < len; i++)
        sum = (uint8_t)(sum + rx[2 + i]);
    if (sum != rx[2 + len]) {
        st.bad++;
        radio_odd++;
        memcpy(radio_odd_raw, rx, sizeof radio_odd_raw);
        log_hex("radio: bad reply", rx, len + 3 > 16 ? 16 : len + 3);
        return;
    }
    st.replies++;
    uint8_t type = rx[2];
    const uint8_t *p = &rx[3];
    if (type == 0x10) { /* status: flags, link state, channel */
        bool changed = !st.valid || st.flags != p[0] || st.state != p[1] || st.mode != p[2];
        st.valid = true;
        st.flags = p[0];
        st.state = p[1];
        st.mode = p[2];
        if (changed && radio_log) {
            cdc_fmt("radio: status flags %02X state %u mode %u%s", st.flags, st.state, st.mode,
                    st.flags & 2 ? " (Caps Lock on)\r\n" : "\r\n");
        }
        if (mode != RADIO_MODE_USB && st.mode != mode)
            mode_pending = true; /* the stock does the same: re-send 0x93 when the radio reports another mode */
        if (st.mode == mode)
            mode_unconfirmed = false;
        if (st.state != RADIO_STATE_PAIRING)
            cancel_wait = false;
    } else if (type == 0x12) {
        if (radio_log)
            cdc_fmt("radio: mode change acknowledged\r\n");
        mode_pending = mode_unconfirmed = false;
    } else if ((type == 0x00 || type == 0x11) && len >= 65) {
        radio_host_frames++;
        for (struct again *a = again; mode != RADIO_MODE_24G && a < again + 2; a++)
            if (a->len && !since(a->at, US(DROPPED_US)))
                a->left = SAME;
        memcpy(radio_host_last, p, sizeof radio_host_last);
        if (aircon_request(p, host_resp)) {
            host_report_pending = true;
        } else if (p[0] != 0x8F && p[0] != 0x7F && p[0] != 0xF0) { /* the MonsGeek driver over the air */
            memcpy(host_resp, p, 64);
            ry_request(p, host_resp);
            if (p[0] & 0x80) /* GETs get an answer (the radio passes them back as input report 6) */
                host_report_pending = true;
        } else if (p[0] == 0x8F) { /* GET_INFOR, as on USB: the driver reads the device id */
            memset(host_resp, 0, sizeof host_resp);
            host_resp[0] = 0x8F;
            host_resp[1] = (uint8_t)2811u;
            host_resp[2] = (uint8_t)(2811u >> 8);
            host_resp[7] = (uint8_t)FW_VERSION;
            host_resp[8] = (uint8_t)(FW_VERSION >> 8);
            host_report_pending = true;
        } else {
            log_hex("radio: host report", p, 8);
        }
    } else if (type == 0x66 || type == 0xFF) {
        /* stock only sets a "repeat" flag here. Seen right after 0x93: 66 [mode, 2, 1, 0], then the 0x10 status */
        log_hex("radio: busy", &rx[3], len - 1 > 8 ? 8 : len - 1);
    } else {
        uint8_t *o = radio_other[radio_other_n++ % 8u];
        o[0] = type;
        o[1] = len;
        memcpy(&o[2], p, 6);
        log_hex("radio: reply", &rx[1], len + 2 > 16 ? 16 : len + 2);
    }
}

static void read_reply(void)
{
    if (!since(last_read, US(1000)) || !since(last_xfer, US(125)))
        return;
    memset(tx, 0, sizeof(tx));
    tx[0] = 0x09; /* stock: type 9, 0x42 zero bytes, total 0x43 -> 68 with padding (a host report: 2 + 65 + sum) */
    if (xfer(68))
        parse_reply();
    last_read = DWT_CYCCNT;
}

COLD void radio_init(void)
{
    CRM_AHB1EN |= (1u << 0) | (1u << 1) | (1u << 3); /* GPIOA, GPIOB, GPIOD */
    CRM_APB1EN |= 1u << 15;                          /* SPI3 */

    gpio_config(GPIOD, 1u << 2, GPIO_IN, GPIO_PULL_UP, GPIO_DRIVE_MODERATE);
    CS_HIGH();
    gpio_config(GPIOA, 1u << 15, GPIO_OUT, GPIO_PULL_NONE, GPIO_DRIVE_STRONG);
    /* PB3/4/5 = SPI3 SCK/MISO/MOSI, alternate function 6 */
    REG32(GPIOB + 0x20) = (REG32(GPIOB + 0x20) & ~(0xFFFu << 12)) | (6u << 12) | (6u << 16) | (6u << 20);
    gpio_config(GPIOB, (1u << 3) | (1u << 4) | (1u << 5), GPIO_AF, GPIO_PULL_NONE, GPIO_DRIVE_STRONG);

    /* stock spi_init(SPI3, {full duplex, master, /16, MSB, 8 bit, CPOL 0, CPHA 1, soft CS}) */
    SPI3_I2SCTRL &= ~(1u << 11);
    SPI3_CTRL1 = (1u << 9) | (1u << 8) | (3u << 3) | (1u << 2) | (1u << 0);
    SPI3_CTRL2 &= ~((1u << 9) | (1u << 8));
    SPI3_CTRL1 |= 1u << 6;

    /* stock: CS low for 1 ms, then high */
    CS_LOW();
    uint32_t t0 = fw_millis();
    while (fw_millis() - t0 < 2u)
        fw_poll();
    CS_HIGH();
    last_xfer = last_cmd = last_read = last_report = DWT_CYCCNT;
    /* the PAN1080 is not reset with us: after a reflash it is still on its last channel and keeps the host
     * connected. Put it in USB mode, the mode we start in. */
    mode = RADIO_MODE_USB;
    mode_pending = true;
}

void radio_set_mode(uint8_t m)
{
    /* the stock: on every channel switch while its indicator says "pairing" (DAT_20000482 == 2, set from link
     * state 2/4), 0x94 [4] goes out too. Without it the radio went on advertising "FUN68 BT1" after Fn+U */
    if (st.valid && (st.state == RADIO_STATE_PAIRING || st.state == 2))
        cancel_pending = true;
    pair_pending = false;
    battery_sent = 0xFF; /* the stock sends the level again after every channel switch */
    memset(again, 0, sizeof again); /* what went to the last computer is not for the next */
    mode = m;
    mode_pending = true;
    mode_unconfirmed = m != RADIO_MODE_USB;
    mode_tries = 0;
}

void radio_set_battery(uint8_t pct)
{
    battery_pct = pct;
}

bool radio_connected(void)
{
    return mode != RADIO_MODE_USB && st.valid && st.mode == mode && st.state == RADIO_STATE_CONNECTED;
}

uint8_t radio_mode(void)
{
    return mode;
}

COLD void radio_pair(void)
{
    if (mode != RADIO_MODE_USB)
        pair_pending = true;
}

const struct radio_status *radio_get_status(void)
{
    return &st;
}

/* Reports at least this far apart. The stock: 2 / 20 ticks of 125 us. The dongle takes 2000 a second and no more:
 * at the stock's 250 us two of three mouse reports were lost, and one of six key reports in a row (31.12).
 * Bluetooth takes a dozen at the stock's pace, then 200 a second (to a Mac); at 400 a second, a text typed by the
 * firmware itself, a third was lost. So: the first eight as they come, then one in 6 ms, and an answer of the console,
 * 65 bytes, counts as three. */
#define BT_EACH 6u /* ms: the cycles of a clock that goes from 216 to 8 MHz on battery would make 160 ms of it */
static uint32_t bt_busy; /* until then Bluetooth has something to send */

static bool send_report_gap(const uint8_t *d, uint8_t len, uint32_t gap)
{
    bool bt = mode != RADIO_MODE_24G;
    uint32_t now = fw_millis(), queued = bt_busy - now;
    if (queued > 10u * BT_EACH)
        queued = 0; /* a time gone by, be it a month ago: more than ten are never queued */
    if (!since(last_report, gap) || (bt && queued > 7u * BT_EACH) ||
        !send_frame(0x81, d, len))
        return false;
    last_report = DWT_CYCCNT;
    if (bt) /* not for the dongle: it takes ten times as many, and after it Bluetooth stood still for seconds */
        bt_busy = now + queued + (len > 20u ? 3u * BT_EACH : BT_EACH);
    return true;
}

static bool send_report(const uint8_t *d, uint8_t len)
{
    return send_report_gap(d, len, mode == RADIO_MODE_24G ? US(500) : US(2500));
}

static bool send_state(struct again *a, const uint8_t *d, uint8_t len)
{
    if (!send_report(d, len))
        return false;
    memcpy(a->d, d, len);
    a->len = len;
    a->at = last_report;
    a->left = len != 8 && (d[1] | d[2]) ? 0 : mode == RADIO_MODE_24G ? AGAIN : LATER;
    return true;
}

static void send_again(struct again *a)
{
    uint8_t d[8], keys = 0;
    memcpy(d, a->d, 8);
    for (int i = 2; i < 8; i++)
        keys |= d[i];
    if (a->len == 8 && keys) {
        memmove(&d[3], &a->d[2], 5);
        d[2] = a->d[7];
    } else if (!(a->left & 1u)) {
        memset(a->len == 8 ? &d[2] : &d[1], 1, a->len == 8 ? 6 : 1);
    }
    if (!send_report(d, a->len))
        return;
    if (keys)
        memcpy(a->d, d, 8);
    a->at = last_report;
    a->left--;
}

bool radio_send_keyboard(uint8_t mod, const uint8_t keys[6])
{
    uint8_t d[8] = {1, mod, keys[0], keys[1], keys[2], keys[3], keys[4], keys[5]}; /* report 1, no reserved byte */
    return send_state(&again[0], d, 8);
}

/* a media key over the radio, as the stock sends it: 0x81 [3, usage lo, hi] (docs/05-radio.md), report 2 on a
 * Bluetooth host (16-bit consumer usage); 0 = released */
bool radio_send_consumer(uint16_t usage)
{
    uint8_t d[3] = {3, (uint8_t)usage, (uint8_t)(usage >> 8)};
    return send_state(&again[1], d, 3);
}

/* mouse over the radio, the stock layout: 0x81 [0 = mouse, buttons, x lo, x hi, y lo, y hi, wheel, pan]
 * (DAT_20000050..57; the stock's built-in jiggler sends +-50 on x and y, FUN at 0x08011D..). gap_us: our pacing.
 * Buttons and wheel went as 0 until 31.12: clicks and scrolling of mouse keys and macros were lost over Bluetooth.
 * The radio's report 5 as macOS reads it over BLE: 5 buttons, X and Y 16-bit, wheel, AC pan (docs/18-macros.md) */
bool radio_send_mouse(uint8_t btn, int16_t dx, int16_t dy, int8_t wheel, uint32_t gap_us)
{
    uint8_t d[8] = {0, btn, (uint8_t)dx, (uint8_t)((uint16_t)dx >> 8), (uint8_t)dy, (uint8_t)((uint16_t)dy >> 8), (uint8_t)wheel, 0};
    return send_report_gap(d, 8, US(gap_us));
}

static __attribute__((noinline)) void again_task(void)
{
    for (struct again *a = again; a < again + 2; a++) {
        if (a->left >= LATER) {
            if ((a->left == SAME || since(a->at, US(30000))) && send_report(a->d, a->len)) {
                a->at = last_report;
                a->left = 0;
            }
        } else if (a->left && since(a->at, AGAIN_US(a->left))) {
            send_again(a);
        }
    }
}

void radio_task(void)
{
    if (DATA_READY())
        read_reply();
    if (again[0].left | again[1].left)
        again_task();
    /* the answer: input report 6 (0x81 [6, 64 bytes], DAT_200079bf). A Bluetooth host gets it from the radio's vendor
     * collection 0xFF55, the dongle keeps it until it is asked (0xFC). The stock sends some answers as 0x91 too
     * (DAT_200079c0); the dongle never hands those out (tried 31.12), so they only go out for `air ping f` */
    if (host_report_pending && since(last_xfer, US(125))) {
        uint8_t d[65];
        d[0] = 6;
        memcpy(&d[1], host_resp, 64);
        if (send_report(d, 65))
            host_report_pending = false;
    } else if (host_pending && !host_report_pending && since(last_xfer, US(125)) && send_frame(0x91, host_resp, 64)) {
        host_pending = false;
    }

    if (!since(last_cmd, US(10000))) /* stock: commands every 2 ticks of 5 ms */
        return;
    /* the PAN1080 needs ~0.8 s to switch (it stays silent meanwhile): one 0x93, again only if it reports
     * another mode or says nothing for a second. The first version re-sent every 10 ms: 83 frames per switch */
    if (mode_unconfirmed && !mode_pending && since(mode_sent, US(1000000))) {
        /* asked for the channel it is already on, the radio says nothing at all (seen on the keyboard):
         * after two silent seconds take it as there */
        if (mode_tries >= 2) {
            mode_unconfirmed = false;
            if (radio_log)
                cdc_fmt("radio: no answer to 0x93, taking the mode as set\r\n");
        } else {
            mode_pending = true;
        }
    }
    if (cancel_wait && since(cancel_sent, US(500000)))
        cancel_wait = false;
    if (cancel_pending) {
        uint8_t d[1] = {4};
        if (send_frame(0x94, d, 1)) {
            log_hex("radio: stop pairing", d, 1);
            cancel_pending = false;
            cancel_wait = true;
            cancel_sent = last_cmd = DWT_CYCCNT;
        }
    } else if (mode_pending && !cancel_wait) {
        uint8_t d[1] = {mode};
        if (send_frame(0x93, d, 1)) {
            log_hex("radio: set mode", d, 1);
            mode_pending = false;
            mode_tries++;
            mode_sent = last_cmd = DWT_CYCCNT;
        }
    } else if (battery_pct && battery_pct != battery_sent && mode != RADIO_MODE_USB && !mode_unconfirmed &&
               !pair_pending) {
        /* stock: 0x90 [DAT_2000049c] (FUN_08017D..., queued with DAT_200079b8 on channel switches) */
        uint8_t d[1] = {battery_pct};
        if (send_frame(0x90, d, 1)) {
            log_hex("radio: battery", d, 1);
            battery_sent = battery_pct;
            last_cmd = DWT_CYCCNT;
        }
    } else if (pair_pending && !mode_unconfirmed) {
        /* the stock holds 0x94 until the radio confirms the mode (DAT_200079b5 blocks it; 0x66 sets it again):
         * sent 10 ms after 0x93 from USB, the radio answered "busy" and never started pairing */
        uint8_t d[33] = {0};
        uint8_t len;
        if (mode == RADIO_MODE_24G) {
            d[0] = 0; /* stock DAT_2000048C = 0: dongle pairing */
            d[1] = 1;
            len = 2;
        } else {
            /* stock: [2, 9, "FUN68 BTn"] in 33 data bytes; our name comes from the settings page */
            char buf[BT_NAME_BYTES + 4];
            const char *name = settings_bt_name(mode, buf);
            size_t n = strlen(name);
            d[0] = 2;
            d[1] = (uint8_t)n;
            memcpy(&d[2], name, n);
            len = 33;
        }
        if (send_frame(0x94, d, len)) {
            log_hex("radio: pair", d, len > 2 ? 2 + d[1] : len);
            pair_pending = false;
            last_cmd = DWT_CYCCNT;
        }
    }
}
