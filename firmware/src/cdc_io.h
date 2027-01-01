/* Text output to the console: the CDC serial port, and a host that polls it over HID (aircon.h). */
#pragma once
#include <stdint.h>

/* A small printf: libc's would cost 3 KB more. One call with a format is also far smaller than a chain of calls, one a
 * piece (31.12). It knows
 *   %u %d %llu %s %%    as printf
 *   %02X %04X           as printf, any one digit of width
 *   %.1u .. %.9u        a fixed point: v = 1234 with %.2u is 12.34 (printf would print 1234)
 *   %-s                 a string as it stands inside JSON quotes: \ before " and \ (printf: %s)
 * and nothing else. The format is a literal: the build packs it (tools/pack_text.py finds it by the \001). */
#define cdc_fmt(f, ...) cdc_fmt_packed("\001" f, ##__VA_ARGS__)
void cdc_fmt_packed(const char *f, ...) __attribute__((format(printf, 1, 2)));
void cdc_puts(const char *s); /* a string that is not a literal */
void cdc_putu(uint32_t v);
void cdc_flush(void);
