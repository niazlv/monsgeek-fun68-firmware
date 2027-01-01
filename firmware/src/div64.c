/* 64-bit division for the console and the statistics (nothing on the scan path divides 64 bits): 70 bytes and ~4 us.
 * libgcc's is fast, 930 bytes long with its helpers, and comes along by itself when this file is missing. */
#include <stdint.h>

uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem);

uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *rem)
{
    uint64_t r = 0;
    for (int i = 0; i < 64; i++) { /* n gives its bits from the top, the quotient comes in from below */
        r = r << 1 | n >> 63;
        n <<= 1;
        if (r >= d) {
            r -= d;
            n |= 1u;
        }
    }
    if (rem)
        *rem = r;
    return n;
}
