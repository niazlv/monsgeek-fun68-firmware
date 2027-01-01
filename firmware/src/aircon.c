#include "aircon.h"
#include <string.h>
#include "fw.h"

#define OUT_SIZE 6144u /* `stats json` / `cfg json` are ~2.6 KB: a whole answer fits */
#define IN_SIZE 256u
static char out[OUT_SIZE], in[IN_SIZE];
static uint32_t out_w, out_r, in_w, in_r, last_ms;
static uint8_t last_seq = 0xFF, last_resp[64];
static bool have_last;

bool aircon_active(void)
{
    return have_last && fw_millis() - last_ms < 10000u;
}

void aircon_put(char c)
{
    if (!aircon_active() || out_w - out_r >= OUT_SIZE)
        return; /* nobody polls, or the host fell behind: drop */
    out[out_w++ % OUT_SIZE] = c;
}

int aircon_getc(void)
{
    if (in_r == in_w)
        return -1;
    return (uint8_t)in[in_r++ % IN_SIZE];
}

bool aircon_request(const uint8_t req[64], uint8_t resp[64])
{
    if (req[0] != AIRCON_CMD)
        return false;
    last_ms = fw_millis(); /* exactly now: it was `| 1u`, on an even ms one ahead, and all printed in that ms was dropped */
    if (have_last && req[1] == last_seq) { /* a retry: the same answer, the input was taken already */
        memcpy(resp, last_resp, 64);
        return true;
    }
    uint32_t n = req[2] > 61u ? 61u : req[2];
    for (uint32_t i = 0; i < n && in_w - in_r < IN_SIZE; i++)
        in[in_w++ % IN_SIZE] = (char)req[3 + i];
    memset(resp, 0, 64);
    resp[0] = AIRCON_ANS;
    resp[1] = req[1];
    uint32_t m = 0;
    while (m < 61u && out_r != out_w)
        resp[3 + m++] = (uint8_t)out[out_r++ % OUT_SIZE];
    resp[2] = (uint8_t)m;
    memcpy(last_resp, resp, 64);
    last_seq = req[1];
    have_last = true;
    return true;
}
