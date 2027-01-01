/* Types a text on the keyboard's own code (firmware/src/text.c, predict.c) and watches a small model of the computer:
 * reports in, letters on the screen out. The typist never switches the layout; a word that came out wrong is put right
 * with one press of the "other language" action. At the end the screen must hold exactly the text.
 *
 *   cc -O2 -DTEXT_HOST -Ifirmware/src -o /tmp/text_host tools/text_host.c firmware/src/predict.c firmware/src/keymap_fun68.c firmware/src/words.c
 *   /tmp/text_host [caps|ralt|switch] [layout][clip][dqd][tachyon][back] [sure 80|70|50] [seed N] < text.txt
 *   /tmp/text_host backtest back [the same words]
 *   /tmp/text_host fuzz SECONDS [the same words]      random keys; the keyboard must always know what is on the screen */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../firmware/src/text.c" /* whole: the test looks at what the keyboard believes is on the screen */
#include "analog.h"
#include "cdc_io.h"
#include "guard.h"
#include "keymap_fun68.h"
#include "predict.h"
#include "settings.h"
#include "text.h"

uint32_t host_cycles, host_words[512], fw_cpu_mhz = 216;
struct settings settings;
int32_t akey_v_speed[AKEYS];
uint32_t akey_v_um[AKEYS];
uint8_t akey_tab_g[AKEYS], akey_tab_c[AKEYS];
static uint32_t ms;
bool keyboard_sim, keyboard_safe;
static int nkeys;
uint32_t fw_millis(void);
uint32_t fw_millis(void) { return ms; }
bool game_on(void);
bool game_on(void) { return false; }
void cdc_puts(const char *s) { fputs(s, stdout); }
void cdc_fmt_packed(const char *f, ...) /* not packed here; the formats that printf reads otherwise are not in text.c */
{
    va_list ap;
    va_start(ap, f);
    vprintf(f + 1, ap);
    va_end(ap);
}
void cdc_putu(uint32_t v) { printf("%u", v); }
int settings_save(void) { return 0; }
int guard_flash_erase_page(uint32_t a) { (void)a; memset(host_words, 0xFF, sizeof host_words); return 0; }
int guard_flash_program_word(uint32_t a, uint32_t v) { host_words[(a - 0x0803D000u) / 4] &= v; return 0; }
int akey_from_slot(int g, int c)
{
    for (int k = 0; k < nkeys; k++)
        if (akey_tab_g[k] == g && akey_tab_c[k] == c)
            return k;
    return -1;
}
uint8_t keymap_code(int k);
uint8_t keymap_code(int k) { return k < nkeys ? keymap_fun68[akey_tab_g[k]][akey_tab_c[k]] : 0; }
static int key_of(uint8_t code)
{
    for (int k = 0; k < nkeys; k++)
        if (keymap_code(k) == code)
            return k;
    return -1;
}

/* ---- the computer: ABC and the Mac's own "Russian" ---- */
static const uint8_t codes[] = {4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32,
                                33, 34, 35, 36, 37, 38, 39, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38};
static const char *const shown[4] = {
    "abcdefghijklmnopqrstuvwxyz1234567890 -=[]\\;'`,./", "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*() _+{}|:\"~<>?",
    "фисвуапршолдьтщзйкыегмцчня1234567890 -=хъёжэ]бю/", "ФИСВУАПРШОЛДЬТЩЗЙКЫЕГМЦЧНЯ!\"№%:,.;() _+ХЪЁЖЭ[БЮ?"};
#define NC (int)sizeof codes
static uint32_t cp[4][64];

static uint32_t utf8(const unsigned char **p)
{
    const unsigned char *u = *p;
    uint32_t c = *u++;
    int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
    c &= more == 3 ? 7 : more == 2 ? 15 : more == 1 ? 31 : 127;
    while (more-- && (*u & 0xC0) == 0x80)
        c = c << 6 | (*u++ & 63);
    *p = u;
    return c;
}

static uint32_t screen[1 << 21];
static long shown_n, erased, tapped;
static bool caps, other; /* Caps Lock; LAYOUT_SWITCH: the second layout */
static uint32_t caps_need, caps_since, caps_led = 3; /* ms the key must be held to count; until the report comes back */

static void computer(uint8_t mod, const uint8_t *keys, const uint8_t *was)
{
    for (int i = 0; i < 6; i++) {
        uint8_t c = keys[i];
        if (!c || memchr(was, c, 6))
            continue;
        tapped++;
        if (c == 0x39) {
            caps_since = ms;
            if (!caps_need) caps = !caps;
        } else if (c == 0x2C && (mod & 1)) {
            other = !other;
        } else if (c == 0x2A) {
            if (shown_n) { shown_n--; erased++; }
        } else if (c == 0x28) {
            screen[shown_n++] = '\n';
        } else {
            bool ru = settings.layout_how == LAYOUT_CAPS ? caps : settings.layout_how == LAYOUT_RALT ? (mod & 0x40) != 0 : other;
            for (int j = 0; j < NC; j++)
                if (codes[j] == c)
                    screen[shown_n++] = cp[(ru ? 2 : 0) + ((mod & 0x22) != 0)][j];
        }
    }
}

/* ---- the keyboard around text.c: keyboard.c in short ---- */
static bool held[AKEYS], staged[AKEYS];
static uint8_t mods, last_mod, last_keys[6];

static void scan(void)
{
    if (text_wait())
        return;
    uint8_t mod = mods, keys[6] = {0};
    int n = 0;
    for (int k = 0; k < nkeys; k++)
        if (held[k] && !staged[k] && n < 6)
            keys[n++] = keymap_code(k);
    if (text_live)
        n = text_codes(&mod, keys, n, 6);
    if (mod != last_mod || memcmp(keys, last_keys, 6)) {
        computer(mod, keys, last_keys);
        if (!memchr(keys, 0x39, 6)) caps_since = 0;
        last_mod = mod;
        memcpy(last_keys, keys, 6);
    }
    if (text_live)
        text_sent();
}

static void run(uint32_t n)
{
    while (n--) {
        for (int i = 0; i < 4; i++) {
            scan();
            host_cycles += 216000 / 4;
        }
        ms++;
        if (caps_need && caps_since && ms - caps_since >= caps_need) { caps = !caps; caps_since = 0; }
        static uint32_t led_ms;
        if (text_caps == caps)
            led_ms = ms;
        else if (ms - led_ms >= caps_led)
            text_caps = caps; /* the report about Caps Lock takes its time */
        predict_task();
        text_task(ms);
    }
}

static void settle(void) /* the typist looks once the letters stand still */
{
    run(60);
    for (int i = 0; i < 2000 && (q_in != q_out || text_caps != caps); i++)
        run(1);
    run(5);
}

static void press(int k)
{
    predict_key(keymap_code(k), true);
    held[k] = true;
    staged[k] = text_press(k, keymap_code(k), mods);
}

static void release(int k)
{
    if (!held[k])
        return;
    predict_key(keymap_code(k), false);
    held[k] = false;
    if (staged[k])
        text_release(k);
    staged[k] = false;
}

static bool is_letter_of(uint32_t c, int *ru)
{
    if ((c | 32) >= 'a' && (c | 32) <= 'z') { *ru = 0; return true; }
    if ((c >= 0x410 && c <= 0x44F) || c == 0x401 || c == 0x451) { *ru = 1; return true; }
    return false;
}

static void print(const uint32_t *t, long n)
{
    for (long i = 0; i < n; i++)
        if (t[i] < 128) putchar(t[i] < 32 ? '|' : (int)t[i]);
        else if (t[i] < 0x800) printf("%c%c", (int)(0xC0 | t[i] >> 6), (int)(0x80 | (t[i] & 63)));
        else putchar('?');
}

/* the screen holds the text from `from` on; a letter typed ahead may follow it */
static bool right(long typed, long from, const uint32_t *want)
{
    return (shown_n == typed || ((settings.cheats & CHEAT_TACHYON) && shown_n == typed + 1)) &&
           !memcmp(screen + from, want + from, (size_t)(typed - from) * 4);
}

/* any keys in any order at any pace: whatever the keyboard thinks is on the screen must be there */
static int fuzz(int seconds)
{
    static const uint8_t other_keys[] = {0x2A, 0x2A, 0x2A, 0x28, 0x2C, 0x2C, 0x39, 0x29, 0x4F, 0x50, 0x2B};
    clock_t end = clock() + seconds * CLOCKS_PER_SEC;
    long steps = 0, astray = 0, checks = 0, chars = 0;
    static uint32_t since[AKEYS];
    while (clock() < end) {
        for (int burst = 0; burst < 200; burst++, steps++) {
            int what = rand() % 100, k = rand() % nkeys;
            if (what < 45) {
                uint8_t code = rand() % 5 ? (uint8_t)(4 + rand() % 26) : rand() % 3 ? keymap_code(k) : other_keys[rand() % sizeof other_keys];
                k = key_of(code);
                if (k >= 0 && !held[k] && code < 0xE0) { press(k); since[k] = ms; }
                if (code == 0x39 && !(settings.cheats & CHEAT_LAYOUT)) run(caps_need + caps_led + 5); /* the user waits for it too */
            } else if (what < 85) {
                for (int i = 0; i < nkeys; i++)
                    if (held[(k + i) % nkeys]) { release((k + i) % nkeys); break; }
            } else if (what < 89) {
                mods = rand() % 3 ? 0x02 : rand() % 2 ? 0x20 : 0x01;
                if (mods == 1) text_press(key_of(0xE0), 0xE0, 0);
            } else if (what < 94) {
                mods = 0;
            } else if (what < 96) {
                text_action(ACT_TEXT_FIX);
            } else if (what < 97 && (settings.cheats & CHEAT_BACK)) {
                text_action(ACT_TEXT_BACK);
            } else if (what < 98 && rand() % 20 == 0) {
                uint8_t was = settings.cheats;
                text_set((uint8_t)(rand() & CHEAT_ALL));
                if (settings.cheats & ~was & CHEAT_LAYOUT) other = false; /* turned on from the Latin layout: as the manual says */
            } else if (what < 99 && rand() % 10 == 0) {
                text_other();
            }
            for (int i = 0; i < nkeys; i++) /* Backspace held repeats on a computer; this one does not */
                if (held[i] && ms - since[i] > 200) release(i);
            run((uint32_t)(rand() % 4 ? rand() % 40 : rand() % 400));
        }
        for (int i = 0; i < nkeys; i++) release(i);
        mods = 0;
        run(3000);
        checks++;
        chars += shown_n;
        if (settings.layout_how == LAYOUT_SWITCH && (settings.cheats & CHEAT_LAYOUT) && host_ru != other) {
            astray++; /* two "wrong language" in a row, at random here: it takes the computer to be elsewhere, as it should */
            text_command(other ? "host ru" : "host en");
            shown_n = 0;
            text_other();
            run(50);
            continue;
        }
        const uint32_t *t = screen + shown_n - scr_n;
        bool same = (uint32_t)shown_n >= scr_n && q_in == q_out && ndown == 0;
        for (uint32_t i = 0; i < scr_n && same; i++) {
            uint8_t ch = scr[i];
            bool ru = settings.cheats & CHEAT_LAYOUT ? ch >= CH_RU : settings.layout_how == LAYOUT_CAPS ? caps : settings.layout_how == LAYOUT_SWITCH && other;
            int j = 0;
            while (codes[j] != ch_code(ch) && j < NC - 1) j++;
            same = neutral(ch) || ch_code(ch) == 0x64 || t[i] == cp[(ru ? 2 : 0) + (ch % CH_RU >= CH_SHIFT)][j];
        }
        if (!same) {
            printf("step %ld: the keyboard believes %u characters, the screen ends with ", steps, scr_n);
            print(screen + (shown_n > 60 ? shown_n - 60 : 0), shown_n > 60 ? 60 : shown_n);
            printf("; queue %u, down %u, cheats %u\n", (uint8_t)(q_in - q_out), ndown, settings.cheats);
            return 1;
        }
        shown_n = 0; /* a fresh page */
        text_other();
        run(50);
    }
    printf("fuzz: %ld steps, %ld checks (%ld put right by `host`), %ld characters: the keyboard always knew what was on the screen\n", steps, checks, astray, chars);
    return 0;
}

/* "give back what I lost": pieces of random letters, lost, then asked for once or several times */
static int back_test(void)
{
    static uint32_t piece[6][300], want[2000];
    long total = 0;
    for (int round = 0; round < 400; round++) {
        text_command("forget");
        int pieces = 1 + rand() % 5, len[6];
        bool enter[6];
        for (int p = 0; p < pieces; p++) {
            shown_n = 0;
            for (int i = 1 + rand() % 250; i > 0; i--) {
                int k = key_of(rand() % 6 ? (uint8_t)(4 + rand() % 26) : 0x2C);
                mods = rand() % 9 ? 0 : 2;
                press(k); run((uint32_t)(20 + rand() % 60)); release(k); mods = 0; run((uint32_t)(rand() % 60));
            }
            settle();
            enter[p] = rand() % 2;
            int k = key_of(enter[p] ? 0x28 : 0x29); /* sent, or thrown away with Esc */
            press(k); run(30); release(k); run(3000); /* the last word may still have changed its language */
            len[p] = (int)shown_n - enter[p];
            memcpy(piece[p], screen, (size_t)len[p] * 4);
        }
        shown_n = 0;
        int asks = 1 + rand() % pieces;
        for (int a = 0; a < asks; a++) {
            text_action(ACT_TEXT_BACK);
            run(100);
            for (int i = 0; i < 20000 && playing; i++) run(1);
            settle();
        }
        long n = 0;
        for (int p = pieces - asks; p < pieces; p++) {
            memcpy(want + n, piece[p], (size_t)len[p] * 4);
            n += len[p];
            if (p + 1 < pieces) want[n++] = ' '; /* where the Enter or the Esc was */
        }
        total += n;
        if (n != shown_n || memcmp(want, screen, (size_t)n * 4)) {
            printf("round %d: %d of %d pieces: wanted %ld characters ", round, asks, pieces, n);
            print(want, n > 80 ? 80 : n);
            printf(" got %ld ", shown_n);
            print(screen, shown_n > 80 ? 80 : shown_n);
            puts("");
            return 1;
        }
        text_other();
    }
    printf("back: 400 rounds, %ld characters, all given back exactly\n", total);
    return 0;
}

int main(int argc, char **argv)
{
    static char buf[1 << 22];
    static uint32_t want[1 << 21];
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            if (keyname_fun68(g, c)[0]) {
                akey_tab_g[nkeys] = (uint8_t)g;
                akey_tab_c[nkeys++] = (uint8_t)c;
            }
    for (int i = 0; i < 4; i++) {
        const unsigned char *p = (const unsigned char *)shown[i];
        for (int j = 0; j < NC; j++)
            cp[i][j] = utf8(&p);
    }
    memset(host_words, 0xFF, sizeof host_words);
    unsigned seed = 1;
    int show_n = 0, show_lost = 0, fuzz_s = 0, drift = 0;
    for (int i = 1; i < argc; i++) {
        static const char *const names[5] = {"layout", "clip", "dqd", "tachyon", "back"};
        for (int j = 0; j < 5; j++)
            if (!strcmp(argv[i], names[j])) settings.cheats |= (uint8_t)(1 << j);
        if (!strcmp(argv[i], "ralt")) settings.layout_how = LAYOUT_RALT;
        if (!strcmp(argv[i], "switch")) settings.layout_how = LAYOUT_SWITCH;
        if (!strcmp(argv[i], "70")) settings.tachyon = 1;
        if (!strcmp(argv[i], "50")) settings.tachyon = 2;
        if (!strcmp(argv[i], "slowcaps")) { caps_need = 60; caps_led = 20; }
        if (!strcmp(argv[i], "seed")) seed = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "show")) show_n = atoi(argv[++i]);
        else if (!strcmp(argv[i], "fuzz")) fuzz_s = atoi(argv[++i]);
        else if (!strcmp(argv[i], "drift")) drift = atoi(argv[++i]); /* switch: someone else changes the layout every N words */
        else if (!strcmp(argv[i], "lost")) show_lost = atoi(argv[++i]);
    }
    srand(seed);
    text_caps_known = settings.layout_how == LAYOUT_CAPS;
    ms = 10000;
    text_apply();
    if (argc > 1 && !strcmp(argv[1], "backtest"))
        return back_test();
    if (fuzz_s)
        return fuzz(fuzz_s);
    size_t len = fread(buf, 1, sizeof buf - 1, stdin);
    buf[len] = 0;
    long n = 0, words = 0, switches = 0, fixes = 0, lost = 0, slips = 0;
    int lang = 0, word_from = 0, prev_k = -1;
    for (const unsigned char *p = (const unsigned char *)buf; *p && n < (1 << 20);) {
        uint32_t c = utf8(&p);
        if (c == '\t' || c == '\r') c = ' ';
        if (n && want[n - 1] == '\n' && c == '\n') continue;
        want[n++] = c;
    }
    long total = n, typed = 0, open_from = 0, signs = 0, drifts = 0, astray = 0, belief = 0;
    bool opens = true; /* only signs since the last space */
    bool in_word = false;
    for (long i = 0; i <= total; i++) {
        uint32_t c = i < total ? want[i] : ' ';
        int l = lang, ru;
        bool is_letter = is_letter_of(c, &ru);
        if (is_letter) {
            l = ru;
        } else if (i == 0 || want[i - 1] == ' ' || want[i - 1] == '\n') { /* a quote or a bracket goes with its word */
            for (long j = i; j < total && want[j] != ' ' && want[j] != '\n'; j++)
                if (is_letter_of(want[j], &ru)) { l = ru; break; }
        }
        uint8_t code = 0;
        int sh = 0;
        for (int s = 0; s < 2 && !code; s++)
            for (int j = 0; j < NC; j++)
                if (cp[l * 2 + s][j] == c) { code = codes[j]; sh = s; break; }
        if (c == '\n') code = 0x28;
        /* the keys of letters in either language: the keyboard sees one word in a run of them */
        bool part = (code >= 4 && code <= 0x1D) || (code >= 0x2F && code <= 0x37 && code != 0x32 && code != 0x35);
        if (!code || code == 0x35 || (part && in_word && l != lang)) { /* on no key of ours; two languages in one run */
            c = ' ';
            code = 0x2C;
            sh = 0;
            part = is_letter = false;
            l = lang;
        }
        if (part && !in_word) {
            in_word = true;
            word_from = (int)(opens ? open_from : typed);
            opens = false;
            words++;
            if (is_letter && l != lang) switches++;
        }
        bool ended = in_word && !part;
        if (ended) in_word = false;
        if (code != 0x2C && code != 0x28) lang = l;
        int key = -1;
        want[typed++] = c;
        key = key_of(code);
        if (!(settings.cheats & CHEAT_LAYOUT)) caps = lang; /* switched by hand, as ever */
        run((uint32_t)(30 + rand() % 120));
        if (rand() % 3 && prev_k >= 0) { release(prev_k); prev_k = -1; run((uint32_t)(rand() % 20)); }
        if (rand() % 60 == 0 && in_word && !sh) { /* a slip: a wrong key, noticed, taken back */
            int bad = key_of((uint8_t)(4 + rand() % 26));
            if (bad != prev_k && bad != key) {
                slips++;
                press(bad); run(40); release(bad); run(60);
                press(key_of(0x2A)); run(30); release(key_of(0x2A)); run(40);
            }
        }
        if (key == prev_k && prev_k >= 0) { release(prev_k); prev_k = -1; run(10); }
        mods = sh ? 0x02 : 0;
        if (sh) run(8);
        press(key);
        run((uint32_t)(rand() % 12));
        if (sh) { run(20); mods = 0; }
        if (prev_k >= 0) release(prev_k);
        prev_k = key;
        if (ended) { /* the typist looks at the word just finished */
            settle();
            if (!right(typed, word_from, want)) {
                if (show_n-- > 0) {
                    printf("fix: ");
                    print(want + word_from, typed - word_from);
                    puts("");
                }
                fixes++;
                text_action(ACT_TEXT_FIX);
                settle();
                if (!right(typed, word_from, want)) {
                    if (show_lost-- > 0) {
                        printf("lost: want ");
                        print(want + word_from, typed - word_from);
                        printf(", screen ");
                        print(screen + word_from, shown_n - word_from);
                        printf(", before ");
                        print(want + (word_from > 20 ? word_from - 20 : 0), 20);
                        puts("");
                    }
                    lost++;
                    while (shown_n > word_from) shown_n--; /* start over from here: count it once */
                    memcpy(screen + word_from, want + word_from, (size_t)(typed - word_from) * 4);
                    shown_n = typed;
                    text_other();
                    run(50);
                }
            }
            word_from = (int)typed;
        }
        if (code == 0x2C || code == 0x28) {
            if (opens) { /* signs alone: nothing says which language, the typist lives with it or uses the action before */
                settle();
                for (long j = open_from; j < typed && j < shown_n; j++)
                    if (screen[j] != want[j]) { signs++; want[j] = screen[j]; }
            }
            opens = true;
            open_from = typed;
            settle();
            if (settings.layout_how == LAYOUT_SWITCH && (settings.cheats & CHEAT_LAYOUT)) {
                belief += host_ru != other;
                if (host_ru != other && !astray) astray = words;
                if (host_ru == other) astray = 0;
                if (drift && rand() % drift == 0) { other = !other; drifts++; }
            }
        }
    }
    if (settings.layout_how == LAYOUT_SWITCH)
        printf("the layout changed %ld times from outside; %.1f words typed astray after each\n", drifts, drifts ? (double)belief / drifts : (double)belief);
    if (prev_k >= 0) release(prev_k);
    run(2000);
    bool same = shown_n == typed && !memcmp(screen, want, (size_t)typed * 4);
    printf("%ld characters, %ld words, %ld slips; by hand %ld switches; fixes %ld (%.1f per 1000 words), not fixable %ld; "
           "signs %ld; erased %.2f per 100 characters; the screen %s\n", typed, words, slips, switches, fixes, 1000.0 * fixes / words, lost, signs,
           100.0 * erased / typed, same ? "holds the text" : "DIFFERS");
    if (!same) {
        long i = 0;
        while (i < typed && i < shown_n && screen[i] == want[i]) i++;
        printf("first difference at %ld of %ld (screen %ld): want ", i, typed, shown_n);
        print(want + (i > 20 ? i - 20 : 0), 40);
        printf(", screen ");
        print(screen + (i > 20 ? i - 20 : 0), 40);
        puts("");
    }
    text_command("json");
    return !same || lost;
}
