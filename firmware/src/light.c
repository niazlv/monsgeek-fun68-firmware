/* Lighting on the keyboard (light.h, docs/17-lighting.md). */
#include <string.h>
#include "light.h"
#include "actions.h"
#include "keyboard.h"
#include "analog.h"
#include "cdc_io.h"
#include "fw.h"
#include "fx.h"
#include "guard.h"
#include "keymap_fun68.h"
#include "leds.h"
#include "predict.h"
#include "rycompat.h"
#include "settings.h"
#include "words.h"
#include "typing.h"

#define PIC_MAGIC 0x50383646u /* "F68P" */

static struct fx_state fxs;
static uint8_t pics[LIGHT_PICS][FX_LEDS][3] __attribute__((aligned(4))); /* per LED, the order of the chain */
static uint8_t last_out[FX_LEDS][3];
static bool save_light, save_pics;
static uint32_t light_ms, pics_ms, audio_ms, screen_ms;
static uint8_t audio[16], screen[3], stream_raw[2][12];
static uint8_t prev_out[FX_LEDS][3], prev_effect; /* switching effects: 0.4 s from the old frame to the new */
static uint32_t switch_ms, press_ms[16], press_n;
static bool menu_on;      /* the lighting menu (Fn+Enter) */
static int menu_p;
static uint32_t menu_seen;

/* the app's 0..4 steps */
static const uint8_t speed_steps[5] = {16, 48, 96, 160, 255};
static const uint8_t bright_steps[5] = {0, 40, 96, 160, 255};

static int led_of_key(int k) { return ledmap_fun68[akey_group(k)][akey_pos(k)]; }

static uint32_t sum32(const uint8_t *p, uint32_t n) /* pictures only: catches an erased or half-written page */
{
    uint32_t a = 1, b = 0;
    for (uint32_t i = 0; i < n; i++) {
        a = (a + p[i]) % 65521u;
        b = (b + a) % 65521u;
    }
    return b << 16 | a;
}

void light_init(void)
{
    fx_init();
    const uint32_t *w = (const uint32_t *)LIGHT_PIC_PAGE;
    if (w[0] == PIC_MAGIC && w[1 + sizeof pics / 4] == sum32((const uint8_t *)(w + 1), sizeof pics))
        memcpy(pics, w + 1, sizeof pics);
}


static int nearest(const uint8_t *t, uint8_t v)
{
    int best = 0;
    for (int i = 1; i < 5; i++)
        if ((v > t[i] ? v - t[i] : t[i] - v) < (v > t[best] ? v - t[best] : t[best] - v))
            best = i;
    return best;
}

int light_step(bool speed)
{
    return speed ? nearest(speed_steps, settings.light.speed) : nearest(bright_steps, settings.light.bright);
}

static void changed(bool tell_app)
{
    light_ms = fw_millis();
    save_light = true;
    if (tell_app)
        ry_event(0x04, settings.light.effect); /* the app reads 0x87 again */
}

/* The depth the lighting shows is the average of one reading a millisecond over the frame (16 ms), not one reading:
 * the sensors' rest noise (J at rest: 33 of 191 readings above 0, up to 34 um) comes in short spikes, and the step
 * of the depth layer (from 60, so that a 0.1 mm touch shows after the gamma) made each one a visible red flash on a
 * dark background (31.12). Averaging takes the noise down about 4x and keeps every depth: no threshold, no limit,
 * one frame of delay. Here and not in the scan loop: the scan rate stays where it is */
static uint32_t depth_sum[AKEYS];
static uint16_t depth_n;

void light_sample(void)
{
    if (depth_n >= 64u)
        return; /* no frames (lights off): nothing to average for */
    for (int k = 0; k < AKEYS; k++)
        depth_sum[k] += akey_v_um[k];
    depth_n++;
}

void light_render(uint32_t now)
{
    static uint8_t depth[FX_LEDS], heat[FX_LEDS];
    uint32_t n = depth_n ? depth_n : 1u;
    uint32_t pr[FX_LEDS], maxp = 1;
    memset(pr, 0, sizeof pr);
    for (int k = 0; k < AKEYS; k++) {
        uint32_t um = depth_n ? depth_sum[k] / n : akey_v_um[k];
        depth_sum[k] = 0;
        int l = led_of_key(k);
        if (l == 0xFF)
            continue;
        depth[l] = (uint8_t)(um >= AKEY_TRAVEL_UM ? 255u : um * 255u / AKEY_TRAVEL_UM);
        pr[l] = typing_presses(k);
        maxp = pr[l] > maxp ? pr[l] : maxp;
    }
    depth_n = 0;
    int sh = 0;
    while ((maxp >> sh) > 0xFFFFu)
        sh++;
    for (int l = 0; l < FX_LEDS; l++)
        heat[l] = (uint8_t)(((pr[l] >> sh) * 255u) / ((maxp >> sh) ? (maxp >> sh) : 1u));
    int pic = settings.light.effect == 13 ? settings.light.option % LIGHT_PICS : 0;
    /* the predictor's likeliest next keys (as the Fn+P demo shows them), for the hint over any effect */
    static uint8_t hint[FX_LEDS], hint_rgb[3];
    memset(hint, 0, sizeof hint);
    uint32_t idle = predict_idle_ms();
    if ((settings.light.over & FXV_HINT) && idle < 8000u) {
        uint8_t codes[4], p[4];
        int n = predict_next(codes, p);
        uint32_t fade = idle < 5000u ? 256u : (8000u - idle) * 256u / 3000u;
        for (int j = 0; j < n; j++)
            for (int k = 0; k < AKEYS; k++)
                if (keymap_fun68[akey_group(k)][akey_pos(k)] == codes[j] && led_of_key(k) != 0xFF) {
                    uint32_t s = p[0] ? (uint32_t)p[j] * 255u / p[0] : 0u;
                    hint[led_of_key(k)] = (uint8_t)((s < 60u ? 60u : s) * fade >> 8);
                }
        bool ru = predict_lang() == PRED_RU;
        hint_rgb[0] = ru ? 255 : 0;
        hint_rgb[1] = ru ? 100 : 140;
        hint_rgb[2] = ru ? 0 : 255;
    }
    uint32_t recent = 0; /* typing speed: presses in the last 5 s, 0..255 for 0..~60 words a minute */
    for (uint32_t j = 0; j < 16u && j < press_n; j++)
        recent += now - press_ms[j] < 5000u;
    uint8_t wpm = (uint8_t)(recent * 16u > 255u ? 255u : recent * 16u);
    static uint32_t erase_seen;
    uint32_t ev;
    int ek = typing_erased_key(&ev);
    if (ev != erase_seen) {
        erase_seen = ev;
        if (ek >= 0)
            fx_erased(&fxs, led_of_key(ek));
    }
    struct fx_in in = {now, depth, heat, (const uint8_t(*)[3])pics[pic], settings.user_fx,
                       now - audio_ms < 1000u ? audio : 0, now - screen_ms < 1000u ? screen : 0, hint, hint_rgb, wpm};
    if (settings.light.effect != prev_effect) {
        memcpy(prev_out, last_out, sizeof prev_out);
        prev_effect = settings.light.effect;
        switch_ms = now;
    }
    fx_render(&fxs, &settings.light, &in, last_out);
    if (now - switch_ms < 400u) {
        uint32_t t = (now - switch_ms) * 255u / 400u;
        for (int i = 0; i < FX_LEDS; i++)
            for (int k = 0; k < 3; k++)
                last_out[i][k] = (uint8_t)((prev_out[i][k] * (255u - t) + last_out[i][k] * t) / 255u);
    }
    for (int i = 0; i < FX_LEDS; i++)
        leds_set(i, last_out[i][0], last_out[i][1], last_out[i][2]);
}

void light_press(int k, uint32_t now)
{
    int l = led_of_key(k);
    if (l == 0xFF)
        return;
    press_ms[press_n++ % 16u] = now;
    int32_t v = akey_speed(k); /* how hard: um/ms when it crossed the point */
    fx_press(&fxs, l, now, (uint8_t)(v <= 0 ? 1 : v > 255 ? 255 : v));
}

static int pics_write(void)
{
    uint32_t a = LIGHT_PIC_PAGE;
    const uint32_t *w = (const uint32_t *)pics;
    if (guard_flash_erase_page(a) || guard_flash_program_word(a, PIC_MAGIC))
        return -1;
    for (uint32_t i = 0; i < sizeof pics / 4u; i++)
        if (guard_flash_program_word(a + 4u + 4u * i, w[i]))
            return -2;
    return guard_flash_program_word(a + 4u + sizeof pics, sum32((const uint8_t *)pics, sizeof pics)) ? -3 : 0;
}

void light_task(uint32_t now)
{
    if (save_light && now - light_ms >= 1500u) { /* sliders: one write when they stop */
        save_light = false;
        settings_save();
    }
    if (menu_on && now - menu_seen > 30000u)
        menu_on = false; /* forgotten */
    if (save_pics && now - pics_ms >= 300u) {
        save_pics = false;
        pics_write();
    }
}

static void step(uint8_t *v, const uint8_t *t, int d)
{
    int i = nearest(t, *v) + d;
    *v = t[i < 0 ? 0 : i > 4 ? 4 : i];
}

/* the press layers in the order the arrows go through them (music, screen colour and heat need a source: not here) */
static const uint8_t layer_order[] = {FXR_NONE, FXR_GLOW, FXR_RIPPLE, FXR_WAVE, FXR_SPLASH, FXR_SPARKS, FXR_CROSS,
                                      FXR_COLUMN, FXR_FORCE, FXR_PULSE, FXR_DARK, FXR_DEPTH, FXR_AUTO, FXR_INTERF};
#define NLAYERS ((int)sizeof layer_order)

static int layer_pos(void)
{
    for (int i = 0; i < NLAYERS; i++)
        if (layer_order[i] == settings.light.layer)
            return i;
    return 0;
}

static int variants(void); /* how many Fn+/ goes through for the effect on now */

static void next_layer(int d)
{
    settings.light.layer = layer_order[(layer_pos() + d + NLAYERS) % NLAYERS];
    fx_press(&fxs, 35, fw_millis(), 180); /* a press on G: what the layer does */
}

bool light_on(void) /* an effect, or only the hint / erased keys over a dark keyboard; not after Fn+L */
{
    if (settings.locks & LOCK_LIGHTS_OFF)
        return false;
    return (settings.light.effect && fx_program(settings.light.effect, settings.user_fx)) ||
           (settings.light.over & (FXV_HINT | FXV_ERRORS));
}

/* the stock's lighting keys (re: FUN_080124D8 case 0xD, its Fn layer at 0x080202D8): Fn+Del next effect, Fn+Up/Down
 * brightness, Fn+[ slower, Fn+] faster, Fn+\ colour, Fn+/ and Fn+Left/Right direction, Fn+L lights off */
void light_action(int a)
{
    struct fx_look *L = &settings.light;
    static const uint8_t stock_colours[7][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 128, 0},
                                                {255, 0, 255}, {255, 255, 0}, {208, 208, 208}};
    uint8_t e = L->effect;
    bool still = e == 1 || e == 13 || (e >= 20 && e <= 22); /* nothing moves: the stock ignores speed there */
    if (a != ACT_LIGHTS && (settings.locks & LOCK_LIGHTS_OFF))
        return; /* lights off: the stock ignores the other lighting keys */
    switch (a) {
    case ACT_LIGHTS: settings.locks ^= LOCK_LIGHTS_OFF; break;
    case ACT_EFFECT_NEXT: /* the stock skips off, the picture and the three that need the PC program */
    case ACT_EFFECT_PREV:
        do
            e = (uint8_t)fx_next(e, a == ACT_EFFECT_PREV ? -1 : 1);
        while (e == 0 || e == 13 || (e >= 20 && e <= 22));
        L->effect = e;
        break;
    case ACT_BRIGHT_UP:
    case ACT_BRIGHT_DOWN: step(&L->bright, bright_steps, a == ACT_BRIGHT_UP ? 1 : -1); break;
    case ACT_SPEED_UP:
    case ACT_SPEED_DOWN:
        if (!still && L->bright)
            step(&L->speed, speed_steps, a == ACT_SPEED_UP ? 1 : -1);
        break;
    case ACT_COLOR: { /* red, green, blue, orange, magenta, yellow, white, then rainbow, as the stock */
        int at = -1;
        for (int i = 0; i < 7; i++)
            if (L->cmode == FXC_SOLID && !memcmp(L->c[0], stock_colours[i], 3))
                at = i;
        if (at == 6 || (at < 0 && L->cmode == FXC_SOLID)) {
            L->cmode = FXC_RAINBOW;
        } else {
            L->cmode = FXC_SOLID;
            memcpy(L->c[0], stock_colours[at + 1 < 7 ? at + 1 : 0], 3);
        }
        break;
    }
    case ACT_VARIANT: /* the next variant: Drift and our 4-way effects 0..3, the picture 0..4, else 0/1 */
        L->option = (uint8_t)((L->option + 1u) % (uint8_t)variants());
        break;
    default: next_layer(a == ACT_REACT_NEXT ? 1 : -1); break; /* ours: the press layer (the stock had direction here, as
                                                                 Fn+/ does); the new one shows itself at once */
    }
    changed(true);
}

/* ---- the lighting menu (Fn+Enter): a letter picks the setting, arrows or the number row change it, the number
 * row shows it; the effect keeps running so every change shows; Esc or Enter (or 30 s untouched) closes ---- */
enum { MP_EFFECT, MP_BRIGHT, MP_SPEED, MP_OPTION, MP_CMODE, MP_PALETTE, MP_C1, MP_C2, MP_C3, MP_LAYER, MP_FADE, MP_HINT,
       MP_ERRORS, MP_COUNT };
static const char mp_key[MP_COUNT][2] = {"E", "B", "S", "D", "C", "P", "V", "N", "M", "R", "F", "H", "X"};
static const uint8_t menu_colours[10][3] = {{255, 0, 0}, {255, 128, 0}, {255, 255, 0}, {0, 255, 0}, {0, 255, 255},
                                            {0, 0, 255}, {140, 0, 255}, {255, 0, 160}, {255, 255, 255}, {0, 0, 0}};

bool light_menu_on(void) { return menu_on; }

void light_menu_toggle(void)
{
    menu_on = !menu_on;
    menu_seen = fw_millis();
    settings.locks &= (uint8_t)~LOCK_LIGHTS_OFF; /* the menu is about the lights: they come on */
}

static int led_of_name(const char *n)
{
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            if (!strcmp(keyboard_label(g, c), n)) /* the cap that goes by this name now */
                return ledmap_fun68[g][c] == 0xFF ? -1 : ledmap_fun68[g][c];
    return -1;
}

static int variants(void)
{
    uint8_t e = settings.light.effect;
    return e == 13 ? 5 : (e == 4 || e == 42 || e == 54 || e == 57) ? 4 : 2;
}

static int colour_at(const uint8_t *c)
{
    for (int i = 0; i < 10; i++)
        if (!memcmp(c, menu_colours[i], 3))
            return i;
    return -1;
}

static void cycle(uint8_t *v, int d, int direct, int n)
{
    *v = (uint8_t)(direct >= 0 ? (direct < n ? direct : n - 1) : (*v + d + n) % n);
}

static void menu_set(int d, int direct) /* d -1 / +1 from the arrows, or direct 0..9 from the number row */
{
    struct fx_look *L = &settings.light;
    uint8_t *lv = menu_p == MP_BRIGHT ? &L->bright : &L->speed;
    switch (menu_p) {
    case MP_EFFECT:
        if (d)
            L->effect = (uint8_t)fx_next(L->effect, d);
        break;
    case MP_BRIGHT:
    case MP_SPEED:
        if (direct >= 0)
            *lv = (uint8_t)((direct + 1) * 255 / 10);
        else
            step(lv, menu_p == MP_BRIGHT ? bright_steps : speed_steps, d);
        break;
    case MP_OPTION: cycle(&L->option, d, direct, variants()); break;
    case MP_CMODE: cycle(&L->cmode, d, direct, FXC_COUNT); break;
    case MP_PALETTE: cycle(&L->palette, d, direct, FXP_COUNT); break;
    case MP_C1:
    case MP_C2:
    case MP_C3: {
        uint8_t *c = L->c[menu_p - MP_C1];
        int at = colour_at(c);
        at = direct >= 0 ? direct : ((at < 0 ? 0 : at) + d + 10) % 10;
        memcpy(c, menu_colours[at], 3);
        if (menu_p == MP_C1 && L->cmode == FXC_RAINBOW)
            L->cmode = FXC_SOLID; /* a main colour chosen: show it */
        break;
    }
    case MP_LAYER:
        if (direct >= 0)
            L->layer = layer_order[direct < NLAYERS ? direct : NLAYERS - 1];
        else
            next_layer(d);
        fx_press(&fxs, 35, fw_millis(), 180);
        break;
    case MP_FADE:
        L->layer_fade = (uint8_t)(direct >= 0 ? direct * 15 / 9 :
                                  (L->layer_fade + d < 0 ? 0 : L->layer_fade + d > 15 ? 15 : L->layer_fade + d));
        break;
    default: L->over ^= menu_p == MP_HINT ? FXV_HINT : FXV_ERRORS; break;
    }
    changed(true);
}

void light_menu_key(const char *n)
{
    menu_seen = fw_millis();
    if (!strcmp(n, "Esc") || !strcmp(n, "Enter")) {
        menu_on = false;
        return;
    }
    for (int i = 0; i < MP_COUNT; i++)
        if (!strcmp(n, mp_key[i]))
            menu_p = i;
    if (!strcmp(n, "Right") || !strcmp(n, "Up"))
        menu_set(1, -1);
    else if (!strcmp(n, "Left") || !strcmp(n, "Down"))
        menu_set(-1, -1);
    else if (n[0] >= '0' && n[0] <= '9' && !n[1])
        menu_set(0, n[0] == '0' ? 9 : n[0] - '1');
}

void light_menu_draw(void (*set)(int led, uint8_t r, uint8_t g, uint8_t b), uint32_t now)
{
    const struct fx_look *L = &settings.light;
    static const char *const nav[] = {"Left", "Right", "Up", "Down", "Esc", "Enter"};
    for (unsigned i = 0; i < sizeof nav / sizeof nav[0]; i++)
        set(led_of_name(nav[i]), 30, 30, 30);
    for (int i = 0; i < MP_COUNT; i++) /* the settings: dim; the chosen one cyan, breathing */
        if (i == menu_p)
            set(led_of_name(mp_key[i]), 0, (uint8_t)(140 + ((now / 4u) % 230u < 115u ? (now / 4u) % 115u : 115u - (now / 4u) % 115u)), 255);
        else
            set(led_of_name(mp_key[i]), 70, 70, 70);
    int n = 0, max = 1; /* the number row: the value */
    switch (menu_p) {
    case MP_BRIGHT: n = L->bright; max = 255; break;
    case MP_SPEED: n = L->speed; max = 255; break;
    case MP_OPTION: n = L->option + 1; max = variants(); break;
    case MP_CMODE: n = L->cmode + 1; max = 10; break;
    case MP_PALETTE: n = L->palette + 1; max = 10; break;
    case MP_LAYER: n = layer_pos(); max = 10; break;
    case MP_FADE: n = L->layer_fade; max = 15; break;
    case MP_EFFECT: n = 0; break;
    default: break;
    }
    for (int k = 0; k < 10; k++) {
        int led = ledmap_fun68[0][1 + k];
        if (menu_p >= MP_C1 && menu_p <= MP_C3) { /* colour swatches, the current one full */
            const uint8_t *c = menu_colours[k];
            int at = colour_at(L->c[menu_p - MP_C1]);
            uint8_t div = k == at ? 1 : 4;
            set(led, c[0] / div, c[1] / div, k == 9 ? (k == at ? 60 : 15) : c[2] / div);
        } else if (menu_p == MP_HINT || menu_p == MP_ERRORS) { /* on: green, off: dim red */
            bool on = L->over & (menu_p == MP_HINT ? FXV_HINT : FXV_ERRORS);
            set(led, on ? 0 : 40, on ? 200 : 0, 0);
        } else if (menu_p != MP_EFFECT) {
            bool lit = k < (n * 10 + max - 1) / max;
            set(led, lit ? 255 : 12, lit ? 255 : 12, lit ? 255 : 12);
        }
    }
}

/* ---- console ---- */
static void put_rgb(const uint8_t *c)
{
    cdc_fmt("%02X%02X%02X", c[0], c[1], c[2]);
}

static int hexval(char ch)
{
    return ch >= '0' && ch <= '9' ? ch - '0' : (ch | 32) >= 'a' && (ch | 32) <= 'f' ? (ch | 32) - 'a' + 10 : -1;
}

static int hex_bytes(const char *s, uint8_t *out, int n) /* exactly n bytes of hex; the chars used, 0 = bad */
{
    for (int i = 0; i < n; i++) {
        int a = hexval(s[2 * i]), b = a < 0 ? -1 : hexval(s[2 * i + 1]);
        if (b < 0)
            return 0;
        out[i] = (uint8_t)(a << 4 | b);
    }
    return 2 * n;
}

static const char *num(const char *s, uint32_t *v)
{
    const char *end = take_num(s, v);
    return end == s ? 0 : end;
}

static void put_json(void)
{
    const struct fx_look *L = &settings.light;
    cdc_fmt("{\"e\":%u,\"s\":%u,\"b\":%u,\"o\":%u,\"m\":%u,\"p\":%u,\"l\":%u,\"lf\":%u,\"v\":%u,\"c\":[", L->effect, L->speed,
            L->bright, L->option, L->cmode, L->palette, L->layer, L->layer_fade, L->over);
    for (int i = 0; i < 3; i++)
        cdc_fmt("%s\"%02X%02X%02X\"", i ? "," : "", L->c[i][0], L->c[i][1], L->c[i][2]);
    cdc_fmt("],\"u\":[");
    for (int i = 0; i < FX_USERS; i++) {
        const uint8_t *p = (const uint8_t *)&settings.user_fx[i];
        cdc_fmt("%s\"%02X%02X%02X%02X%02X%02X%02X%02X\"", i ? "," : "", p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
    }
    /* off: Fn+L, win: Fn+LGui, mac: Fn+O held 3 s, menu: Fn+Enter, vm: the bits `v` can have */
    cdc_fmt("],\"on\":%u,\"off\":%u,\"win\":%u,\"mac\":%u,\"menu\":%u,\"vm\":%u}\r\n", light_on(), settings.locks & LOCK_LIGHTS_OFF,
            (settings.locks & LOCK_WIN) != 0, (settings.locks & LOCK_MAC) != 0, menu_on, FXV_ALL);
}

void light_command(const char *a)
{
    struct fx_look *L = &settings.light;
    while (*a == ' ')
        a++;
    if (!*a || !strcmp(a, "json")) {
        put_json();
        cdc_fmt("ok\r\n");
        return;
    }
    if (!strcmp(a, "frame") || !strcmp(a, "leds")) { /* the effect's last frame / what went to the LEDs, indicators
                                                          and all (before the brightness and power limits) */
        cdc_puts(a[0] == 'f' ? "frame " : "leds ");
        for (int i = 0; i < FX_LEDS; i++)
            put_rgb(a[0] == 'f' ? last_out[i] : leds_get(i));
        cdc_fmt("\r\nok\r\n");
        return;
    }
    if (!strcmp(a, "stream")) { /* the last music / screen frames from the MonsGeek driver, raw */
        for (int s = 0; s < 2; s++) {
            cdc_puts(s ? "screen " : "music ");
            for (int i = 0; i < 12; i++)
                cdc_fmt("%02X", stream_raw[s][i]);
            cdc_fmt("\r\n");
        }
        cdc_fmt("ok\r\n");
        return;
    }
    uint32_t n, led;
    const char *q;
    if (!strncmp(a, "pic ", 4) && (q = num(a + 4, &n)) && n < LIGHT_PICS) { /* pic N | pic N LED RRGGBB | fill */
        while (*q == ' ')
            q++;
        uint8_t c[3];
        if (!*q) {
            cdc_fmt("pic ");
            for (int i = 0; i < FX_LEDS; i++)
                put_rgb(pics[n][i]);
            cdc_fmt("\r\nok\r\n");
            return;
        }
        if (!strncmp(q, "fill ", 5) && hex_bytes(q + 5, c, 3)) {
            for (int i = 0; i < FX_LEDS; i++)
                memcpy(pics[n][i], c, 3);
        } else if ((q = num(q, &led)) && led < FX_LEDS && *q == ' ' && hex_bytes(q + 1, c, 3)) {
            memcpy(pics[n][led], c, 3);
        } else {
            cdc_fmt("error usage: fx pic N [LED RRGGBB | fill RRGGBB]\r\n");
            return;
        }
        save_pics = true;
        pics_ms = fw_millis();
        cdc_fmt("ok\r\n");
        return;
    }
    if (!strncmp(a, "user ", 5) && (q = num(a + 5, &n)) && n < FX_USERS && *q == ' ' &&
        hex_bytes(q + 1, (uint8_t *)&settings.user_fx[n], 8)) { /* user N 16 hex digits: the 8-byte program */
        changed(true);
        put_json();
        cdc_fmt("ok\r\n");
        return;
    }
    /* e N s N b N o N m N p N l N lf N v N c1 RRGGBB c2 .. c3 .., next, prev, or just the effect number */
    while (*a) {
        while (*a == ' ')
            a++;
        if (!*a)
            break;
        int ci = (a[0] == 'c' && a[1] >= '1' && a[1] <= '3' && a[2] == ' ') ? a[1] - '1' : -1;
        if (ci >= 0) {
            if (!hex_bytes(a + 3, L->c[ci], 3))
                goto bad;
            a += 9;
            continue;
        }
        if (!strncmp(a, "next", 4) || !strncmp(a, "prev", 4)) {
            L->effect = (uint8_t)fx_next(L->effect, a[0] == 'n' ? 1 : -1);
            a += 4;
            continue;
        }
        uint8_t *dst = 0;
        int max = 255, klen = 1;
        if (!strncmp(a, "lf ", 3)) {
            dst = &L->layer_fade;
            max = 15;
            klen = 2;
        } else {
            switch (a[0]) {
            case 'e': dst = &L->effect; break;
            case 's': dst = &L->speed; break;
            case 'b': dst = &L->bright; break;
            case 'o': dst = &L->option; max = 15; break;
            case 'm': dst = &L->cmode; max = FXC_COUNT - 1; break;
            case 'p': dst = &L->palette; max = FXP_COUNT - 1; break;
            case 'l': dst = &L->layer; max = FXR_COUNT - 1; break;
            case 'v': dst = &L->over; max = FXV_ALL; break;
            default:
                if ((q = num(a, &n)) && n <= 255u) { /* a bare number: the effect */
                    L->effect = (uint8_t)n;
                    a = q;
                    continue;
                }
                goto bad;
            }
        }
        if (a[klen] != ' ' || !(q = num(a + klen + 1, &n)) || n > (uint32_t)max)
            goto bad;
        *dst = (uint8_t)n;
        a = q;
    }
    if (L->effect && !fx_program(L->effect, settings.user_fx))
        L->effect = 0;
    changed(true);
    put_json();
    cdc_fmt("ok\r\n");
    return;
bad:
    cdc_fmt("error usage: fx [json|frame|stream|next|prev|N] | fx e N s N b N o N m N p N l N lf N v N c1 RRGGBB c2 "
            ".. c3 .. | fx user N HEX16 | fx pic N [LED RRGGBB|fill RRGGBB]\r\n");
}

/* ---- the MonsGeek app (docs/14-monsgeek-protocol.md 5.12) ---- */
void light_ry_get(uint8_t r[64])
{
    const struct fx_look *L = &settings.light;
    bool rb = L->cmode == FXC_RAINBOW;
    uint8_t opt = (uint8_t)((L->option & 15u) << 4);
    r[1] = L->effect <= 24 ? L->effect : 25; /* ours: "own animation", which the FUN68 page does not list */
    r[2] = (uint8_t)(4 - nearest(speed_steps, L->speed));
    r[3] = (uint8_t)nearest(bright_steps, L->bright);
    r[4] = L->effect == 20 || L->effect == 22 ? opt | (rb ? 0u : 4u) : L->effect == 21 ? 0u :
           L->effect == 13 ? opt : opt | (rb ? 8u : 7u);
    memcpy(r + 5, L->c[0], 3);
    uint32_t s = 0;
    for (int i = 0; i < 8; i++)
        s += r[i];
    r[8] = (uint8_t)(255u - (s & 0xFFu));
}

void light_ry_set(const uint8_t q[64])
{
    struct fx_look *L = &settings.light;
    uint8_t mode = q[1], lo = q[4] & 15u;
    if (mode > 24 || (mode && !fx_program(mode, 0)))
        return;
    L->effect = mode;
    L->speed = speed_steps[4 - (q[2] > 4 ? 4 : q[2])];
    L->bright = bright_steps[q[3] > 4 ? 4 : q[3]];
    L->option = q[4] >> 4;
    if (mode == 20 || mode == 22)
        L->cmode = lo == 0 ? FXC_RAINBOW : FXC_SOLID;
    else if (mode != 13 && mode != 21)
        L->cmode = lo == 8 ? FXC_RAINBOW : FXC_SOLID; /* the app: 8 = "Dazzle", 7 = its one colour */
    if (L->cmode == FXC_SOLID) {
        memcpy(L->c[0], q + 5, 3);
        if (q[5] == 0xFA && q[6] == 0xFF && q[7] == 0xFA) /* the app sends white like this */
            L->c[0][0] = L->c[0][2] = 255;
    }
    changed(false);
}

/* the picture as the app sees it: 128 slots x RGB in its key order, 384 bytes */
static uint8_t *pic_byte(int pic, uint32_t pos)
{
    int k = ry_key_of_slot((int)(pos / 3u));
    int l = k >= 0 ? led_of_key(k) : 0xFF;
    return l == 0xFF ? 0 : &pics[pic][l][pos % 3u];
}

void light_pic_get(const uint8_t *req, uint8_t *resp) /* 8C pic FF page: 64 raw bytes */
{
    int pic = req[1] % LIGHT_PICS;
    for (uint32_t j = 0; j < 64u; j++) {
        uint8_t *b = pic_byte(pic, req[3] * 64u + j);
        resp[j] = b ? *b : 0;
    }
}

void light_pic_set(const uint8_t *req) /* 0C pic FF chunk len last: 56 bytes from 8, 7 chunks */
{
    int pic = req[2] == 0xFF ? req[1] % LIGHT_PICS : 0;
    uint32_t chunk = req[2] == 0xFF ? req[3] : req[4], len = req[2] == 0xFF ? req[4] : 56u;
    for (uint32_t j = 0; j < len && j < 56u; j++) {
        uint8_t *b = pic_byte(pic, chunk * 56u + j);
        if (b)
            *b = req[8 + j];
    }
    if (chunk >= 6u) {
        save_pics = true;
        pics_ms = fw_millis();
    }
}

void light_stream(const uint8_t *req) /* the format is a guess until seen: `fx stream` shows the raw frames */
{
    int s = req[0] == 0x0E;
    memcpy(stream_raw[s], req, 12);
    if (s) {
        memcpy(screen, req + 1, 3);
        screen_ms = fw_millis();
    } else {
        memcpy(audio, req + 1, 16);
        audio_ms = fw_millis();
    }
}
