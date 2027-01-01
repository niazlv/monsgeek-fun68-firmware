#include "cdc_io.h"
#include <stdarg.h>
#include <stdbool.h>
#include "aircon.h"
#include "guard.h"
#include "text_dict.h"
#include "tusb.h"

struct out { /* on its way out: a block at a time, the way to USB costs as much for one character as for sixty */
    int n;
    char buf[64];
};

static void send(struct out *o)
{
    const char *s = o->buf;
    uint32_t n = (uint32_t)o->n;
    o->n = 0;
    for (uint32_t i = 0; i < n; i++)
        aircon_put(s[i]); /* also to a host that reads the console over HID (Bluetooth, keytrace) */
    /* No VBUS sense on the board: after the cable is pulled, TinyUSB still thinks the terminal is there, and a full
     * buffer would spin 2000 times per block. The bus is suspended 3 ms after the last frame: stay quiet then. */
    if (!tud_cdc_connected() || tud_suspended())
        return;
    /* Buffer full: let USB send (bounded), keep the watchdog fed meanwhile. */
    for (int i = 0; i < 2000; i++) {
        uint32_t done = tud_cdc_write(s, n);
        s += done;
        n -= done;
        if (!n)
            return;
        if (done)
            i = 0;
        tud_cdc_write_flush();
        tud_task();
        guard_feed();
    }
}

static inline void put_char(struct out *o, char c)
{
    o->buf[o->n++] = c;
    if (o->n == (int)sizeof o->buf)
        send(o);
}

void cdc_puts(const char *s)
{
    struct out o;
    o.n = 0;
    while (*s)
        put_char(&o, *s++);
    send(&o);
}

static void put_num(struct out *o, uint32_t v, int least, int point) /* at least so many digits; a point before the last `point` */
{
    char buf[12];
    int i = 0;
    for (; v || i < least; v /= 10u)
        buf[i++] = (char)('0' + v % 10u);
    while (i) {
        if (i == point)
            put_char(o, '.');
        put_char(o, buf[--i]);
    }
}

void cdc_putu(uint32_t v)
{
    cdc_fmt("%u", v);
}

struct text { /* a packed text being read: what is still to come of the pairs it is in */
    const uint8_t *at;
    int n;
    uint8_t rest[TEXT_DEPTH];
};

static char next(struct text *t)
{
    uint8_t c = t->n ? t->rest[--t->n] : *t->at++;
    while (c & 0x80u) {
        const uint8_t *pair = text_dict[c & 0x7Fu];
        t->rest[t->n++] = pair[1];
        c = pair[0];
    }
    return (char)c;
}

void cdc_fmt_packed(const char *f, ...)
{
    struct text t = {.at = (const uint8_t *)((uintptr_t)f | 0x08000000u), .n = 0}; /* pack_text.py gives the low half */
    struct out o;
    o.n = 0;
    va_list ap;
    va_start(ap, f);
    for (char c; (c = next(&t)) != 0;) {
        if (c != '%') {
            put_char(&o, c);
            continue;
        }
        int n = 0; /* the digit: width of %02X, places of %.2u */
        bool json = false;
        while ((c = next(&t)) == '-' || c == '.' || (c >= '0' && c <= '9')) {
            if (c == '-')
                json = true;
            else if (c != '.')
                n = c - '0';
        }
        if (c == 's') {
            for (const char *s = va_arg(ap, const char *); *s; s++) {
                if (json && (*s == '"' || *s == '\\'))
                    put_char(&o, '\\');
                put_char(&o, *s);
            }
        } else if (c == 'l') { /* %llu */
            next(&t);
            next(&t);
            uint64_t v = va_arg(ap, uint64_t), high = v / 1000000000u; /* below 4e18: 18 digits */
            if (high)
                put_num(&o, (uint32_t)high, 1, 0);
            put_num(&o, (uint32_t)(v - high * 1000000000u), high ? 9 : 1, 0);
        } else if (c == '%') {
            put_char(&o, c);
        } else {
            uint32_t v = va_arg(ap, uint32_t);
            if (c == 'X') {
                while (n--)
                    put_char(&o, "0123456789ABCDEF"[(v >> (4 * n)) & 0xFu]);
            } else {
                if (c == 'd' && (int32_t)v < 0) {
                    put_char(&o, '-');
                    v = -v;
                }
                put_num(&o, v, n + 1, n);
            }
        }
    }
    va_end(ap);
    send(&o);
}

void cdc_flush(void)
{
    if (tud_cdc_connected() && !tud_suspended())
        tud_cdc_write_flush();
}
