#include "typing.h"
#include <string.h>
#include "cdc_io.h"
#include "fw.h"
#include "guard.h"
#include "keyboard.h"
#include "settings.h"
#include "words.h"

bool typing_stream;
static uint32_t press_ms[AKEYS];
static uint8_t press_code[AKEYS];
static uint16_t last_peak[AKEYS];
static uint32_t last_rel_ms[AKEYS];
static uint32_t first_ms, last_ms;
static uint32_t last_text_ms;

/* the keys typed lately, to know which one a Backspace takes away */
#define STACK 32
static int8_t stack[STACK];
static int sp;
static uint8_t mods;          /* Ctrl, Alt, Gui held: a shortcut, not text */
static int last_erased = -1, erase_run;
static uint32_t erase_events; /* Backspace that took a known key back (the lighting flashes it) */
#define PAIRS 32

/* what survives a restart: kept in flash, two pages in turn (docs/10-typing.md) */
#define STATS_PAGE_A 0x0803E000u /* the stock keeps nothing above 0x08037FFF, the bootloader erases below 0x08028000 */
#define STATS_PAGE_B 0x0803E800u
#define STATS_MAGIC 0x54383646u  /* "F68T" */
#define STATS_VERSION 1u
static struct saved {
    uint32_t magic, seq;
    uint16_t version, size;
    uint32_t saves;
    uint32_t n_press[AKEYS], n_bottom[AKEYS], n_erased[AKEYS];
    uint64_t peak_sum[AKEYS];
    uint64_t work_uj, needed_uj, down_um, over_um;
    uint32_t chars, erased_total, active_ms, span_s;
    uint32_t npairs, reserved;
    struct { int8_t from, to; uint16_t n; } pairs[PAIRS]; /* erased `from`, then typed `to` */
} S;
static bool dirty;
static uint32_t saved_ms, span_from;

/* spring work from the top to x um, microjoules: F = 25 gf + 7.5 gf/mm * x (Akko), W = 25 x + 7.5 x^2 / 2 (gf mm),
 * 1 gf mm = 9.80665 uJ. x = 3.6 mm -> 1.36 mJ; x = 2.0 mm -> 0.64 mJ */
static uint32_t work(uint32_t x)
{
    uint64_t n = 100000ull * x + 15ull * x * x;
    return (uint32_t)(n * 21565051ull >> 43); /* = n * 980665 / 4e11 to the last digit for x up to 16.8 mm */
}

static bool is_text(uint8_t c)
{
    return (c >= 0x04 && c <= 0x27) || (c >= 0x2B && c <= 0x38) || c == 0x28; /* letters digits Tab space punct Enter */
}

static void pair(int from, int to)
{
    for (uint32_t i = 0; i < S.npairs; i++)
        if (S.pairs[i].from == from && S.pairs[i].to == to) {
            S.pairs[i].n++;
            return;
        }
    if (S.npairs < PAIRS) {
        S.pairs[S.npairs].from = (int8_t)from;
        S.pairs[S.npairs].to = (int8_t)to;
        S.pairs[S.npairs].n = 1;
        S.npairs++;
    }
}

void typing_key(int k, uint8_t code, bool down, bool fn)
{
    if (keyboard_sim) { /* the virtual finger is no typing: nothing is counted, only its K lines below */
        if (down && k >= 0 && k < AKEYS) {
            press_ms[k] = fw_millis();
            press_code[k] = code;
        }
        return;
    }
    static const uint8_t mod_code[] = {0xE0, 0xE2, 0xE3, 0xE4, 0xE6, 0xE7}; /* not Shift */
    for (int i = 0; i < 6; i++)
        if (code == mod_code[i]) {
            mods = down ? (uint8_t)(mods | (1u << i)) : (uint8_t)(mods & ~(1u << i));
            return;
        }
    if (!down || k < 0 || k >= AKEYS)
        return;
    uint32_t now = fw_millis();
    press_ms[k] = now;
    press_code[k] = code;
    if (fn || mods)
        return;
    if (code == 0x2A) { /* Backspace: the last typed key was a mistake */
        S.erased_total++;
        if (sp > 0) {
            last_erased = stack[--sp];
            S.n_erased[last_erased]++;
            erase_events++;
        } else {
            last_erased = -1;
        }
        erase_run++;
    } else if (is_text(code)) {
        if (erase_run == 1 && last_erased >= 0 && last_erased != k)
            pair(last_erased, k); /* one key taken back and another typed: what was meant */
        erase_run = 0;
        S.chars++;
        if (sp == STACK) {
            memmove(stack, stack + 1, STACK - 1);
            sp--;
        }
        stack[sp++] = (int8_t)k;
    } else if (code >= 0x49 && code <= 0x52) { /* Insert Home PgUp Delete End PgDn arrows: the cursor moved */
        sp = 0;
        erase_run = 0;
        return;
    } else {
        return;
    }
    dirty = true;
    if (last_text_ms && now - last_text_ms < 2000u) /* pauses over 2 s are not typing time */
        S.active_ms += now - last_text_ms;
    last_text_ms = now;
}

void typing_on_release(int k, uint32_t peak, uint32_t typed_at)
{
    if (k < 0 || k >= AKEYS)
        return;
    uint32_t now = fw_millis();
    if (keyboard_sim)
        goto stream;
    if (!first_ms) {
        first_ms = now | 1u; /* only a sign that there was a press */
        span_from = now;     /* not one ahead of last_ms: a lone press then counted as 2^32 ms, 50 days */
    }
    last_ms = now;
    dirty = true;
    S.n_press[k]++;
    last_peak[k] = (uint16_t)peak;
    last_rel_ms[k] = now;
    if (peak >= TYPING_BOTTOM_UM)
        S.n_bottom[k]++;
    S.peak_sum[k] += peak;
    S.down_um += peak;
    S.over_um += peak > typed_at ? peak - typed_at : 0;
    S.work_uj += work(peak);
    S.needed_uj += work(peak < typed_at ? peak : typed_at);
stream:
    if (typing_stream) { /* for the app: K {"k":"A","c":4,"p":3412,"a":2000,"h":95,"t":123456} */
        cdc_fmt("K {\"k\":\"%-s\",\"c\":%u,\"p\":%u,\"a\":%u,\"h\":%u,\"t\":%u}\r\n", akey_name(k), press_code[k], peak,
                typed_at, now - press_ms[k], now);
        cdc_flush();
    }
}

uint32_t typing_presses(int k) { return S.n_press[k]; }
int typing_erased_key(uint32_t *events)
{
    *events = erase_events;
    return last_erased;
}
uint32_t typing_last_peak(int k, uint32_t *released_ms)
{
    *released_ms = last_rel_ms[k];
    return last_peak[k];
}
uint32_t typing_bottoms(int k) { return S.n_bottom[k]; }
uint32_t typing_erased(int k) { return S.n_erased[k]; }

void typing_reset(void)
{
    uint32_t seq = S.seq, saves = S.saves;
    memset(&S, 0, sizeof S);
    S.seq = seq;
    S.saves = saves;
    first_ms = last_ms = last_text_ms = span_from = 0;
    sp = erase_run = 0;
    last_erased = -1;
    dirty = true;
    typing_save();
}

/* ---- flash: the struct, then its CRC-32; the newer of the two pages wins ---- */
static const struct saved *valid(uint32_t page)
{
    const struct saved *f = (const struct saved *)page;
    if (f->magic != STATS_MAGIC || f->size < 64u || f->size > sizeof S || (f->size & 3u))
        return 0;
    uint32_t stored = *(const uint32_t *)(page + f->size);
    return crc32((const uint8_t *)page, f->size) == stored ? f : 0;
}

void typing_load(void)
{
    const struct saved *a = valid(STATS_PAGE_A), *b = valid(STATS_PAGE_B), *f = a;
    if (!f || (b && (int32_t)(b->seq - a->seq) > 0))
        f = b;
    memset(&S, 0, sizeof S);
    if (f)
        memcpy(&S, f, f->size); /* an older, shorter layout: the new fields stay zero */
    last_erased = -1;
}

int typing_save(void)
{
    _Static_assert(sizeof(struct saved) % 4 == 0 && sizeof(struct saved) + 4 <= 2048, "one page");
    if (first_ms) { /* the time between the first and last press of this session, carried into the total */
        S.span_s += (last_ms - span_from) / 1000u;
        span_from = last_ms;
    }
    S.magic = STATS_MAGIC;
    S.version = STATS_VERSION;
    S.size = sizeof S;
    S.seq++;
    S.saves++;
    uint32_t page = (S.seq & 1u) ? STATS_PAGE_B : STATS_PAGE_A, crc = crc32((const uint8_t *)&S, sizeof S);
    const uint32_t *w = (const uint32_t *)&S;
    if (guard_flash_erase_page(page))
        return -1;
    for (uint32_t i = 0; i < sizeof S / 4u; i++)
        if (guard_flash_program_word(page + 4u * i, w[i]))
            return -2;
    if (guard_flash_program_word(page + sizeof S, crc) || !valid(page))
        return -3;
    dirty = false;
    saved_ms = fw_millis();
    return 0;
}

void typing_task(uint32_t now)
{
    /* every 10 minutes while there is something new, and only after 3 s without typing: erasing a page stops the
     * code in flash for a few ms, better not in the middle of a word */
    if (dirty && now - saved_ms >= 600000u && now - last_ms >= 3000u && now - last_text_ms >= 3000u)
        typing_save();
}

void typing_save_if_dirty(void)
{
    if (dirty)
        typing_save();
}

static const char *name_of(int k)
{
    return k >= 0 ? akey_name(k) : "?";
}

void typing_print(void)
{
    uint32_t p = 0, b = 0;
    for (int k = 0; k < AKEYS; k++) {
        p += S.n_press[k];
        b += S.n_bottom[k];
    }
    cdc_fmt("typing since reset (kept in flash, saved %u times): %u presses; down to the bottom %u %%, mean depth "
            "%.1u mm\r\nspeed %u", S.saves, p, p ? b * 100u / p : 0, (p ? (uint32_t)(S.down_um / p) : 0) / 100u,
            S.active_ms ? (uint32_t)((uint64_t)S.chars * 12000u / S.active_ms) : 0); /* (chars / 5) per minute */
    cdc_fmt(" words/min (%u chars/min over %u s of typing), erased %u of %u (%u %%)\r\nthe keys travelled %.2u m down,"
            " of it %.2u m past the point where they typed; spring work %u mJ, stopping at the point would take %u mJ "
            "(%u %% past the point)\r\n", S.active_ms ? (uint32_t)((uint64_t)S.chars * 60000u / S.active_ms) : 0,
            S.active_ms / 1000u, S.erased_total, S.chars, S.chars ? S.erased_total * 100u / S.chars : 0,
            (uint32_t)(S.down_um / 10000u), (uint32_t)(S.over_um / 10000u), (uint32_t)(S.work_uj / 1000u),
            (uint32_t)(S.needed_uj / 1000u),
            S.work_uj ? (uint32_t)((S.work_uj - S.needed_uj) / (S.work_uj / 100u + 1u)) : 0);
    bool used[AKEYS];
    for (int list = 0; list < 3; list++) {
        memset(used, 0, sizeof used);
        cdc_puts(word_at("most pressed:\0\r\nbottomed out most often:\0\r\nerased most often:\0", list));
        for (int r = 0; r < 5; r++) {
            int best = -1;
            for (int k = 0; k < AKEYS; k++) {
                if (used[k] || !S.n_press[k] || (list && S.n_press[k] < 10u))
                    continue;
                uint32_t v = list == 0 ? S.n_press[k] : list == 1 ? S.n_bottom[k] : S.n_erased[k];
                uint32_t bv = best < 0 ? 0 : list == 0 ? S.n_press[best] : list == 1 ? S.n_bottom[best] : S.n_erased[best];
                if (best < 0 || (list == 0 ? v > bv : v * S.n_press[best] > bv * S.n_press[k]))
                    best = k;
            }
            if (best < 0 || (list == 2 && !S.n_erased[best]))
                break;
            used[best] = true;
            cdc_fmt(" %s ", name_of(best));
            if (list == 0) {
                cdc_fmt("%u", S.n_press[best]);
            } else {
                cdc_fmt("%u%%", (list == 1 ? S.n_bottom[best] : S.n_erased[best]) * 100u / S.n_press[best]);
            }
        }
    }
    cdc_fmt("\r\nerased, then typed instead:");
    bool shown[PAIRS] = {false};
    for (int r = 0; r < 6; r++) {
        int best = -1;
        for (uint32_t i = 0; i < S.npairs; i++)
            if (!shown[i] && (best < 0 || S.pairs[i].n > S.pairs[best].n))
                best = (int)i;
        if (best < 0)
            break;
        shown[best] = true;
        cdc_fmt(" %s->%s %u", name_of(S.pairs[best].from), name_of(S.pairs[best].to), S.pairs[best].n);
    }
    cdc_fmt("\r\n");
}

/* one line for the app: {"v":1,"keys":[["A",presses,bottoms,erased,mean_um,g,c],...],...} */
void typing_json(void)
{
    cdc_fmt("{\"v\":1,\"keys\":[");
    for (int k = 0; k < AKEYS; k++) {
        cdc_fmt("%s\"%-s\",%u,%u,%u,%u,%u,%u]", k ? ",[" : "[", name_of(k), S.n_press[k], S.n_bottom[k], S.n_erased[k],
                S.n_press[k] ? (uint32_t)(S.peak_sum[k] / S.n_press[k]) : 0, akey_group(k), akey_pos(k));
        if ((k & 7) == 7)
            cdc_flush();
    }
    cdc_fmt("],\"chars\":%u,\"erased\":%u,\"active_ms\":%u", S.chars, S.erased_total, S.active_ms);
    uint32_t span = S.span_s + (first_ms ? (last_ms - span_from) / 1000u : 0);
    cdc_fmt(",\"span_ms\":%llu,\"span_s\":%u,\"saves\":%u,\"work_uj\":%llu,\"needed_uj\":%llu,\"down_um\":%llu,"
            "\"over_um\":%llu,\"bottom_um\":%u,\"pairs\":[", (uint64_t)span * 1000u, span, S.saves, S.work_uj,
            S.needed_uj, S.down_um, S.over_um, TYPING_BOTTOM_UM);
    for (uint32_t i = 0; i < S.npairs; i++) {
        cdc_fmt("%s\"%-s\",\"%-s\",%u]", i ? ",[" : "[", name_of(S.pairs[i].from), name_of(S.pairs[i].to),
                S.pairs[i].n);
    }
    cdc_fmt("]}\r\n");
    cdc_flush();
}
