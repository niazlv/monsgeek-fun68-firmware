/* Runs the keyboard's own predictor (firmware/src/predict.c) on the Mac over held-out text, through the same calls the
 * firmware makes. tools/gen_predict.py builds and runs it; by hand:
 *
 *   cc -O2 -Ifirmware/src -o /tmp/predict_host tools/predict_host.c firmware/src/predict.c
 *   /tmp/predict_host en.sym ru.sym     # one byte a key: 0 = boundary, 1..26 = keys A..Z, 27..32 = [ ] ; ' , .
 *
 *   /tmp/predict_host --type < lines    # each line typed as `predict type` does; prints word, guesses, counters
 *   /tmp/predict_host --fuzz            # 3 million random keys; build with -fsanitize=address,undefined
 *
 * The first prints for each text how often the next key was the 1st guess, among the first 2, 3 and 4; then how fast
 * the layout is recognised: pieces of 40 keys of the two languages in turn, letters until the guess is right and stays
 * right. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "predict.h"

static uint32_t ms;
uint32_t fw_millis(void);
uint32_t fw_millis(void) { return ms; }

static const uint8_t extra[6] = {0x2F, 0x30, 0x33, 0x34, 0x36, 0x37};
static uint8_t code_of(int s) { return s == 0 ? 0x2C : s <= 26 ? (uint8_t)(0x04 + s - 1) : extra[s - 27]; }
static void key(int s) { predict_key(code_of(s), true); predict_key(code_of(s), false); ms += 100; }

static uint8_t *load(const char *path, long *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    rewind(f);
    uint8_t *b = malloc((size_t)*n + 1);
    if (fread(b, 1, (size_t)*n, f) != (size_t)*n) exit(1);
    fclose(f);
    return b;
}

/* what the keyboard answers to the same lines: tools/predict_board.py compares */
static int type_lines(void)
{
    char line[512], word[48];
    while (fgets(line, sizeof line, stdin)) {
        line[strcspn(line, "\n")] = 0;
        predict_type(line);
        uint8_t c[4], p[4];
        int n = predict_next(c, p);
        predict_context(word, sizeof word);
        printf("%s|%s|", predict_lang() ? "Russian" : "English", word);
        for (int i = 0; i < n; i++)
            printf(" %s", c[i] == 0x2C ? "space" : predict_letter(c[i], predict_lang()));
        for (int L = 0; L < 2; L++) {
            uint32_t all, top1, top4;
            predict_stats(L, &all, &top1, &top4);
            printf("|%u %u %u", all, all ? top1 * 100u / all : 0u, all ? top4 * 100u / all : 0u);
        }
        puts("");
    }
    return 0;
}

static int fuzz(void)
{
    srand(7);
    for (long i = 0; i < 3000000; i++) {
        int r = rand() % 100; /* letters, spaces, punctuation, Backspace, anything */
        uint8_t code = (uint8_t)(r < 70   ? 4 + rand() % 26
                                 : r < 80 ? 0x2C
                                 : r < 88 ? 0x2F + rand() % 9
                                 : r < 96 ? 0x2A
                                          : rand());
        if (rand() % 200000 == 0)
            predict_reset();
        predict_key(code, true);
        predict_key(code, false);
        uint8_t c[4], p[4];
        char word[48];
        int n = predict_next(c, p);
        predict_context(word, sizeof word);
        for (int a = 0; a < n; a++) {
            int bad = !*predict_letter(c[a], PRED_RU);
            for (int b = 0; b < a; b++)
                bad |= c[a] == c[b];
            if (bad) { printf("key %ld: a repeated or unknown guess\n", i); return 1; }
        }
    }
    puts("fuzz: ok");
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--type"))
        return type_lines();
    if (argc == 2 && !strcmp(argv[1], "--fuzz"))
        return fuzz();
    if (argc != 3) { fprintf(stderr, "usage: predict_host EN.sym RU.sym\n"); return 2; }
    uint8_t *t[2];
    long n[2];
    for (int L = 0; L < 2; L++) {
        t[L] = load(argv[1 + L], &n[L]);
        long hit[4] = {0}, all = 0;
        predict_reset();
        for (long i = 0; i < n[L]; i++) {
            uint8_t c[4], p[4];
            int k = predict_next(c, p);
            if (i >= 20) { /* the layout is known by then */
                all++;
                for (int r = 0; r < k; r++)
                    if (c[r] == code_of(t[L][i])) {
                        for (int q = r; q < 4; q++) hit[q]++;
                        break;
                    }
            }
            key(t[L][i]);
        }
        uint32_t sn, s1, s4;
        predict_stats(L, &sn, &s1, &s4);
        printf("%s %ld keys:", L ? "ru" : "en", all);
        for (int q = 0; q < 4; q++)
            printf(" %.4f", (double)hit[q] / all);
        printf("; predict_stats %u %.4f %.4f\n", sn, (double)s1 / sn, (double)s4 / sn);
    }
    static int need[2][100000];
    long pieces[2] = {0}, right[2] = {0}, total[2] = {0}, pos[2] = {0};
    predict_reset();
    for (int turn = 0; turn < 40000; turn++) {
        int L = turn & 1;
        long i = pos[L] + 997; /* pieces from all over the text, each from the start of a word */
        while (i < n[L] && t[L][i]) i++;
        if (i + 60 >= n[L]) i = 0;
        pos[L] = i;
        int typed = 0, first = 0;
        for (long e = i + 40; i < e; i++) {
            key(t[L][i]);
            typed += t[L][i] != 0;
            if (predict_lang() != L) first = 0;
            else if (!first) first = typed;
            if (typed >= 10) { total[L]++; right[L] += predict_lang() == L; }
        }
        need[L][pieces[L]++] = first ? first : 99;
    }
    for (int L = 0; L < 2; L++) {
        long h[100] = {0}, s = 0;
        int med = -1, p90 = -1;
        for (long i = 0; i < pieces[L]; i++) h[need[L][i]]++;
        for (int k = 0; k < 100; k++) {
            s += h[k];
            if (med < 0 && s * 2 >= pieces[L]) med = k;
            if (p90 < 0 && s * 10 >= pieces[L] * 9) p90 = k;
        }
        printf("layout %s: right after %d letters (90 %% of the pieces: %d), on %.2f %% of keys from the 10th letter\n",
               L ? "ru" : "en", med, p90, 100.0 * right[L] / total[L]);
    }
    return 0;
}
