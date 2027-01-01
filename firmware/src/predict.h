/* Next-key prediction for the "predict" backlight demo (docs/08-demos.md): the keyboard sees only physical keys,
 * so it reads what is typed both ways (English and Russian ЙЦУКЕН on the same keys), tells from the letter statistics
 * which one it is, and offers the 4 likeliest next keys of that one. The model: tools/gen_predict.py. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { PRED_EN, PRED_RU };

void predict_key(uint8_t hid_code, bool down); /* every key press and release that reaches the host: only noted here */
void predict_task(void);                       /* once a tick, after the scan: works out what the noted keys change */
void predict_reset(void);
int predict_lang(void);                        /* PRED_EN / PRED_RU: the layout that explains the typing better */
int predict_balance(void);                    /* decayed cost of the recent keys in English minus Russian: > 0 = Russian */
uint32_t predict_idle_ms(void);                /* since the last key that changed the context */
/* the likeliest next keys: HID codes (space = word end) and probability 0..255, best first; returns how many */
int predict_next(uint8_t codes[4], uint8_t p[4]);
int predict_sure(void);                        /* how often the first of them is right here: PRED_SURE_* */
enum { PRED_SURE_NO, PRED_SURE_50, PRED_SURE_70, PRED_SURE_80 }; /* below 50 %, from 50, 70, 80 % */
void predict_force(int lang);                  /* the language is known (text.c), -1 = tell it from the keys */
const char *predict_letter(uint8_t hid_code, int lang); /* "a", "ф", " " (UTF-8), "" if none */
void predict_context(char *out, int size);    /* the current word as the keyboard thinks it is typed */
void predict_type(const char *utf8);          /* console test: text as if typed on these keys */
/* live, since `predict reset`: keys typed in that layout, how many were the top guess, how many among the 4 lit */
void predict_stats(int lang, uint32_t *n, uint32_t *top1, uint32_t *top4);
