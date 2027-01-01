/* Macros (macro.h, docs/18-macros.md). */
#include <string.h>
#include "macro.h"
#include "adv.h"
#include "settings.h"
#include "words.h"
#include "cdc_io.h"
#include "fw.h"
#include "guard.h"
#include "radio.h"
#include "tusb.h"

bool macro_live;

/* US layout for `macro N text ...`: HID code of characters 32..126, | 0x80 = with Shift */
static const uint8_t ascii_hid[95] = {
    0x2C, 0x9E, 0xB4, 0xA0, 0xA1, 0xA2, 0xA4, 0x34, 0xA6, 0xA7, 0xA5, 0xAE, 0x36, 0x2D, 0x37, 0x38, 0x27, 0x1E, 0x1F,
    0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0xB3, 0x33, 0xB6, 0x2E, 0xB7, 0xB8, 0x9F, 0x84, 0x85, 0x86, 0x87, 0x88,
    0x89, 0x8A, 0x8B, 0x8C, 0x8D, 0x8E, 0x8F, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0x9B,
    0x9C, 0x9D, 0x2F, 0x31, 0x30, 0xA3, 0xAD, 0x35, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
    0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0xAF, 0xB1, 0xB0, 0xB5};

static const uint8_t *slot(int i) { return (const uint8_t *)(MACRO_PAGE + (uint32_t)i * MACRO_BYTES); }

const uint8_t *macro_data(int i)
{
    if (i < 0 || i >= MACROS)
        return 0;
    const uint8_t *d = slot(i);
    return d[2] == 0xFF || d[2] == 0 ? 0 : d; /* erased flash, or nothing after the repeat count */
}

int macro_write(int i, const uint8_t *data)
{
    static uint8_t page[2048] __attribute__((aligned(4))); /* 8 macros a flash page: read, change one, write */
    if (i < 0 || i >= MACROS)
        return -1;
    uint32_t base = MACRO_PAGE + (uint32_t)(i / 8) * 2048u;
    memcpy(page, (const void *)base, sizeof page);
    memcpy(page + (i % 8) * MACRO_BYTES, data, MACRO_BYTES);
    if (guard_flash_erase_page(base))
        return -2;
    for (uint32_t w = 0; w < sizeof page / 4u; w++)
        if (((const uint32_t *)page)[w] != 0xFFFFFFFFu && guard_flash_program_word(base + 4u * w, ((const uint32_t *)page)[w]))
            return -3;
    return 0;
}

/* one event at d[pos]: code, press or release, the delay after it, and its length; 0 = the end */
static int event(const uint8_t *d, int pos, uint8_t *code, bool *down, uint32_t *delay)
{
    if (pos + 1 >= MACRO_BYTES || !d[pos])
        return 0;
    *code = d[pos];
    uint8_t b = d[pos + 1];
    if (*code == 0xF9) { /* mouse move [F9, delay, dx, dy], delay 0: two more bytes (the app's macroEventToByte) */
        *down = false;
        if (pos + 3 >= MACRO_BYTES)
            return 0;
        if (b) {
            *delay = b;
            return 4;
        }
        if (pos + 5 >= MACRO_BYTES)
            return 0;
        *delay = d[pos + 4] | (uint32_t)d[pos + 5] << 8;
        return 6;
    }
    *down = (b & 0x80) != 0;
    if (b & 0x7F) {
        *delay = b & 0x7Fu;
        return 2;
    }
    if (pos + 3 >= MACRO_BYTES)
        return 0;
    *delay = d[pos + 2] | (uint32_t)d[pos + 3] << 8;
    return 4;
}

bool macro_uses_mouse(int i)
{
    const uint8_t *d = macro_data(i);
    uint8_t code;
    bool down;
    uint32_t delay;
    for (int pos = 2, n; d && (n = event(d, pos, &code, &down, &delay)); pos += n)
        if (code >= 0xF0)
            return true;
    return false;
}

static uint8_t edit[MACRO_BYTES]; /* being written: console or the app */
static int edit_n = -1;

/* ---- playing: one macro at a time ---- */
static int8_t playing = -1;
static uint8_t p_mode, p_mod, p_keys[6], p_btn;
static bool p_down, p_on;
static int p_pos;
static uint16_t p_left;
static uint32_t p_next;

static bool m_wait; /* a mouse report not taken yet (USB busy, radio pacing): the macro waits for it, keeps order */
static int8_t m_dx, m_dy;

static bool mouse_out(void)
{
    if (radio_mode() == RADIO_MODE_USB)
        return !tud_mounted() || (tud_hid_n_ready(1) && tud_hid_n_mouse_report(1, 2, p_btn, m_dx, m_dy, 0, 0));
    return radio_send_mouse(p_btn, m_dx, m_dy, 0, 2500u);
}

static void mouse(int8_t dx, int8_t dy)
{
    m_dx = dx;
    m_dy = dy;
    m_wait = !mouse_out();
}

static void let_go(void)
{
    p_mod = 0;
    memset(p_keys, 0, sizeof p_keys);
    if (p_btn) {
        p_btn = 0;
        mouse(0, 0);
    }
}

void macro_press(int i, int mode, bool down)
{
    const uint8_t *d = macro_data(i);
    if (!d)
        return;
    if (!down) {
        p_down = false; /* "while held" stops at the end of this round */
        return;
    }
    if (playing == i && mode == MACRO_TOGGLE) {
        p_on = !p_on; /* the second press ends it after this round */
        return;
    }
    let_go();
    playing = (int8_t)i;
    p_mode = (uint8_t)mode;
    p_down = p_on = true;
    p_pos = 2;
    p_left = (uint16_t)(d[0] | d[1] << 8);
    p_left = p_left ? p_left : 1u;
    p_next = fw_millis();
    macro_live = true;
}

/* ---- recording (Fn+Q) ---- */
uint8_t macro_rec;
static uint8_t rec_mod, rec_keys[6];
static int rec_pos, rec_prev;
static uint32_t rec_t;

void macro_rec_toggle(void)
{
    if (macro_rec == REC_OFF) {
        memset(edit, 0, MACRO_BYTES);
        edit[0] = 1;
        edit_n = -1;
        rec_pos = 2;
        rec_prev = -1;
        rec_mod = 0;
        memset(rec_keys, 0, sizeof rec_keys);
        macro_rec = REC_ON;
    } else {
        if (rec_prev >= 0 && !(edit[rec_prev + 1] & 0x7F) && rec_prev + 2 == rec_pos)
            edit[rec_prev + 1] |= 1; /* the last event's delay: 1 ms (0 would read as the long form) */
        macro_rec = macro_rec == REC_ON ? REC_BIND : REC_OFF;
    }
    rec_t = fw_millis();
}

static void rec_event(uint8_t code, bool down)
{
    uint32_t now = fw_millis();
    if (rec_prev >= 0) { /* the delay after the previous event, now that it is known */
        uint32_t d = now - rec_t;
        d = d < 1u ? 1u : d > 65535u ? 65535u : d;
        if (d <= 127u) {
            edit[rec_prev + 1] |= (uint8_t)d;
        } else {
            edit[rec_pos++] = (uint8_t)d;
            edit[rec_pos++] = (uint8_t)(d >> 8);
        }
    }
    if (rec_pos + 2 + 2 + 4 > MACRO_BYTES) { /* full: room for a long delay and the end mark */
        macro_rec_toggle();
        return;
    }
    rec_prev = rec_pos;
    edit[rec_pos++] = code;
    edit[rec_pos++] = down ? 0x80 : 0;
    rec_t = now;
}

void macro_rec_report(uint8_t mod, const uint8_t *keys)
{
    for (int i = 0; i < 8; i++)
        if ((mod ^ rec_mod) & (1u << i))
            rec_event((uint8_t)(0xE0 + i), mod & (1u << i));
    rec_mod = mod;
    for (int pass = 0; pass < 2; pass++) /* releases first, then presses */
        for (int j = 0; j < 6; j++) {
            uint8_t c = pass ? keys[j] : rec_keys[j];
            const uint8_t *other = pass ? rec_keys : keys;
            if (c && !memchr(other, c, 6))
                rec_event(c, pass == 1);
        }
    memcpy(rec_keys, keys, 6);
}

int macro_rec_bind(int k, bool fn)
{
    macro_rec = REC_OFF;
    uint8_t *f = &settings.fnmap[k];
    struct adv_key *a = &settings.adv[k];
    int slot = fn ? (*f >= MACRO_FN ? (int)(*f - MACRO_FN) : -1) : a->type == ADV_MACRO ? (int)a->a : -1;
    if (!edit[2]) { /* nothing recorded: the key is itself again */
        if (fn && slot >= 0)
            *f = 0;
        else if (!fn && slot >= 0)
            a->type = ADV_NONE;
    } else {
        for (int i = 0; i < MACROS && slot < 0; i++)
            if (!macro_data(i))
                slot = i;
        if (slot < 0 || macro_write(slot, edit))
            return -1;
        if (fn) {
            *f = (uint8_t)(MACRO_FN + slot);
        } else {
            memset(a, 0, sizeof *a);
            a->type = ADV_MACRO;
            a->a = (uint8_t)slot;
        }
    }
    adv_reset();
    settings_save();
    return 0;
}

static int8_t ry_save = -1;
static uint32_t ry_save_at;

void macro_ry_get(const uint8_t *req, uint8_t *resp)
{
    const uint8_t *d = macro_data(req[1]);
    memset(resp, 0, 64);
    if (d && req[2] < 4)
        memcpy(resp, d + req[2] * 64u, 64);
}

void macro_ry_set(const uint8_t *req)
{
    if (req[1] >= MACROS || req[2] > 4)
        return;
    if (req[2] == 0 || edit_n != req[1]) { /* a new macro: the app sends only its non-empty chunks */
        memset(edit, 0, MACRO_BYTES);
        edit_n = req[1];
    }
    for (uint32_t j = 0; j < req[3] && j < 56u && req[2] * 56u + j < MACRO_BYTES; j++)
        edit[req[2] * 56u + j] = req[8 + j];
    if (req[4]) { /* the last chunk: to flash in the main loop, not inside the USB request */
        ry_save = (int8_t)req[1];
        ry_save_at = fw_millis() + 20u;
    }
}

void macro_task(uint32_t now)
{
    if (macro_rec && now - rec_t > (macro_rec == REC_ON ? 60000u : 15000u))
        macro_rec = REC_OFF; /* forgotten: nothing typed for a minute, or no key chosen in 15 s */
    if (ry_save >= 0 && (int32_t)(now - ry_save_at) >= 0) {
        if (playing == ry_save) {
            playing = -1;
            let_go();
            macro_live = false;
        }
        macro_write(ry_save, edit);
        ry_save = -1;
        edit_n = -1;
        fw_settings_changed();
    }
    if (m_wait) { /* the mouse report from before first */
        m_wait = !mouse_out();
        if (m_wait)
            return;
    }
    for (int guard = 0; playing >= 0 && !m_wait && guard < 32 && (int32_t)(now - p_next) >= 0; guard++) {
        const uint8_t *d = macro_data(playing);
        uint8_t code;
        bool down;
        uint32_t delay;
        int n = d ? event(d, p_pos, &code, &down, &delay) : 0;
        if (!n) { /* a round is over: again, or done */
            let_go();
            bool again = p_mode == MACRO_HOLD ? p_down : p_mode == MACRO_TOGGLE ? p_on : --p_left > 0;
            if (!again || !d) {
                playing = -1;
                macro_live = false;
                return;
            }
            p_pos = 2;
            p_next = now + 10u; /* a breath between rounds, so the computer sees the keys come up */
            return;
        }
        if (code == 0xF9) {
            mouse((int8_t)d[p_pos + 2], (int8_t)d[p_pos + 3]);
        } else if (code >= 0xF0 && code <= 0xF4) {
            uint8_t bit = (uint8_t)(1u << (code - 0xF0));
            p_btn = down ? p_btn | bit : p_btn & (uint8_t)~bit;
            mouse(0, 0);
        } else if (code >= 0xE0 && code <= 0xE7) {
            uint8_t bit = (uint8_t)(1u << (code - 0xE0));
            p_mod = down ? p_mod | bit : p_mod & (uint8_t)~bit;
        } else {
            for (int j = 0; j < 6; j++)
                if (p_keys[j] == code)
                    p_keys[j] = 0;
            for (int j = 0; down && j < 6; j++)
                if (!p_keys[j]) {
                    p_keys[j] = code;
                    break;
                }
        }
        p_pos += n;
        if (radio_mode() != RADIO_MODE_USB && delay < 20u)
            delay = 20u; /* over the air: each state at least 20 ms, a Bluetooth connection interval or more, so the
                            radio has it in hand before the next one (we cannot see whether it queues) */
        p_next = now + delay;
    }
}

int macro_codes(uint8_t *mod, uint8_t *keys, int n, int max)
{
    *mod |= p_mod;
    for (int j = 0; j < 6 && n < max; j++)
        if (p_keys[j])
            keys[n++] = p_keys[j];
    return n;
}

/* ---- console: macro | macro N | macro N clear | macro N text ... | macro N repeat R | macro N put OFF HEX ---- */

static int hexv(char c) { return c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1; }

static void load(int i)
{
    if (edit_n == i)
        return;
    const uint8_t *d = macro_data(i);
    if (d)
        memcpy(edit, d, MACRO_BYTES);
    else
        memset(edit, 0, MACRO_BYTES);
    edit_n = i;
}

static void put_info(int i)
{
    const uint8_t *d = macro_data(i);
    uint8_t code;
    bool down;
    uint32_t delay;
    int events = 0, pos = 2, n;
    while (d && (n = event(d, pos, &code, &down, &delay))) {
        events++;
        pos += n;
    }
    cdc_fmt("macro %u%s", i, d ? ": " : ": empty\r\n");
    if (!d)
        return;
    cdc_fmt("%u events, %u%s", events, d[0] | (uint32_t)d[1] << 8, macro_uses_mouse(i) ? " times, mouse " : " times ");
    for (int j = 0; j < pos + 4 && j < MACRO_BYTES; j++)
        cdc_fmt("%02X", d[j]);
    cdc_fmt("\r\n");
}

void macro_command(const char *a)
{
    while (*a == ' ')
        a++;
    if (!*a) {
        for (int i = 0; i < MACROS; i++)
            if (macro_data(i))
                put_info(i);
        cdc_fmt("ok\r\n");
        return;
    }
    if (!strcmp(a, "json")) { /* keytrace: {"macros":[{"n":N,"hex":"..."}]}, the bytes up to the end mark */
        cdc_fmt("{\"macros\":[");
        for (int i = 0, first = 1; i < MACROS; i++) {
            const uint8_t *d = macro_data(i);
            if (!d)
                continue;
            uint8_t code;
            bool down;
            uint32_t delay;
            int pos = 2, n;
            while ((n = event(d, pos, &code, &down, &delay)))
                pos += n;
            cdc_fmt("%s{\"n\":%u,\"hex\":\"", first ? "" : ",", i);
            first = 0;
            for (int j = 0; j < pos; j++)
                cdc_fmt("%02X", d[j]);
            cdc_fmt("\"}");
        }
        cdc_fmt("]}\r\nok\r\n");
        return;
    }
    uint32_t n;
    a = take_num(a, &n);
    int i = (int)n;
    while (*a == ' ')
        a++;
    if (n >= MACROS) {
        cdc_fmt("error usage: macro [N [clear | text TEXT | repeat R | put OFF HEX | save | play]] (N 0..15)\r\n");
        return;
    }
    if (!*a) {
        put_info(i);
        cdc_fmt("ok\r\n");
        return;
    }
    load(i);
    if (!strcmp(a, "clear")) {
        memset(edit, 0, MACRO_BYTES);
    } else if (!strncmp(a, "text ", 5)) { /* each character pressed and released, 10 ms apart; Shift when needed */
        int pos = 2;
        memset(edit + 2, 0, MACRO_BYTES - 2);
        for (const char *t = a + 5; *t && pos + 8 < MACRO_BYTES - 4; t++) {
            if (*t < 32 || *t > 126)
                continue;
            uint8_t h = ascii_hid[*t - 32], code = h & 0x7Fu;
            if (h & 0x80) {
                edit[pos++] = 0xE1;
                edit[pos++] = 0x80 | 2;
            }
            edit[pos++] = code;
            edit[pos++] = 0x80 | 10;
            edit[pos++] = code;
            edit[pos++] = 10;
            if (h & 0x80) {
                edit[pos++] = 0xE1;
                edit[pos++] = 2;
            }
        }
        if (!edit[0] && !edit[1])
            edit[0] = 1;
    } else if (!strncmp(a, "repeat ", 7)) {
        uint32_t r;
        take_num(a + 7, &r);
        edit[0] = (uint8_t)r;
        edit[1] = (uint8_t)(r >> 8);
    } else if (!strncmp(a, "put ", 4)) { /* raw bytes at an offset (tools, the app): then `macro N save` */
        uint32_t off;
        const char *t = take_num(a + 4, &off);
        while (*t == ' ')
            t++;
        for (; hexv(t[0]) >= 0 && hexv(t[1]) >= 0 && off < MACRO_BYTES; t += 2)
            edit[off++] = (uint8_t)(hexv(t[0]) << 4 | hexv(t[1]));
        cdc_fmt("ok\r\n");
        return;
    } else if (!strcmp(a, "play")) { /* for real (with `sim on`: printed instead) */
        macro_press(i, MACRO_ONCE, true);
        cdc_fmt("ok\r\n");
        return;
    } else if (strcmp(a, "save")) {
        cdc_fmt("error usage: macro [N [clear | text TEXT | repeat R | put OFF HEX | save | play]] (N 0..15)\r\n");
        return;
    }
    if (playing == i) {
        playing = -1;
        let_go();
        macro_live = false;
    }
    if (macro_write(i, edit))
        cdc_fmt("error flash write failed\r\n");
    edit_n = -1;
    fw_settings_changed(); /* what the keyboard shows to the computer may change */
    put_info(i);
    cdc_fmt("ok\r\n");
}
