#include "text.h"
#include <string.h>
#include "actions.h"
#include "analog.h"
#include "cdc_io.h"
#include "fw.h"
#include "game.h"
#include "guard.h"
#include "keyboard.h"
#include "predict.h"
#include "settings.h"
#include "text_tables.h"
#include "words.h"

#ifdef TEXT_HOST /* tools/text_host.c: the same code on the Mac */
extern uint32_t host_cycles, host_words[512];
#define DWT_CYC host_cycles
#define WORDS host_words
#else
#define DWT_CYC (*(volatile uint32_t *)0xE0001004u)
#define WORDS ((const uint32_t *)WORDS_PAGE)
#endif
#define SHIFTS 0x22u
#define LETTERS 33

/* ---- what was typed: one byte a character = key, Shift and language, or a mark ---- */
#define RING 4096u
#define KEYS_N 50u       /* keys that type: 0x04..0x27, 0x2C..0x38, 0x64 */
#define CH_SHIFT KEYS_N
#define CH_RU (2u * KEYS_N)
#define MARK_ENTER 250u  /* marks: from here on; no text runs across one */
#define MARK_BREAK 251u  /* a shortcut, an arrow, Esc, a long pause: the cursor may be elsewhere */
#define WINDOW 64u       /* the last characters we can still take back */
#define RUN_MAX 40u
static uint8_t ring[RING];
static uint32_t head, base, floor_; /* counts from power-up: next free, first one still changeable, first one kept */

/* ---- what the computer shows since `base` ---- */
static uint8_t scr[WINDOW + 1];
static uint32_t scr_n;

/* ---- the word being typed ---- */
static uint32_t run_at;    /* its first character */
static bool run_open;
static bool run_fixed;     /* the user said which language: no more guessing in this word */
static int run_prior;      /* language of the text before it */
static int run_score;      /* of its letters, 1/3 bit: + Russian */
static int lang;

static uint8_t spec;       /* tachyon: the character typed ahead of the finger, 0 = none (0 is never one: key A) */
static bool spec_on, spec_try;
static uint32_t spec_ms, char_ms;

/* ---- on the way out ---- */
enum { OP_DOWN, OP_UP, OP_TAP, OP_ALL_UP, OP_SWITCH, OP_CAPS }; /* CAPS: mod = how it must end up */
static struct { uint8_t op, code, mod; } q[256];
static uint8_t q_in, q_out;
static bool tap_down;      /* the tap at q_out is pressed, its release is next */
static uint32_t due_ms;
static uint8_t down[6], ndown, down_mod; /* codes we hold, the extra modifier of the newest one */
static uint8_t down_mod_code;
static bool host_ru;       /* what the computer's layout is once all in q has gone out */
#ifndef TEXT_HOST
__attribute__((section(".noinit")))
#endif
static uint32_t host_kept; /* the same through a restart or a new firmware (guard.c): KEPT + host_ru, else unknown */
#define KEPT 0x4C414E30u
static bool caps_again;    /* the computer missed our Caps Lock once already */
static uint8_t against;    /* LAYOUT_SWITCH: words in a row that the user turned over although we were sure of them */
static bool turned;        /* ... the last word was one */
#define SWITCH_WAIT_MS (settings.layout_wait ? settings.layout_wait : 40u) /* the computer changes its layout in its own time */
bool text_caps, text_caps_known;

static uint8_t sent_code[AKEYS]; /* what a held key sent, 0 = nothing (swallowed) */
static uint16_t char_of[AKEYS];  /* its character: low bits of the count, for taking it back */
static bool has_char[AKEYS];
static uint8_t bs_key = 0xFF;
static uint32_t bs_ms;

bool text_live;
uint8_t text_deep;

/* ---- clip, dqd ---- */
enum { K_USUAL, K_EARLY, K_BRUSHED, K_BACK_UP };
static uint8_t hint[AKEYS], state[AKEYS], was_hint[AKEYS]; /* was_hint: at its last press */
static bool hints_on, taken_back[AKEYS];
static uint16_t peak[AKEYS], press_ms[AKEYS];
static uint32_t early_cyc[AKEYS];

/* ---- playing the text back ---- */
static uint32_t play_from, play_at, play_to, play_done_ms;
static uint32_t play_typed, play_erase;
static bool playing;

static struct {
    uint32_t words, flips, fixes;
    uint32_t ahead, hit, lead_ms;
    uint32_t early, cancelled, early_us;
    uint32_t brushed, passed;
    uint32_t caps_ms; /* from our Caps Lock to the computer's report about it, the last time */
} st;

static bool on(void)
{
    return settings.cheats && !game_on() && !keyboard_safe;
}

static uint32_t put(uint8_t op, uint8_t code, uint8_t mod)
{
    if ((uint8_t)(q_in + 1u) == q_out)
        return 0; /* full: 255 steps, longer than any correction */
    q[q_in].op = op;
    q[q_in].code = code;
    q[q_in++].mod = mod;
    text_live = true;
    return 1;
}

/* ---- characters ---- */
static int key_index(uint8_t code)
{
    return code >= 0x04 && code <= 0x27 ? code - 0x04 : code >= 0x2C && code <= 0x38 ? code - 0x2C + 36 : code == 0x64 ? 49 : -1;
}

static uint8_t ch_code(uint8_t ch)
{
    uint32_t i = ch % KEYS_N;
    return (uint8_t)(i < 36 ? 0x04 + i : i < 49 ? 0x2C + i - 36 : 0x64);
}

static bool neutral(uint8_t ch) /* the same in both layouts: space, digits, - = */
{
    uint8_t c = ch_code(ch);
    return c == 0x2C || (ch % (2 * KEYS_N) < KEYS_N && ((c >= 0x1E && c <= 0x27) || c == 0x2D || c == 0x2E));
}

static int symbol(uint8_t ch) /* 1..32 a letter key (letters_of the word model), 0 = not a letter */
{
    uint8_t c = ch_code(ch);
    return c <= 0x1D ? c - 0x03 : c == 0x2F ? 27 : c == 0x30 ? 28 : c == 0x33 ? 29 : c == 0x34 ? 30 : c == 0x36 ? 31 : c == 0x37 ? 32 : 0;
}

static bool in_word(uint8_t ch) /* a letter key, or \ which is ё in Russian */
{
    return ch < MARK_ENTER && (symbol(ch) || ch_code(ch) == 0x31);
}

static uint8_t *at(uint32_t i) { return &ring[i % RING]; }

static uint8_t carrier(void)
{
    return settings.layout_how == LAYOUT_RALT ? 0x40 : 0;
}

static void put_switch(void) /* the computer's own shortcut */
{
    static const struct { uint8_t code, mod; } sw[SWITCHES] = {{0x2C, 0x01}, {0x39, 0}, {0, 0x06}, {0x2C, 0x08}, {0, 0x03}};
    int i = settings.layout_key < SWITCHES ? settings.layout_key : 0;
    put(OP_SWITCH, sw[i].code, sw[i].mod);
}

/* a character as steps for the report; hold: the finger is on the key now */
static void emit(uint8_t ch, bool hold)
{
    bool ru = ch >= CH_RU;
    if ((settings.cheats & CHEAT_LAYOUT) && settings.layout_how != LAYOUT_RALT && !neutral(ch) && ru != host_ru) {
        put(OP_ALL_UP, 0, 0);
        if (settings.layout_how == LAYOUT_CAPS)
            put(OP_CAPS, 0x39, ru);
        else
            put_switch();
        host_ru = ru;
    }
    uint8_t mod = (uint8_t)((ch % CH_RU >= CH_SHIFT ? 0x02 : 0) | (ru ? carrier() : 0));
    put(hold ? OP_DOWN : OP_TAP, ch_code(ch), mod);
}

/* makes the screen show ring[base..head) and the letter typed ahead: takes back what differs, types the rest.
 * held: a key is pressed for the last character now */
static void retype(bool held)
{
    uint32_t n = head - base, want = n + spec_on, same = 0;
    while (same < want && same < scr_n && scr[same] == (same < n ? *at(base + same) : spec))
        same++;
    if (same == want && same == scr_n)
        return;
    uint32_t back = scr_n - same;
    if (back || want - same > 1 || !held)
        put(OP_ALL_UP, 0, 0); /* a key still held would swallow its own second press */
    for (uint32_t i = 0; i < back; i++)
        put(OP_TAP, 0x2A, 0);
    for (uint32_t i = same; i < want; i++) {
        scr[i] = i < n ? *at(base + i) : spec;
        emit(scr[i], held && i == want - 1);
    }
    scr_n = want;
}

static void forget(void)
{
    memset(ring, 0, sizeof ring);
    base = floor_ = head;
    playing = false;
    play_typed = 0;
}

static void fix_base(uint32_t to) /* the characters before `to` stay as they are */
{
    uint32_t d = to - base;
    if (d > scr_n)
        d = scr_n;
    memmove(scr, scr + d, scr_n - d);
    scr_n -= d;
    if (!(settings.cheats & CHEAT_BACK)) /* nothing asked us to remember: do not */
        for (; base != to; base++)
            *at(base) = 0;
    base = to;
    if (!(settings.cheats & CHEAT_BACK))
        floor_ = base;
}

static void show(bool held)
{
    retype(held);
    if (head - base >= WINDOW - 2u) { /* the screen is as it should be: the older half can stay so for good */
        uint32_t to = base + WINDOW / 2u;
        if (run_open && (int32_t)(run_at - to) < 0) /* a "word" longer than the window: its beginning stays */
            run_at = to;
        fix_base(to);
    }
}

static void push(uint8_t ch)
{
    *at(head++) = ch;
    if (head - floor_ > RING)
        floor_ = head - RING;
    char_ms = fw_millis();
    spec_try = true;
}

/* the cursor may be anywhere now: nothing before this can be taken back */
static void barrier(uint8_t mark)
{
    run_open = false;
    if (mark && head != floor_ && *at(head - 1) < MARK_ENTER) {
        *at(head++) = mark;
        if (head - floor_ > RING)
            floor_ = head - RING;
    }
    fix_base(head);
    scr_n = 0;
    spec_try = false;
}

/* ---- which language is this word ---- */
/* all in 1/3 bit, + = Russian */
#ifndef PREV
#define LEVELS {-21, -7, 7, 21}
#define PREV 10   /* for the language of the word before */
#define MAIN 6    /* for the language most of the last words were in */
#define SURE 20   /* enough to change the language in the middle of a word */
#define DIGIT 12  /* English: a digit right before the word (0x1F) */
#define NEXT 14   /* English: a digit or _ right after it (E5, TMR3) */
#define UPPER 14  /* English: one capital letter alone (drive C) */
#endif
static int main_lang;      /* -256 .. 256: the last ~8 words */

static int start(void) /* what speaks for a language before the first letter */
{
    uint8_t c = run_at != base ? ch_code(*at(run_at - 1)) : 0;
    return (run_prior ? PREV : -PREV) + main_lang * MAIN / 256 - (c >= 0x1E && c <= 0x27 && *at(run_at - 1) < MARK_ENTER ? DIGIT : 0);
}

static int key_score(uint32_t a, uint32_t b, uint32_t s) /* key s after keys a, b */
{
    static const int8_t level[4] = LEVELS;
    uint32_t pair = a * LETTERS + b, own = word_own[pair / 32u], bit = pair % 32u;
    const uint8_t *t = word_two;
    uint32_t row = b;
    if (own >> bit & 1u) {
        t = word_three;
        row = word_before[pair / 32u] + (uint32_t)__builtin_popcount(own & ((1u << bit) - 1u));
    }
    uint32_t c = row * LETTERS + s;
    return level[t[c >> 2] >> (2u * (c & 3u)) & 3u];
}

static void score(void)
{
    uint32_t a = 0, b = 0;
    run_score = 0;
    for (uint32_t i = run_at; i != head; i++) {
        uint32_t s = (uint32_t)symbol(*at(i));
        if (!s) { /* \ or ё: between letters rather ё */
            run_score += i == run_at ? 0 : 7;
            continue;
        }
        run_score += key_score(a, b, s);
        a = b;
        b = s;
    }
}

static int score_end(uint8_t next) /* the word is over: what its ending says, and the character after it */
{
    uint32_t a = head - run_at > 1 ? (uint32_t)symbol(*at(head - 2)) : 0, b = (uint32_t)symbol(*at(head - 1));
    int v = key_score(a, b, 0);
    uint8_t n = ch_code(next);
    if (next < MARK_ENTER && ((n >= 0x1E && n <= 0x27 && next % CH_RU < CH_SHIFT) || (n == 0x2D && next % CH_RU >= CH_SHIFT)))
        v -= NEXT;
    if (head - run_at == 1 && *at(run_at) % CH_RU >= CH_SHIFT)
        v -= UPPER;
    return v;
}

static void set_lang(int l)
{
    lang = l;
    predict_force(l);
}

static void word_lang(uint32_t from, uint32_t to, int l)
{
    uint32_t i = from; /* signs that open the word (@name, "слово) are typed for its language too */
    while (i != base && *at(i - 1) < MARK_ENTER && ch_code(*at(i - 1)) != 0x2C && !in_word(*at(i - 1)))
        i--;
    if (i == base || !in_word(*at(i - 1)))
        from = i;
    for (i = from; i != to; i++) {
        uint8_t *c = at(i);
        if (*c < MARK_ENTER && !neutral(*c))
            *c = (uint8_t)(*c % CH_RU + (l ? CH_RU : 0));
    }
}

/* words the user corrected: a page of flash, one word each: hash << 1 | language; the last one counts */
#define WORDS_PAGE 0x0803D000u
#define WORDS_MAX 512u
static uint32_t learn_word; /* waits for text_task: flash stops the CPU */

static uint32_t word_hash(uint32_t from, uint32_t to)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = from; i != to; i++)
        h = (h ^ (uint32_t)(*at(i) % KEYS_N)) * 16777619u;
    return h & 0xFFFFFFFEu;
}

static int known(uint32_t hash) /* -1: not corrected before */
{
    const uint32_t *w = WORDS;
    int l = -1;
    if (learn_word && (learn_word & ~1u) == hash)
        return (int)(learn_word & 1u);
    for (uint32_t i = 0; i < WORDS_MAX && w[i] != 0xFFFFFFFFu; i++)
        if ((w[i] & ~1u) == hash)
            l = (int)(w[i] & 1u);
    return l;
}

static uint32_t words_known(void)
{
    const uint32_t *w = WORDS;
    uint32_t n = 0;
    while (n < WORDS_MAX && w[n] != 0xFFFFFFFFu)
        n++;
    return n;
}

static void learn_now(void)
{
    uint32_t n = words_known(), w = learn_word;
    learn_word = 0;
    if (n == WORDS_MAX) { /* full: the newer half stays */
        uint32_t keep[WORDS_MAX / 2];
        memcpy(keep, WORDS + WORDS_MAX / 2, sizeof keep);
        if (guard_flash_erase_page(WORDS_PAGE))
            return;
        for (n = 0; n < WORDS_MAX / 2; n++)
            guard_flash_program_word(WORDS_PAGE + 4u * n, keep[n]);
    }
    guard_flash_program_word(WORDS_PAGE + 4u * n, w);
}

static void end_word(uint8_t next) /* next: the character that ends it, or a mark */
{
    if (!run_open)
        return;
    run_open = false;
    st.words++;
    if (!(settings.cheats & CHEAT_LAYOUT))
        return;
    if (!turned)
        against = 0;
    turned = false;
    uint32_t h = word_hash(run_at, head);
    if (run_fixed) {
        if (head - run_at > 1)
            learn_word = h | (uint32_t)lang;
        return;
    }
    int l = head - run_at > 1 ? known(h) : -1; /* one letter means one thing here, another there */
    bool signs = !lang; /* only [ ] \ ; ' , . after English: punctuation, not the letters х ъ ё ж э б ю */
    for (uint32_t i = run_at; i != head && signs; i++)
        signs = ch_code(*at(i)) > 0x1D;
    if (l < 0 && signs)
        return;
    if (l < 0)
        l = start() + run_score + score_end(next) > 0;
    if (l != lang) {
        st.flips++;
        word_lang(run_at, head, l);
        set_lang(l);
    }
    if (head - run_at > 1)
        main_lang += ((l ? 256 : -256) - main_lang) / 8;
}

static void letter(void) /* the newest character belongs to the word: does it still look like this language? */
{
    if (!(settings.cheats & CHEAT_LAYOUT) || run_fixed || head - run_at > RUN_MAX)
        return;
    score();
    int v = start() + run_score;
    if (lang ? v < -SURE : v > SURE) {
        st.flips++;
        word_lang(run_at, head, !lang);
        set_lang(!lang);
    }
}

/* after characters were taken away: is the end of the text inside a word again? */
static void find_word(void)
{
    uint32_t i = head;
    while (i != base && in_word(*at(i - 1)))
        i--;
    run_open = i != head;
    run_at = i;
    run_fixed = run_fixed && run_open;
    if (run_open)
        score();
}

/* the user says: that word is in the other language (or, with no word at hand, switches by hand) */
static void fix_word(void)
{
    if (!(settings.cheats & CHEAT_LAYOUT))
        return;
    uint32_t from = head;
    if (run_open) {
        from = run_at;
        run_fixed = true;
    } else {
        while (from != base && !in_word(*at(from - 1)))
            from--;
        uint32_t to = from;
        while (from != base && in_word(*at(from - 1)))
            from--;
        if (from != to) {
            if (to - from > 1)
                learn_word = word_hash(from, to) | (uint32_t)!lang;
            st.fixes++;
        } else {
            from = head;
        }
    }
    spec_on = false;
    if (turned)
        against = 0; /* turned back again: it was as it should be */
    if (settings.layout_how == LAYOUT_SWITCH && from != head && !turned) {
        /* Nobody tells us the computer's layout here. It changes behind our back (the mouse, another keyboard, a layout
         * for every window), and then all we type comes out the other way round. The sign of it: the user turns over
         * two words in a row that we were sure of. Then the words were right and our idea of the computer was not. */
        turned = true;
        against = (lang ? run_score >= SURE : run_score <= -SURE) ? against + 1u : 0;
        if (against == 2u) {
            against = 0;
            learn_word = 0;
            host_ru = !host_ru;
            memset(scr + (from - base), 0xFF, scr_n - (from - base)); /* on the screen, but in the wrong letters */
            show(false);
            return;
        }
    }
    set_lang(!lang);
    word_lang(from, head, lang);
    show(false);
}

/* ---- keys ---- */
static void remember(int k)
{
    has_char[k] = true;
    char_of[k] = (uint16_t)(head - 1);
}

static bool is_switch(uint8_t code, uint8_t mods) /* the user pressed the computer's own layout switch */
{
    uint8_t key = settings.layout_key;
    return settings.layout_how == LAYOUT_SWITCH && (settings.cheats & CHEAT_LAYOUT) &&
           ((key == SWITCH_CTRL_SPACE && code == 0x2C && (mods & 0x11)) || (key == SWITCH_CAPS && code == 0x39) ||
            (key == SWITCH_WIN_SPACE && code == 0x2C && (mods & 0x88)));
}

#define PAUSE_MS 2500u /* after this long the user may have clicked elsewhere: the word before stays as it is */

bool text_press(int k, uint8_t code, uint8_t mods)
{
    if (!on() || !code)
        return false;
    if (code >= 0xE0 && code <= 0xE7) {
        if (spec_on && !((1u << (code - 0xE0)) & SHIFTS)) { /* a shortcut is coming: the letter ahead goes first */
            spec_on = false;
            show(false);
        }
        return false;
    }
    uint32_t now = fw_millis();
    playing = false; /* a real key stops the playback */
    play_typed = 0;
    press_ms[k] = (uint16_t)now;
    was_hint[k] = hints_on && hint[k];
    sent_code[k] = code;
    has_char[k] = false;
    int i = (mods & ~SHIFTS) ? -1 : key_index(code);
    if (i >= 0) {
        uint8_t ch = (uint8_t)(i + ((mods & SHIFTS) ? CH_SHIFT : 0));
        if (now - char_ms > PAUSE_MS && !spec_on && head != base) {
            end_word(MARK_BREAK);
            show(false);
            barrier(now - char_ms > 60000u ? MARK_BREAK : 0);
        }
        bool part = in_word(ch);
        if (part && !run_open) {
            run_open = true;
            run_fixed = false;
            run_at = head;
            run_prior = lang;
        } else if (!part) {
            end_word(ch);
        }
        if (part || !neutral(ch))
            ch = (uint8_t)(ch + (lang ? CH_RU : 0));
        if (spec_on) {
            spec_on = false;
            if (spec == ch) {
                st.hit++;
                st.lead_ms += now - spec_ms;
                sent_code[k] = 0; /* already on the screen */
            }
        }
        push(ch);
        remember(k);
        if (part)
            letter();
        show(sent_code[k] != 0);
        return true;
    }
    if (code == 0x39 && settings.layout_how == LAYOUT_CAPS && (settings.cheats & CHEAT_LAYOUT)) {
        fix_word(); /* Caps Lock itself means Russian now; the key says "the other language" */
        sent_code[k] = 0;
        return true;
    }
    spec_on = false;
    if (code == 0x2A && !(mods & ~SHIFTS)) { /* Backspace: one character back */
        show(false);
        bs_key = (uint8_t)k;
        bs_ms = now;
        if (head != base) {
            head--;
            scr_n--;
            spec_try = false;
            find_word();
        } else {
            barrier(MARK_BREAK);
        }
        put(OP_DOWN, code, mods);
        return true;
    }
    end_word(MARK_BREAK);
    show(false);
    barrier(code == 0x28 && !(mods & ~SHIFTS) ? MARK_ENTER : MARK_BREAK);
    if (is_switch(code, mods)) { /* the user presses the computer's switch: follow it */
        host_ru = !host_ru;
        set_lang(host_ru);
    }
    put(OP_DOWN, code, mods);
    return true;
}

void text_release(int k)
{
    if (taken_back[k]) { /* clip: it was only a touch */
        taken_back[k] = false;
        uint32_t i = head - (uint16_t)(head - char_of[k]);
        if (has_char[k] && (int32_t)(i - base) >= 0 && (int32_t)(head - i) > 0) {
            if (i == head - 1) {
                predict_key(0x2A, true);
                predict_key(0x2A, false);
            }
            spec_on = false;
            for (; i + 1 != head; i++)
                *at(i) = *at(i + 1);
            head--;
            spec_try = false;
            find_word();
            show(false);
        }
    }
    if (sent_code[k])
        put(OP_UP, sent_code[k], 0);
    sent_code[k] = 0;
    has_char[k] = false;
    if (k == bs_key) {
        bs_key = 0xFF;
        if (fw_millis() - bs_ms >= 250u)
            barrier(MARK_BREAK); /* it repeated: how much is gone only the computer knows */
    }
}

void text_other(void)
{
    if (!on())
        return;
    playing = false;
    play_typed = 0;
    spec_on = false;
    end_word(MARK_BREAK);
    show(false);
    barrier(MARK_BREAK);
}

/* ---- the report ---- */
#define CAPS_HOLD_MS 150u /* a Mac ignores a short Caps Lock from some keyboards: held until it reports the change */
#define CAPS_WAIT_MS 60u  /* released: how long the report may still take */

bool text_wait(void)
{
    if (q_in == q_out)
        return false;
    if (q[q_out].op == OP_CAPS && text_caps_known) { /* the computer says where Caps Lock stands: go by that */
        if (!tap_down && text_caps == (q[q_out].mod != 0)) {
            q_out++; /* there already */
            caps_again = false;
            return text_wait();
        }
        if (tap_down && text_caps == (q[q_out].mod != 0))
            return false; /* it took it: let go at once */
    }
    return (int32_t)(due_ms - fw_millis()) > 0;
}

int text_codes(uint8_t *mod, uint8_t *keys, int n, int max)
{
    uint8_t skip = 0, add = 0;
    bool none = false;
    if (q_in != q_out) {
        uint8_t op = q[q_out].op, code = q[q_out].code;
        *mod = op == OP_UP || op == OP_ALL_UP ? *mod : op == OP_CAPS ? 0 : q[q_out].mod; /* a step brings its own modifiers */
        if (op == OP_UP && down_mod && code != down_mod_code && !(*mod & 0xDDu))
            *mod |= down_mod;
        none = op == OP_ALL_UP;
        if (op == OP_UP)
            skip = code;
        else if (op == OP_DOWN || ((op == OP_TAP || op == OP_SWITCH || op == OP_CAPS) && !tap_down))
            add = code;
        else if (op == OP_SWITCH)
            *mod = 0;
    } else if (down_mod && !(*mod & 0xDDu)) {
        *mod |= down_mod; /* for the computer's own key repeat */
    }
    for (int i = 0; i < ndown && !none; i++)
        if (down[i] != skip && down[i] != add && n < max)
            keys[n++] = down[i];
    if (add) {
        if (n == max)
            memmove(keys, keys + 1, (size_t)(--n));
        keys[n++] = add;
    }
    return n;
}

static void down_remove(uint8_t code)
{
    int n = 0;
    for (int i = 0; i < ndown; i++)
        if (down[i] != code)
            down[n++] = down[i];
    ndown = (uint8_t)n;
    if (code == down_mod_code)
        down_mod = 0;
}

void text_sent(void)
{
    if (q_in != q_out) {
        uint8_t op = q[q_out].op, code = q[q_out].code;
        uint32_t wait = 1;
        if (op == OP_CAPS) {
            static uint32_t caps_at;
            tap_down = !tap_down;
            if (tap_down)
                caps_at = fw_millis();
            else if (text_caps_known && text_caps == (q[q_out].mod != 0))
                st.caps_ms = fw_millis() - caps_at;
            wait = tap_down ? CAPS_HOLD_MS : text_caps_known && text_caps != (q[q_out].mod != 0) ? CAPS_WAIT_MS : 2u;
            if (!tap_down) {
                if (!text_caps_known || text_caps == (q[q_out].mod != 0) || caps_again) {
                    caps_again = false;
                    q_out++;
                } else {
                    caps_again = true; /* once more after the wait, unless the report comes */
                }
            }
        } else if ((op == OP_TAP || op == OP_SWITCH) && !tap_down) {
            down_remove(code); /* a second press of a key that is down: the report showed it once */
            tap_down = true;
        } else {
            if (op == OP_TAP || op == OP_SWITCH) {
                tap_down = false;
                wait = op == OP_SWITCH ? SWITCH_WAIT_MS : 1u;
            } else if (op == OP_DOWN) {
                down_remove(code);
                if (ndown == 6)
                    down_remove(down[0]);
                down[ndown++] = code;
                down_mod = q[q_out].mod & carrier();
                down_mod_code = code;
            } else if (op == OP_UP) {
                down_remove(code);
            } else {
                ndown = 0;
                down_mod = 0;
            }
            q_out++;
        }
        due_ms = fw_millis() + wait;
    }
    text_live = q_in != q_out || ndown;
}

/* ---- clip and dqd: where a key counts as pressed ---- */
#define CLIP_SPEED 60  /* um/ms: a finger that rests or slides on the cap is slower */
#define UP_AGAIN_UM 300u

static bool likely_neighbour(int k)
{
    int g = akey_group(k), c = akey_pos(k);
    static const int8_t near[6][2] = {{0, -1}, {0, 1}, {1, -1}, {1, 0}, {-1, 0}, {-1, 1}};
    for (int i = 0; i < 6; i++) {
        int ng = g + near[i][0], nc = c + near[i][1];
        int j = ng >= 0 && ng < SENSOR_GROUPS && nc >= 0 && nc < SENSOR_CHANNELS ? akey_from_slot(ng, nc) : -1;
        if (j < 0 || akey_v_um[j] < 500u)
            continue;
        bool just = (uint16_t)((uint16_t)fw_millis() - press_ms[j]) < 80u;
        if ((hint[j] && akey_v_speed[j] > 0) || (just && was_hint[j])) /* on its way down, or pressed a moment ago */
            return true;
    }
    return false;
}

int text_decide(int k, bool held, uint32_t um, uint32_t point)
{
    uint32_t clip = settings.clip_act ? settings.clip_act * KEY_UNIT_UM : 500u;
    uint32_t deep = settings.dqd_act ? settings.dqd_act * KEY_UNIT_UM : 3000u;
    if (!held) {
        if (um < UP_AGAIN_UM)
            state[k] = K_USUAL;
        if ((text_deep & CHEAT_CLIP) && hints_on && hint[k] && state[k] == K_USUAL && um >= clip && um < point &&
            akey_v_speed[k] >= CLIP_SPEED) {
            state[k] = K_EARLY;
            peak[k] = (uint16_t)um;
            early_cyc[k] = DWT_CYC;
            st.early++;
            return 1;
        }
        if ((text_deep & CHEAT_DQD) && hints_on && !hint[k] && state[k] == K_USUAL && um >= point &&
            symbol((uint8_t)(key_index(keymap_code(k)) < 0 ? 36 : key_index(keymap_code(k)))) && likely_neighbour(k)) {
            state[k] = K_BRUSHED;
            st.brushed++;
        }
        if (state[k] == K_BRUSHED) {
            if (um < deep)
                return 0;
            state[k] = K_USUAL;
            st.passed++;
            return 1;
        }
        return -1;
    }
    if (state[k] != K_EARLY)
        return -1;
    if (um >= point) { /* a real press: it only came sooner */
        state[k] = K_USUAL;
        st.early_us += (DWT_CYC - early_cyc[k]) / fw_cpu_mhz;
        return 1;
    }
    if (um > peak[k])
        peak[k] = (uint16_t)um;
    if (um + UP_AGAIN_UM <= peak[k] || um < clip / 2u) {
        state[k] = K_BACK_UP; /* before it counts again it must come up */
        taken_back[k] = true;
        st.cancelled++;
        return 0;
    }
    return 1;
}

/* ---- the lost text again: the piece before the last break; pressed again right after, one piece more ---- */
static void play(void)
{
    if (!(settings.cheats & CHEAT_BACK))
        return;
    uint32_t to = head, from;
    bool more = play_typed && !playing && fw_millis() - play_done_ms < 10000u;
    if (!more) {
        text_other();
        to = head;
        while (to != floor_ && *at(to - 1) >= MARK_ENTER)
            to--;
        from = to;
        play_erase = 0;
    } else {
        to = play_to;
        from = play_from;
        while (from != floor_ && *at(from - 1) >= MARK_ENTER)
            from--;
        if (from == floor_)
            return; /* nothing older */
        play_erase = play_typed;
    }
    while (from != floor_ && *at(from - 1) < MARK_ENTER)
        from--;
    if (from == to)
        return;
    play_from = play_at = from;
    play_to = to;
    play_typed = 0;
    playing = true;
    put(OP_ALL_UP, 0, 0);
}

static void play_step(void)
{
    while (playing && (uint8_t)(q_in - q_out) < 8u) {
        if (play_erase) {
            play_erase--;
            put(OP_TAP, 0x2A, 0);
        } else if (play_at != play_to && (int32_t)(play_at - floor_) >= 0) {
            uint8_t ch = *at(play_at++);
            emit(ch >= MARK_ENTER ? 36 : ch, false); /* never Enter: it would send the message or run the command */
            play_typed++;
        } else {
            playing = false;
            play_done_ms = fw_millis();
        }
    }
}

/* ---- every ms ---- */
void text_task(uint32_t now)
{
    if (!on()) {
        text_deep = 0;
        return;
    }
    if (settings.layout_how == LAYOUT_CAPS && text_caps_known && q_in == q_out)
        host_ru = text_caps; /* another keyboard, or the computer itself, may have changed it */
    if (q_in == q_out && !keyboard_sim) /* the virtual finger switches nothing */
        host_kept = KEPT + host_ru;
    if (learn_word && keyboard_sim)
        learn_word = 0; /* the virtual finger teaches nothing */
    if (learn_word && !against && now - char_ms > 300u) /* against: first see whether it was the word at all */
        learn_now();
    if ((settings.cheats & CHEAT_BACK) && head != floor_ && now - char_ms > 30u * 60000u)
        forget();
    if (playing)
        play_step();
    if (spec_on && now - spec_ms > 700u) { /* the finger did not come */
        spec_on = spec_try = false;
        show(false);
    }
    static uint32_t hint_head;
    static bool hint_was;
    bool fresh = head != base && now - char_ms < 2000u;
    if ((settings.cheats & (CHEAT_CLIP | CHEAT_DQD)) && (hint_head != head || hint_was != fresh)) {
        hint_head = head;
        hint_was = fresh;
        memset(hint, 0, sizeof hint);
        hints_on = fresh;
        uint8_t code[4], p[4];
        for (int i = fresh ? predict_next(code, p) : 0; i-- > 0;)
            for (int k = 0; k < AKEYS; k++)
                if (keymap_code(k) == code[i])
                    hint[k] = 1;
    }
    text_deep = settings.cheats & (CHEAT_CLIP | CHEAT_DQD);
    if ((settings.cheats & CHEAT_TACHYON) && spec_try && !spec_on && !playing && head != base && q_in == q_out) {
        spec_try = false;
        int level = settings.tachyon == 2 ? PRED_SURE_50 : settings.tachyon == 1 ? PRED_SURE_70 : PRED_SURE_80;
        int v = run_open ? start() + run_score : 0;
        bool sure = !(settings.cheats & CHEAT_LAYOUT) || !run_open || run_fixed || (lang ? v >= SURE : v <= -SURE);
        if (sure && predict_sure() >= level) {
            uint8_t code[4], p[4];
            predict_next(code, p);
            int i = key_index(code[0]);
            spec = (uint8_t)(i + (code[0] != 0x2C && lang ? CH_RU : 0));
            spec_on = true;
            spec_ms = now;
            st.ahead++;
            show(false);
        }
    }
}

/* ---- switches ---- */
void text_apply(void) /* what is already on its way out stays */
{
    spec_on = playing = false;
    barrier(MARK_BREAK);
    static bool started;
    if (!started && host_kept == KEPT + 1u && settings.layout_how == LAYOUT_SWITCH) { /* the first call is at power-up */
        host_ru = true;
        lang = 1;
    }
    started = true;
    if (!(settings.cheats & CHEAT_BACK))
        forget();
    if (settings.cheats & CHEAT_LAYOUT) {
        set_lang(lang);
    } else {
        lang = 0;
        predict_force(-1);
    }
}

void text_set(uint8_t cheats)
{
    uint8_t was = settings.cheats;
    text_other(); /* takes back a letter typed ahead */
    settings.cheats = cheats & CHEAT_ALL;
    text_apply();
    if (settings.cheats & ~was & CHEAT_LAYOUT) /* LAYOUT_SWITCH: to be turned on from the Latin layout */
        host_ru = false;
    if ((was & ~settings.cheats & CHEAT_LAYOUT) && settings.layout_how == LAYOUT_CAPS)
        put(OP_CAPS, 0x39, 0); /* leaves the computer in Latin */
    settings_save();
}

void text_action(uint8_t code)
{
    if (code == ACT_TEXT_FIX)
        fix_word();
    else if (code == ACT_TEXT_BACK)
        play();
    else if (code == ACT_MODE_ALL)
        text_set(settings.cheats == CHEAT_ALL ? 0 : CHEAT_ALL);
    else
        text_set(settings.cheats ^ (uint8_t)(CHEAT_LAYOUT << (code - ACT_MODE_LAYOUT)));
}

/* ---- console: cheat ... ---- */
static const char cheat_name[] = "layout\0clip\0dqd\0tachyon\0back\0";
static const char how_name[] = "caps\0ralt\0switch\0";
static const char switch_name[] = "ctrl+space\0caps\0alt+shift\0win+space\0ctrl+shift\0"; /* SWITCHES */
static const char lang_name[] = "en\0ru\0";
static const uint8_t sure_name[3] = {80, 70, 50};

static void text_print(void)
{
    cdc_fmt("{\"cheats\":{");
    for (int i = 0; i < 5; i++)
        cdc_fmt("%s\"%s\":%u", i ? "," : "", word_at(cheat_name, i), settings.cheats >> i & 1u);
    /* host: for `switch`, what we take the computer's layout for; mute: why nothing works; kept: how many characters are
     * remembered (the text itself never leaves this way) */
    cdc_fmt("},\"how\":\"%s\",\"key\":\"%s\",\"sure\":%u,\"wait\":%u,\"host\":\"%s\",\"mute\":\"%s\",\"clip_um\":%u,"
            "\"dqd_um\":%u,\"lang\":\"%s\",\"words\":%u,\"flips\":%u,\"fixes\":%u,\"known\":%u,\"ahead\":%u,"
            "\"hit\":%u,\"lead_ms\":%u,\"early\":%u,\"cancelled\":%u,\"early_us\":%u,\"brushed\":%u,\"passed\":%u,"
            "\"caps_ms\":%u,\"kept\":%u}\r\nok\r\n",
            word_at(how_name, settings.layout_how < 3 ? settings.layout_how : 0),
            word_at(switch_name, settings.layout_key < SWITCHES ? settings.layout_key : 0),
            sure_name[settings.tachyon < 3 ? settings.tachyon : 0], SWITCH_WAIT_MS, word_at(lang_name, host_ru),
            keyboard_safe ? "safe" : game_on() ? "game" : "",
            settings.clip_act ? settings.clip_act * KEY_UNIT_UM : 500u,
            settings.dqd_act ? settings.dqd_act * KEY_UNIT_UM : 3000u, word_at(lang_name, lang), st.words, st.flips,
            st.fixes, words_known(), st.ahead, st.hit, st.hit ? st.lead_ms / st.hit : 0, st.early, st.cancelled,
            st.early > st.cancelled ? st.early_us / (st.early - st.cancelled) : 0, st.brushed, st.passed, st.caps_ms,
            head - floor_);
}

static uint32_t number(const char *a, uint32_t scale) /* "0.5" x 100 -> 50 */
{
    uint32_t v = 0, frac = 0;
    for (; *a; a++) {
        if (*a == '.')
            frac = 1;
        else if (*a >= '0' && *a <= '9' && (!frac || scale > 1u)) {
            v = v * 10u + (uint32_t)(*a - '0');
            if (frac)
                scale /= 10u;
        }
    }
    return v * scale;
}

void text_command(const char *a)
{
    char w[2][12] = {"", ""};
    int n = 0;
    while (*a && n < 2) {
        int i = 0;
        while (*a == ' ')
            a++;
        for (; *a && *a != ' '; a++)
            if (i < 11)
                w[n][i++] = *a;
        w[n++][i] = 0;
    }
    int c = word_find(cheat_name, w[0]), v;
    uint8_t was = settings.cheats;
    if (!w[0][0] || !strcmp(w[0], "json")) {
        text_print();
        return;
    }
    if (!strcmp(w[0], "off")) {
        text_set(0);
    } else if (!strcmp(w[0], "forget")) { /* the remembered text */
        forget();
    } else if (!strcmp(w[0], "words") && !strcmp(w[1], "clear")) { /* the corrected words */
        guard_flash_erase_page(WORDS_PAGE);
    } else if (!strcmp(w[0], "stats") && !strcmp(w[1], "reset")) {
        memset(&st, 0, sizeof st);
    } else if (!strcmp(w[0], "caps")) { /* presses Caps Lock and puts it back: caps_ms tells how fast the computer answers */
        put(OP_CAPS, 0x39, !text_caps);
        put(OP_CAPS, 0x39, text_caps);
    } else if (!strcmp(w[0], "host") && (v = word_find(lang_name, w[1])) >= 0) { /* the layout the computer really has */
        text_other();
        host_ru = v;
        against = 0;
        if (settings.cheats & CHEAT_LAYOUT)
            set_lang(v);
    } else if (!strcmp(w[0], "switch")) { /* presses the computer's switch once */
        text_other();
        put(OP_ALL_UP, 0, 0);
        put_switch();
        host_ru = !host_ru;
        if (settings.cheats & CHEAT_LAYOUT)
            set_lang(host_ru);
    } else if (!strcmp(w[0], "wait") && (v = (int)number(w[1], 1)) >= 10 && v <= 250) {
        settings.layout_wait = (uint8_t)v;
        settings_save();
    } else if (!strcmp(w[0], "probe") && w[1][0] && (v = (int)number(w[1], 1)) <= 20) {
        /* F, then v times the computer's switch and F again: the app looks at the letters (app/modes.js) */
        text_other();
        put(OP_ALL_UP, 0, 0);
        put(OP_TAP, 0x09, 0);
        for (int i = 0; i < v; i++) {
            put_switch();
            put(OP_TAP, 0x09, 0);
        }
    } else if (!strcmp(w[0], "key") && (v = word_find(switch_name, w[1])) >= 0) {
        settings.layout_key = (uint8_t)v;
        settings_save();
    } else if (c >= 0 && (!strcmp(w[1], "on") || !strcmp(w[1], "off"))) {
        text_set((uint8_t)(w[1][1] == 'n' ? was | 1u << c : was & ~(1u << c)));
    } else if (c == 0 && (v = word_find(how_name, w[1])) >= 0) {
        settings.layout_how = (uint8_t)v;
        host_ru = false;
        text_set(was);
    } else if ((c == 1 || c == 2) && (v = (int)(number(w[1], 100) / 2u)) >= 15 && v <= 170) { /* 0.3 .. 3.4 mm */
        *(c == 1 ? &settings.clip_act : &settings.dqd_act) = (uint8_t)v;
        settings_save();
    } else if (c == 3 && (!strcmp(w[1], "80") || !strcmp(w[1], "70") || !strcmp(w[1], "50"))) {
        settings.tachyon = w[1][0] == '8' ? 0 : w[1][0] == '7' ? 1 : 2;
        settings_save();
    } else {
        cdc_fmt("error usage: cheat [json] | off | layout|clip|dqd|tachyon|back on|off | layout caps|ralt|switch | "
                "key ctrl+space|caps|alt+shift|win+space|ctrl+shift | clip|dqd MM | tachyon 80|70|50 | forget | words "
                "clear | stats reset | caps | host en|ru | switch | wait MS | probe N\r\n");
        return;
    }
    cdc_fmt("ok\r\n");
}
