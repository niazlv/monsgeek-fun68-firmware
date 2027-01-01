#include "demos.h"
#include "keyboard.h"
#include <string.h>
#include "actuation.h"
#include "analog.h"
#include "fw.h"
#include "keymap_fun68.h"
#include "leds.h"
#include "predict.h"
#include "settings.h"
#include "typing.h"
#include "words.h"

#define DWT_CYCCNT (*(volatile uint32_t *)0xE0001004u)

static int demo;
uint16_t demo_magnet_fs = 40;
static uint8_t fb[LED_COUNT][3]; /* the frame: demos add colours, then it goes to leds_set */
static int8_t key_led[AKEYS];    /* LED of each analog key */

static const char names[] = "off\0depth\0magnet\0scales\0snake\0predict\0heat\0host\0soft\0";

const char *demo_name(int d)
{
    return d >= 0 && d < DEMO_COUNT ? word_at(names, d) : "?";
}

int demo_get(void)
{
    return demo;
}

bool demo_takes_keys(void)
{
    return demo == DEMO_MAGNET || demo == DEMO_SCALES || demo == DEMO_SNAKE;
}

static void add(int led, uint32_t r, uint32_t g, uint32_t b)
{
    if (led < 0 || led >= LED_COUNT)
        return;
    uint32_t v[3] = {fb[led][0] + r, fb[led][1] + g, fb[led][2] + b};
    for (int i = 0; i < 3; i++)
        fb[led][i] = (uint8_t)(v[i] > 255u ? 255u : v[i]);
}

static void map_leds(void)
{
    static bool done;
    if (done)
        return;
    for (int k = 0; k < AKEYS; k++) {
        uint8_t l = ledmap_fun68[akey_tab_g[k]][akey_tab_c[k]];
        key_led[k] = l == 0xFF ? -1 : (int8_t)l;
    }
    done = true;
}

/* a number 0..999 on the number row, one digit after another like a blinking clock: the digit key lights 450 ms,
 * dark 150 ms (so 1 1 7 reads as two blinks of "1"), a 900 ms pause after the last. Colour = place: hundreds red, tens
 * green, units blue. (The first version lit all digits at once in place colours: 172 read as "1 2 7", left to right.) */
static void show_number(uint32_t n, uint32_t now)
{
    if (n > 999u)
        n = 999u;
    static const uint8_t pos_of_digit[10] = {10, 1, 2, 3, 4, 5, 6, 7, 8, 9}; /* group 0: "1" at 1 .. "0" at 10 */
    static const uint8_t place_rgb[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 80, 255}};
    uint8_t dig[3];
    int len = 0;
    if (n >= 100u)
        dig[len++] = (uint8_t)(n / 100u);
    if (n >= 10u)
        dig[len++] = (uint8_t)(n / 10u % 10u);
    dig[len++] = (uint8_t)(n % 10u);
    uint32_t period = (uint32_t)len * 600u + 900u, ph = now % period;
    if (ph >= (uint32_t)len * 600u || ph % 600u >= 450u)
        return;
    int i = (int)(ph / 600u), place = 3 - len + i;
    add(ledmap_fun68[0][pos_of_digit[dig[i]]], place_rgb[place][0], place_rgb[place][1], place_rgb[place][2]);
}

/* ---- depth gauge ---- */
static uint16_t hold_um[AKEYS]; /* the colour falls back slower than the key: a press leaves a short trail */

static void render_depth(void)
{
    for (int k = 0; k < AKEYS; k++) {
        uint32_t um = akey_v_um[k], h = hold_um[k];
        h = um > h ? um : (h > 140u ? h - 140u : 0u); /* full travel fades in ~0.4 s at 60 frames/s */
        hold_um[k] = (uint16_t)h;
        if (h < 200u) {
            add(key_led[k], 0, 0, 14); /* resting: a faint blue, so the board looks alive */
            continue;
        }
        uint32_t t = h * 255u / AKEY_TRAVEL_UM; /* 0..255 over the travel: green -> yellow -> red */
        uint32_t r = t < 128u ? t * 2u : 255u, g = t < 128u ? 255u : (255u - t) * 2u;
        bool past = um >= actuation_point_um(k); /* this key types now */
        uint32_t s = past ? 256u : 110u;
        add(key_led[k], r * s >> 8, g * s >> 8, past ? 40u : 0u);
    }
}

/* ---- magnetometer ---- */
int32_t demo_field_permille(int k)
{
    int32_t rest = akey_v_rest[k];
    return rest > 0 ? akey_v_delta[k] * 1000 / rest : 0;
}

static void render_magnet(void)
{
    int32_t fs = demo_magnet_fs < 10u ? 10 : demo_magnet_fs, th = 5; /* rest noise is ~3 per mille */
    for (int k = 0; k < AKEYS; k++) {
        int32_t d = demo_field_permille(k), m = d < 0 ? -d : d;
        if (m < th) {
            add(key_led[k], 4, 4, 4);
            continue;
        }
        int32_t v = (m - th) * 255 / (fs - th);
        v = v > 255 ? 255 : v;
        if (d > 0)
            add(key_led[k], (uint32_t)v, (uint32_t)v / 10u, 0); /* like the key's own magnet: red */
        else
            add(key_led[k], 0, (uint32_t)v / 6u, (uint32_t)v);  /* the other pole: blue */
    }
}

/* ---- scales: F = preload + k * x on every key that moved, plus the hidden part ---- */
uint32_t demo_preload_mg(void)
{
    return settings.scale_preload_cg ? settings.scale_preload_cg * 10u : SPRING_PRELOAD_MGF;
}

bool demo_moved(int k)
{
    return akey_v_um[k] >= SCALES_MIN_UM;
}

bool demo_hidden(int k) /* not moved, but a moved key on both sides in its row (2 keys away at most) or column */
{
    map_leds();
    int l = key_led[k];
    if (l < 0 || demo_moved(k))
        return false;
    int x = led_x[l], y = led_y[l];
    bool left = false, right = false, up = false, down = false;
    for (int j = 0; j < AKEYS; j++) {
        int m = key_led[j];
        if (m < 0 || !demo_moved(j))
            continue;
        int dx = led_x[m] - x, dy = led_y[m] - y;
        if (dy == 0 && dx < 0 && dx >= -2)
            left = true;
        if (dy == 0 && dx > 0 && dx <= 2)
            right = true;
        if (dy == -1 && dx >= -1 && dx <= 1)
            up = true;
        if (dy == 1 && dx >= -1 && dx <= 1)
            down = true;
    }
    return (left && right) || (up && down);
}

void demo_weigh(struct weight *w)
{
    uint32_t p = demo_preload_mg(), mg = 0;
    int moved = 0, hidden = 0;
    for (int k = 0; k < AKEYS; k++) {
        if (demo_moved(k)) {
            mg += p + akey_v_um[k] * SPRING_K_MGF_PER_MM / 1000u;
            moved++;
        } else if (demo_hidden(k)) {
            hidden++;
        }
    }
    w->moved = moved;
    w->hidden = hidden;
    w->min_mg = mg;
    w->est_mg = mg + (uint32_t)hidden * p / 2u;
    w->max_mg = mg + (uint32_t)hidden * p;
}

/* Calibration over several placements of known weights: each `weigh cal G` adds the placement now on the keys,
 * and the preload is the least-squares fit over all of them: G_i = p * a_i + k part_i with a_i = moved + hidden / 2,
 * so p = sum((G_i - kpart_i) a_i) / sum(a_i^2). One placement fits itself exactly and says little: an object never
 * sits the same way twice (the same 264 g read 194 and 240 g on the same spot). In RAM; only p is saved. */
#define CAL_MAX 16
static uint32_t cal_g[CAL_MAX], cal_kmg[CAL_MAX], cal_a2[CAL_MAX]; /* a_i x 2 (half keys) */
static int cal_n;

int demo_weigh_cal_count(void)
{
    return cal_n;
}

int demo_weigh_cal(uint32_t grams)
{
    struct weight w;
    demo_weigh(&w);
    uint32_t k_mg = 0;
    for (int k = 0; k < AKEYS; k++)
        if (demo_moved(k))
            k_mg += akey_v_um[k] * SPRING_K_MGF_PER_MM / 1000u;
    if (!w.moved || grams * 1000u <= k_mg)
        return -1;
    uint32_t a2 = 2u * (uint32_t)w.moved + (uint32_t)w.hidden;
    uint32_t p1 = 2u * (grams * 1000u - k_mg) / a2;
    if (p1 < 10000u || p1 > 60000u)
        return -2; /* not a spring preload: the object is off the keys, or on the case */
    if (cal_n == CAL_MAX) { /* the oldest goes */
        memmove(cal_g, cal_g + 1, (CAL_MAX - 1) * sizeof cal_g[0]);
        memmove(cal_kmg, cal_kmg + 1, (CAL_MAX - 1) * sizeof cal_kmg[0]);
        memmove(cal_a2, cal_a2 + 1, (CAL_MAX - 1) * sizeof cal_a2[0]);
        cal_n--;
    }
    cal_g[cal_n] = grams;
    cal_kmg[cal_n] = k_mg;
    cal_a2[cal_n] = a2;
    cal_n++;
    uint64_t num = 0, den = 0; /* in half keys: p = 2 sum((G - kpart) a2) / sum(a2^2) */
    for (int i = 0; i < cal_n; i++) {
        num += (uint64_t)(cal_g[i] * 1000u - cal_kmg[i]) * cal_a2[i];
        den += (uint64_t)cal_a2[i] * cal_a2[i];
    }
    uint32_t p = (uint32_t)(2u * num / den);
    return demo_weigh_set_preload(p);
}

int demo_weigh_set_preload(uint32_t mg)
{
    if (mg && (mg < 10000u || mg > 60000u))
        return -2;
    settings.scale_preload_cg = (uint16_t)(mg / 10u);
    return settings_save() ? -3 : 0;
}

void demo_weigh_cal_reset(void)
{
    cal_n = 0;
}

static void render_scales(uint32_t now)
{
    static uint32_t shown_mg; /* smoothed, so the digits do not flicker */
    struct weight w;
    demo_weigh(&w);
    shown_mg = w.est_mg < 1000u ? w.est_mg : (shown_mg * 7u + w.est_mg) / 8u;
    for (int k = 0; k < AKEYS; k++) {
        uint32_t um = akey_v_um[k];
        if (demo_moved(k)) {
            uint32_t t = um * 200u / AKEY_TRAVEL_UM + 55u; /* loaded keys: white by load */
            add(key_led[k], t, t, t);
        } else if (demo_hidden(k)) {
            add(key_led[k], 60, 30, 0); /* touched as far as the footprint tells, too light to move: amber */
        } else {
            add(key_led[k], 3, 3, 6);
        }
    }
    if (shown_mg >= 1000u)
        show_number((shown_mg + 500u) / 1000u, now);
}

/* ---- snake on the LED grid ---- */
enum { UP, RIGHT, DOWN, LEFT };
static int8_t nb[LED_COUNT][4]; /* neighbour LED in each direction (rows wrap around, columns by nearest x) */
static int8_t dir_key[4][2];    /* analog keys steering each way: arrow and WASD */
static uint8_t body[LED_COUNT], occ[LED_COUNT];
static int head, len, dir, next_dir, food;
static uint32_t score, step_at, over_at, rng = 0x9E3779B9u;
static bool over, won;

static uint32_t rnd(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

static void snake_grid(void)
{
    static bool done;
    if (done)
        return;
    for (int i = 0; i < LED_COUNT; i++) {
        int x = led_x[i], y = led_y[i];
        int best_r = -1, best_l = -1, rx = 99, lx = -99, first = -1, last = -1, fx = 99, lxx = -99;
        for (int j = 0; j < LED_COUNT; j++) {
            if (led_y[j] != y || j == i)
                continue;
            int xj = led_x[j];
            if (xj > x && xj < rx) { rx = xj; best_r = j; }
            if (xj < x && xj > lx) { lx = xj; best_l = j; }
            if (xj < fx) { fx = xj; first = j; }
            if (xj > lxx) { lxx = xj; last = j; }
        }
        nb[i][RIGHT] = (int8_t)(best_r >= 0 ? best_r : first); /* off the right edge: back on the left */
        nb[i][LEFT] = (int8_t)(best_l >= 0 ? best_l : last);
        for (int d = UP; d <= DOWN; d += 2) {
            int ty = (y - 1 + (d == UP ? 4 : 1)) % 5 + 1, best = -1, bd = 99;
            for (int j = 0; j < LED_COUNT; j++) {
                if (led_y[j] != ty)
                    continue;
                int dx = led_x[j] - x;
                dx = dx < 0 ? -dx : dx;
                if (dx < bd) { bd = dx; best = j; }
            }
            nb[i][d] = (int8_t)best;
        }
    }
    for (int d = 0; d < 4; d++)
        for (int i = 0; i < 2; i++)
            dir_key[d][i] = (int8_t)akey_from_name(word_at("Up\0W\0Right\0D\0Down\0S\0Left\0A\0", 2 * d + i));
    done = true;
}

static void place_food(void)
{
    if (len >= LED_COUNT) {
        food = -1;
        return;
    }
    int f;
    do
        f = (int)(rnd() % LED_COUNT);
    while (occ[f]);
    food = f;
}

static void snake_start(void)
{
    rng ^= DWT_CYCCNT;
    memset(occ, 0, sizeof occ);
    int start = ledmap_fun68[2][5]; /* G */
    head = 0;
    len = 3;
    int cell = start;
    for (int i = 0; i < len; i++) { /* the tail trails to the left */
        body[(head - i + LED_COUNT) % LED_COUNT] = (uint8_t)cell;
        occ[cell] = 1;
        cell = nb[cell][LEFT];
    }
    dir = next_dir = RIGHT;
    score = 0;
    over = won = false;
    step_at = fw_millis();
    place_food();
}

static uint32_t throttle_um(int d) /* how deep the keys of a direction are pressed */
{
    uint32_t m = 0;
    for (int i = 0; i < 2; i++)
        if (dir_key[d][i] >= 0 && akey_v_um[dir_key[d][i]] > m)
            m = akey_v_um[dir_key[d][i]];
    return m;
}

static void snake_step(void)
{
    dir = next_dir;
    int to = nb[body[head]][dir];
    bool eat = to == food;
    if (!eat) { /* the tail leaves its cell first */
        int tail = (head - len + 1 + LED_COUNT) % LED_COUNT;
        occ[body[tail]] = 0;
    }
    if (occ[to]) {
        over = true;
        over_at = fw_millis();
        if (!eat)
            occ[body[(head - len + 1 + LED_COUNT) % LED_COUNT]] = 1;
        return;
    }
    head = (head + 1) % LED_COUNT;
    body[head] = (uint8_t)to;
    occ[to] = 1;
    if (eat) {
        len++;
        score++;
        place_food();
        if (food < 0) {
            won = over = true;
            over_at = fw_millis();
        }
    }
}

static void render_snake(uint32_t now)
{
    if (!over) {
        /* 260 ms per step resting, down to 80 ms with the direction key at the bottom: an analog throttle */
        uint32_t period = 260u - throttle_um(dir) * 180u / AKEY_TRAVEL_UM;
        if (now - step_at >= period) {
            step_at = now;
            snake_step();
        }
    }
    uint32_t since = now - over_at;
    bool flash = over && since < 1200u && (since / 150u) % 2u == 0u;
    for (int i = 0; i < len; i++) {
        int cell = body[(head - i + LED_COUNT) % LED_COUNT];
        if (flash)
            add(cell, won ? 255u : 255u, won ? 200u : 0u, 0);
        else if (over && since >= 1200u)
            add(cell, 0, 20, 0);
        else if (i == 0)
            add(cell, 160, 255, 60);                       /* head */
        else
            add(cell, 0, 200u - (uint32_t)i * 120u / (uint32_t)len, 0);
    }
    if (!over && food >= 0) {
        uint32_t p = now % 600u, v = p < 300u ? 120u + p / 2u : 270u - (p - 300u) / 2u; /* pulsing */
        add(food, v, 0, v / 8u);
    }
    if (over && since >= 1200u)
        show_number(score, now); /* until an arrow starts the next game */
}

uint32_t demo_snake_score(void)
{
    return score;
}

/* ---- predict: the likeliest next keys ---- */
static int led_of(uint8_t code) /* the key that types this code now (remaps included) */
{
    for (int k = 0; k < AKEYS; k++)
        if (keymap_code(k) == code && ledmap_fun68[akey_group(k)][akey_pos(k)] != 0xFF)
            return ledmap_fun68[akey_group(k)][akey_pos(k)];
    return -1;
}

static void render_predict(void)
{
    uint8_t codes[4], p[4];
    bool ru = predict_lang() == PRED_RU;
    uint32_t idle = predict_idle_ms();
    if (idle > 8000u) /* nothing typed for a while: only a faint hint of the guessed layout */
        return;
    uint32_t fade = idle < 5000u ? 256u : (8000u - idle) * 256u / 3000u;
    int n = predict_next(codes, p);
    for (int i = 0; i < n; i++) {
        uint32_t s = (uint32_t)p[i] * 256u / p[0]; /* the best guess full, the others by their probability */
        s = (s < 50u ? 50u : s) * fade >> 8;
        if (ru)
            add(led_of(codes[i]), 255u * s >> 8, 100u * s >> 8, 0);
        else
            add(led_of(codes[i]), 0, 140u * s >> 8, 255u * s >> 8);
    }
}

/* ---- typing heat map: view 0 = presses and bottom-outs, view 1 = errors ---- */
static int heat_view;

static void render_heat(void)
{
    uint32_t most = 0;
    for (int k = 0; k < AKEYS; k++)
        most = typing_presses(k) > most ? typing_presses(k) : most;
    if (!most)
        return;
    int lmost = 32 - __builtin_clz(most); /* log2 brightness: a key pressed 1/16 as often still shows */
    for (int k = 0; k < AKEYS; k++) {
        uint32_t n = typing_presses(k);
        if (!n) {
            add(key_led[k], 0, 0, 3);
            continue;
        }
        int l = 32 - __builtin_clz(n);
        uint32_t v = 40u + (uint32_t)(l * 215 / lmost);
        if (heat_view) { /* errors: share of presses taken back by Backspace, 25 % = full red */
            uint32_t e = typing_erased(k) * 1020u / n;
            e = e > 255u ? 255u : e;
            add(key_led[k], e * v >> 8, 0, (255u - e) * v >> 9);
            continue;
        }
        uint32_t share = typing_bottoms(k) * 255u / n; /* 0 = never to the bottom .. 255 = always */
        add(key_led[k], share * v >> 8, (255u - share) * v >> 8, 0);
    }
}

/* ---- light touch: green = typed without bottoming out, red = to the bottom ---- */
static void render_soft(uint32_t now)
{
    for (int k = 0; k < AKEYS; k++) {
        uint32_t um = akey_v_um[k], rel;
        if (um >= TYPING_BOTTOM_UM) {
            add(key_led[k], 255, 0, 0);
            continue;
        }
        if (um >= actuation_point_um(k)) {
            add(key_led[k], 0, 200, 40);
            continue;
        }
        uint32_t peak = typing_last_peak(k, &rel), age = now - rel;
        if (rel && age < 400u) { /* the press that just ended, fading */
            uint32_t f = (400u - age) * 255u / 400u;
            if (peak >= TYPING_BOTTOM_UM)
                add(key_led[k], f, 0, 0);
            else
                add(key_led[k], 0, f * 200u >> 8, f * 40u >> 8);
        } else {
            add(key_led[k], 2, 2, 5);
        }
    }
}

/* ---- host overlay ---- */
static uint8_t overlay[LED_COUNT][3];

void demo_light(int k, uint8_t r, uint8_t g, uint8_t b)
{
    map_leds();
    for (int i = 0; i < AKEYS; i++)
        if ((k < 0 || i == k) && key_led[i] >= 0) {
            overlay[key_led[i]][0] = r;
            overlay[key_led[i]][1] = g;
            overlay[key_led[i]][2] = b;
        }
    demo = DEMO_HOST;
}

void demo_light_clear(void)
{
    memset(overlay, 0, sizeof overlay);
}

static void render_host(void)
{
    memcpy(fb, overlay, sizeof fb);
}

/* ---- switching, keys, frame ---- */
void demo_set(int d)
{
    if (d < 0 || d >= DEMO_COUNT)
        return;
    map_leds();
    if (d == DEMO_SNAKE) {
        snake_grid();
        snake_start();
    }
    memset(hold_um, 0, sizeof hold_um);
    demo = d;
}

void demo_toggle(int want) /* the depth / magnet / ... functions (Fn+D, Fn+M ... by default) */
{
    if (want == DEMO_HEAT && demo == DEMO_HEAT && !heat_view) {
        heat_view = 1; /* the heat map again: the error map */
        return;
    }
    heat_view = 0;
    demo_set(demo == want ? DEMO_OFF : want);
}

bool demo_key(int g, int c, bool down, bool fn)
{
    const char *n = keyboard_label(g, c); /* the built-in Fn+ keys follow moved keycaps */
    if (!demo_takes_keys() && (!fn || !down)) /* what reaches the host is text: the predictor follows it always */
        predict_key(keymap_code(akey_from_slot(g, c)), down);
    if (down && fn)
        return false; /* the demos start from functions (demo_toggle, main.c), the rest of Fn+ as usual */
    if (!demo_takes_keys())
        return false;
    if (down && !strcmp(n, "Esc")) {
        demo_set(DEMO_OFF);
        return true;
    }
    if (down && demo == DEMO_SNAKE) {
        int k = akey_from_slot(g, c);
        for (int d = 0; d < 4; d++)
            if (k >= 0 && (k == dir_key[d][0] || k == dir_key[d][1])) {
                if (over) {
                    if (fw_millis() - over_at >= 1200u)
                        snake_start();
                } else if (d != (dir + 2) % 4) {
                    next_dir = d;
                }
            }
    }
    return true;
}

void demo_render(uint32_t now)
{
    memset(fb, 0, sizeof fb);
    switch (demo) {
    case DEMO_DEPTH: render_depth(); break;
    case DEMO_MAGNET: render_magnet(); break;
    case DEMO_SCALES: render_scales(now); break;
    case DEMO_SNAKE: render_snake(now); break;
    case DEMO_PREDICT: render_predict(); break;
    case DEMO_HEAT: render_heat(); break;
    case DEMO_HOST: render_host(); break;
    case DEMO_SOFT: render_soft(now); break;
    default: break;
    }
    for (int i = 0; i < LED_COUNT; i++)
        leds_set(i, fb[i][0], fb[i][1], fb[i][2]);
}
