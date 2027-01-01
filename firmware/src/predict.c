#include "predict.h"
#include <string.h>
#include "fw.h"
#include "predict_tables.h"

#define HIST 16
#define BALANCE_MAX 300 /* a new layout is seen after 5 letters, not 9; 200: 4, but the guesses start to suffer */
static uint8_t hist[HIST]; /* keys as symbols, runs of boundaries collapsed, newest last; as_lang: as English reads it */
static uint8_t hn;
static int balance; /* decayed cost of the recent keys in English minus Russian: above 0 = Russian is likelier */
static int lang;
static uint8_t best[4]; /* the guess for the keys in hist in best_lang, best first; worked out when first asked for */
static int best_lang = -1;
static uint8_t best_sure; /* PRED_SURE_* of best[0] */
static int forced = -1;   /* the language text.c works out word by word, -1 = our own */
static uint8_t mods; /* Ctrl, Alt, Gui held: shortcuts are not text */
static uint32_t last_ms;
static uint32_t st_n[2], st_1[2], st_4[2]; /* live: keys typed, of them the top guess, among the 4 shown */

static const uint8_t extra_code[6] = {0x2F, 0x30, 0x33, 0x34, 0x36, 0x37}; /* [ ] ; ' , . = symbols 27..32 */
/* Russian letter of each physical key, in the order A..Z, then [ ] ; ' , . (ЙЦУКЕН) */
static const char ru_letter[32][3] = {
    "ф", "и", "с", "в", "у", "а", "п", "р", "ш", "о", "л", "д", "ь", "т", "щ", "з",
    "й", "к", "ы", "е", "г", "м", "ц", "ч", "н", "я", "х", "ъ", "ж", "э", "б", "ю"};
static const char en_letter[32][2] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p",
    "q", "r", "s", "t", "u", "v", "w", "x", "y", "z", "[", "]", ";", "'", ",", "."};

static int sym_of(uint8_t code) /* 1..32, 0 = a boundary key */
{
    if (code >= 0x04 && code <= 0x1D)
        return code - 0x04 + 1;
    for (int i = 0; i < 6; i++)
        if (code == extra_code[i])
            return 27 + i;
    return 0;
}

static uint8_t code_of(int sym)
{
    return sym == 0 ? 0x2C : sym <= 26 ? (uint8_t)(0x04 + sym - 1) : extra_code[sym - 27];
}

static int as_lang(int s, int L)
{
    return L == PRED_EN && s >= 27 ? 0 : s; /* [ ] ; ' , . are punctuation in English */
}

void predict_reset(void)
{
    predict_task();
    hn = 0;
    balance = 0;
    best_lang = -1;
    memset(st_n, 0, sizeof st_n);
    memset(st_1, 0, sizeof st_1);
    memset(st_4, 0, sizeof st_4);
}

/* ---- the context tree (tools/gen_predict.py): a node = the last 1..PRED_DEPTH symbols, its children = one more symbol
 * further back, written depth first as a bit stream, one piece per last symbol ---- */
/* 25 bits or more from bit `at` on, from the top of the word; the streams end with 3 spare bytes for it */
static inline uint32_t peek(const uint8_t *bits, uint32_t at)
{
    uint32_t w;
    memcpy(&w, bits + (at >> 3), 4);
    return __builtin_bswap32(w) << (at & 7u);
}

/* reads one canonical prefix code, at most 12 bits; the shorter codes go to the smaller values, so the number of codes
 * per length is all of it */
static inline uint32_t token(const uint8_t *bits, uint32_t *at, const uint8_t *per_len)
{
    uint32_t w = peek(bits, *at), code = 0, value = 0; /* code: counted from the first code of this length */
    for (;;) {
        code = code * 2u + (w >> 31);
        w <<= 1;
        ++*at;
        uint32_t n = *per_len++;
        if (code < n)
            return value + code;
        value += n;
        code -= n;
    }
}

/* the 4 likeliest next symbols of layout L after the history. The longest context in the tree wins. A node stores its 4
 * guesses as places in the list left by the shorter contexts: theirs first, then the letters by frequency */
static uint8_t guess(int L, uint8_t out[4]) /* returns how sure the 1st guess is: PRED_SURE_* */
{
    uint8_t ctx[PRED_DEPTH], list[PRED_SYMS], at[PRED_DEPTH + 1]; /* at: the child being read at each depth */
    int n = 0;
    memset(ctx, 0, sizeof ctx);
    for (int i = hn - 1; i >= 0 && n < PRED_DEPTH; i--) { /* newest first */
        int s = as_lang(hist[i], L);
        if (s || !n || ctx[n - 1])
            ctx[n++] = (uint8_t)s;
    }
    const uint8_t *order = pred_order[L];
    memcpy(list, order, sizeof list);
    const uint8_t *bits = pred_bits[L];
    uint32_t bit = pred_start[L][ctx[0]];
    uint32_t sure = 0;
    int depth = 0, found = 0, want = 0; /* found: symbols of ctx followed so far; want: the place of the next one */
    at[0] = 0;
    for (;;) {
        uint8_t r[4];
        for (int q = 0; q < 4; q++)
            r[q] = (uint8_t)token(bits, &bit, pred_rank_codes[q]);
        uint32_t w = peek(bits, bit), level = w >> 31 ? (w >> 30 & 1u) + (w >> 29 == 7u) + 1u : 0;
        bit += level < 3 ? level + 1 : 3;
        if (depth == found && at[depth] == want) { /* this node is our context: its guesses go to the front */
            for (int q = 0; q < 4; q++) {
                uint8_t s = list[q + r[q]];
                memmove(list + q + 1, list + q, r[q]);
                list[q] = s;
            }
            sure = level;
            if (++found == PRED_DEPTH)
                break;
            for (want = 1; order[want - 1] != ctx[found]; want++)
                ;
        }
        at[++depth] = 0;
        for (;;) { /* the next node: a child of this one, else the next child of a node above */
            uint32_t gap = depth < PRED_DEPTH ? token(bits, &bit, pred_gap_codes[depth < 3 ? depth - 1 : 2]) : 0;
            if (gap && depth == 2 && !at[2]) { /* a node of 2 symbols with children: first, how many bits they take */
                uint32_t skip = peek(bits, bit) >> (32 - PRED_SKIP_BITS);
                bit += PRED_SKIP_BITS;
                if (found < 2) { /* not our context: over them */
                    bit += skip;
                    gap = 0;
                }
            }
            at[depth] = (uint8_t)(at[depth] + gap); /* steps by frequency of the symbol; 0 = no more */
            if (gap)
                break;
            if (--depth < found)
                goto done;
        }
        if (depth == found && at[depth] > want)
            break;
    }
done:
    memcpy(out, list, 4);
    return (uint8_t)sure;
}

static const uint8_t *current(void)
{
    if (best_lang != lang) {
        best_sure = guess(lang, best);
        best_lang = lang;
    }
    return best;
}

void predict_stats(int L, uint32_t *n, uint32_t *top1, uint32_t *top4)
{
    predict_task();
    *n = st_n[L & 1];
    *top1 = st_1[L & 1];
    *top4 = st_4[L & 1];
}

static void take(uint8_t code, bool down)
{
    static const uint8_t mod_code[] = {0xE0, 0xE2, 0xE3, 0xE4, 0xE6, 0xE7}; /* not Shift */
    for (int i = 0; i < 6; i++)
        if (code == mod_code[i]) {
            mods = down ? (uint8_t)(mods | (1u << i)) : (uint8_t)(mods & ~(1u << i));
            return;
        }
    if (!down || mods || code == 0xE1 || code == 0xE5 || code == 0)
        return;
    last_ms = fw_millis();
    if (code == 0x2A) { /* Backspace: one symbol back */
        if (hn) {
            hn--;
            best_lang = -1;
        }
        return;
    }
    int s = sym_of(code), prev = hn ? hist[hn - 1] : 0;
    int sl = as_lang(s, lang);
    if (sl || as_lang(prev, lang)) { /* live hit rate of what was lit for this key, in the layout guessed then */
        const uint8_t *g = current();
        st_n[lang]++;
        st_1[lang] += g[0] == sl;
        st_4[lang] += g[0] == sl || g[1] == sl || g[2] == sl || g[3] == sl;
    }
    if (!s && !prev)
        return; /* a second boundary in a row: certain, costs nothing */
    uint32_t cell = (uint32_t)prev * PRED_SYMS + (uint32_t)s;
    balance = balance * 15 / 16 + pred_llr_level[(pred_llr[cell >> 2] >> (2u * (cell & 3u))) & 3u]; /* ~16 keys */
    if (balance > BALANCE_MAX || balance < -BALANCE_MAX) /* else a long text in one layout holds the other back */
        balance = balance > 0 ? BALANCE_MAX : -BALANCE_MAX;
    if (hn == HIST) {
        memmove(hist, hist + 1, HIST - 1);
        hn--;
    }
    hist[hn++] = (uint8_t)s;
    best_lang = -1;
    if (forced < 0 && (lang == PRED_EN ? balance > 32 : balance < -32)) /* switch only with a margin: one odd key does not flip it */
        lang = !lang;
}

/* The keys wait here until predict_task(): a guess takes tens of microseconds, and predict_key() is called before the
 * press is sent to the host */
#define QUEUE 32u
static uint8_t queue[QUEUE];
static uint32_t queue_down, q_in, q_out; /* queue_down: a bit per place */

void predict_task(void)
{
    while (q_out != q_in) {
        uint32_t i = q_out++ % QUEUE;
        take(queue[i], queue_down >> i & 1u);
    }
}

void predict_key(uint8_t code, bool down)
{
    if (q_in - q_out == QUEUE)
        predict_task();
    uint32_t i = q_in++ % QUEUE;
    queue[i] = code;
    queue_down = down ? queue_down | 1u << i : queue_down & ~(1u << i);
}

int predict_lang(void)
{
    predict_task();
    return lang;
}

void predict_force(int l)
{
    predict_task();
    forced = l;
    if (l >= 0)
        lang = l;
}

int predict_sure(void)
{
    predict_task();
    current();
    return best_sure;
}

int predict_balance(void)
{
    predict_task();
    return balance;
}

uint32_t predict_idle_ms(void)
{
    predict_task();
    return fw_millis() - last_ms;
}

int predict_next(uint8_t codes[4], uint8_t p[4])
{
    static const uint8_t by_rank[4] = {255, 150, 100, 70}; /* the tables keep the order, not the probabilities */
    predict_task();
    const uint8_t *g = current();
    for (int i = 0; i < 4; i++) {
        codes[i] = code_of(g[i]);
        p[i] = by_rank[i];
    }
    return 4;
}

const char *predict_letter(uint8_t code, int l)
{
    int s = sym_of(code);
    if (code == 0x2C)
        return " ";
    if (!s)
        return "";
    return l == PRED_RU ? ru_letter[s - 1] : en_letter[s - 1];
}

void predict_context(char *out, int size)
{
    predict_task();
    int n = 0, start = hn;
    while (start > 0 && as_lang(hist[start - 1], lang) != 0)
        start--;
    for (int i = start; i < hn; i++) {
        const char *t = predict_letter(code_of(hist[i]), lang);
        int len = (int)strlen(t);
        if (n + len >= size)
            break;
        memcpy(out + n, t, (size_t)len);
        n += len;
    }
    out[n] = 0;
}

/* console test: feed text as if typed on the keyboard; Latin and Cyrillic go to their physical keys */
void predict_type(const char *t)
{
    const unsigned char *u = (const unsigned char *)t;
    while (*u) {
        uint32_t cp = *u++;
        if ((cp & 0xE0u) == 0xC0u && (*u & 0xC0u) == 0x80u)
            cp = ((cp & 0x1Fu) << 6) | (*u++ & 0x3Fu);
        if (cp >= 'A' && cp <= 'Z')
            cp += 32;
        if (cp >= 0x410 && cp <= 0x42F)
            cp += 0x20; /* А..Я -> а..я */
        if (cp == 0x401 || cp == 0x451)
            cp = 0x435; /* ё -> е */
        uint8_t code = 0x38; /* anything else: a non-letter key ("/") = word boundary */
        if (cp >= 'a' && cp <= 'z')
            code = (uint8_t)(0x04 + cp - 'a');
        else if (cp == ' ')
            code = 0x2C;
        /* ASCII punctuation stays a boundary: in Russian its physical keys are the letters х ъ ж э б ю */
        for (int i = 0; i < 32 && cp >= 0x400; i++) {
            const unsigned char *r = (const unsigned char *)ru_letter[i];
            if ((((uint32_t)(r[0] & 0x1Fu) << 6) | (r[1] & 0x3Fu)) == cp)
                code = code_of(i + 1);
        }
        predict_key(code, true);
        predict_key(code, false);
    }
}
