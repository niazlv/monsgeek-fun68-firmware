/* Draws lighting effects with the keyboard's own engine (firmware/src/fx.c) into a picture, to look at them on the
 * Mac without the keyboard:
 *
 *   cc -O2 -Ifirmware/src -o /tmp/fx_preview tools/fx_preview.c firmware/src/fx.c firmware/src/keymap_fun68.c
 *   /tmp/fx_preview out.ppm [EFFECT...]      # all effects when none given; sips -s format png out.ppm --out out.png
 *
 * Every effect gets two rows of 8 frames 180 ms apart: one colour (amber, blue second) and rainbow.
 * Keys G, 8 and B are pressed at 0, 0.3 and 0.6 s; A and J go down and up for the depth effects.
 *
 *   /tmp/fx_preview --flicker [SPEED]       # how fast each effect blinks, at 60 frames a second, no key presses
 *
 * Still frames 180 ms apart hide flicker (31.12: "aurora" changed every frame and looked fine in the pictures).
 * Per key: swings of a quarter of full brightness up and down, per second; for the whole board: swings of 10 %
 * of its mean brightness. WCAG 2.3.1 allows at most 3 flashes a second. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "fx.h"
#include "keymap_fun68.h"

#define FRAMES 8
#define KEY 14
#define PITCH 16
#define FW (16 * PITCH + 8)
#define FH (5 * PITCH + 8)

static uint8_t img_rgb[3];

static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* flashes (up by at least `amp` and down again, or the other way) per second over `n` frames of 16 ms */
static double swings(const int *v, int n, int amp)
{
    int turns = 0, dir = 0, hi = v[0], lo = v[0];
    for (int t = 1; t < n; t++) {
        hi = v[t] > hi ? v[t] : hi;
        lo = v[t] < lo ? v[t] : lo;
        if (dir >= 0 && hi - v[t] >= amp) { /* turned down */
            turns += dir > 0;
            dir = -1;
            lo = v[t];
        } else if (dir <= 0 && v[t] - lo >= amp) { /* turned up */
            turns += dir < 0;
            dir = 1;
            hi = v[t];
        }
    }
    return turns / 2.0 / (n * 0.016);
}

static int flicker(int speed)
{
    enum { N = 250 }; /* 4 s */
    static int lum[FX_LEDS][N], mean[N];
    static struct fx_prog user[FX_USERS];
    int bad = 0;
    printf("effect  per key: median / max flashes a second   whole board: flashes a second   jumps   (speed %d)\n", speed);
    for (int e = fx_next(0, 1); e != 0 && e < FX_USER; e = fx_next(e, 1)) {
        struct fx_state S;
        memset(&S, 0, sizeof S);
        struct fx_look L;
        fx_defaults(&L);
        L.effect = (uint8_t)e;
        L.bright = 255;
        L.speed = (uint8_t)speed;
        L.cmode = FXC_RAINBOW;
        for (int t = 0; t < N; t++) {
            struct fx_in in = {1000u + (uint32_t)t * 16u, 0, 0, 0, user, 0, 0, 0, 0, 120};
            uint8_t out[FX_LEDS][3];
            fx_render(&S, &L, &in, out);
            mean[t] = 0;
            for (int i = 0; i < FX_LEDS; i++) {
                lum[i][t] = (2 * out[i][0] + 5 * out[i][1] + out[i][2]) / 8;
                mean[t] += lum[i][t];
            }
            mean[t] /= FX_LEDS;
        }
        /* jumps: frames where some key changes by more than 20 % of full brightness from one frame to the next
         * (a smooth effect at 60 frames a second moves a few per cent; 31.12: "aurora" columns jumped whole) */
        int jumps = 0;
        for (int t = 1; t < N; t++)
            for (int i = 0; i < FX_LEDS; i++)
                if (abs(lum[i][t] - lum[i][t - 1]) > 51) {
                    jumps++;
                    break;
                }
        int r[FX_LEDS];
        for (int i = 0; i < FX_LEDS; i++)
            r[i] = (int)(swings(lum[i], N, 64) * 10);
        qsort(r, FX_LEDS, sizeof r[0], cmp_int);
        double board = swings(mean, N, 26);
        /* half the keys over 4 a second, the board over 3, or keys that jump at the designed speed (faster, a moving
         * head simply crosses a key in under 5 frames: that is speed, not a jump) */
        int worst = r[FX_LEDS / 2] > 40 || board > 3.0 || (speed <= 128 && jumps > 2);
        bad += worst;
        printf("%4d    %5.1f / %5.1f                           %5.1f            %3d%s\n", e, r[FX_LEDS / 2] / 10.0,
               r[FX_LEDS - 1] / 10.0, board, jumps, worst ? "   <- too fast or jumps" : "");
    }
    return bad;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && !strcmp(argv[1], "--flicker")) {
        fx_init();
        return flicker(argc >= 3 ? atoi(argv[2]) : 96) ? 1 : 0;
    }
    if (argc < 2) {
        fprintf(stderr, "usage: %s out.ppm [effect...]\n", argv[0]);
        return 2;
    }
    int list[128], n = 0, step = 180; /* --step MS: frames closer together, to see the motion */
    for (int i = 2; i < argc && n < 128; i++)
        if (!strcmp(argv[i], "--step") && i + 1 < argc)
            step = atoi(argv[++i]);
        else
            list[n++] = atoi(argv[i]);
    fx_init();
    if (!n)
        for (int e = fx_next(0, 1); e != 0 && e < FX_USER && n < 128; e = fx_next(e, 1))
            list[n++] = e;
    int W = FRAMES * FW, H = n * 2 * FH;
    uint8_t *img = calloc((size_t)W * H, 3);
    static struct fx_prog user[FX_USERS];
    static uint8_t depth[FX_LEDS], heat[FX_LEDS], pic[FX_LEDS][3], audio[16], screen[3] = {120, 0, 200},
                   hint[FX_LEDS], hint_rgb[3] = {0, 140, 255};
    hint[26] = 255; /* E: the likeliest next key */
    hint[24] = 120; /* T */
    for (int i = 0; i < FX_LEDS; i++) {
        heat[i] = (uint8_t)((i * 37) % 256 < 90 ? 0 : (i * 37) % 256);
        pic[i][0] = (uint8_t)(led_x[i] * 16);
        pic[i][1] = (uint8_t)(led_y[i] * 40);
        pic[i][2] = 200;
    }
    for (int e = 0; e < n; e++)
        for (int rb = 0; rb < 2; rb++) {
            struct fx_state S;
            memset(&S, 0, sizeof S);
            struct fx_look L;
            fx_defaults(&L);
            L.effect = (uint8_t)list[e];
            L.bright = 255;
            L.cmode = rb ? FXC_RAINBOW : FXC_SOLID;
            L.c[0][0] = 255, L.c[0][1] = 140, L.c[0][2] = 0;
            int frame = 0;
            const int presses[3][2] = {{0, 35}, {300, 8}, {600, 52}};
            for (uint32_t t = 0; frame < FRAMES; t += 10) {
                for (int p = 0; p < 3; p++)
                    if ((int)t == presses[p][0])
                        fx_press(&S, presses[p][1], t + 1000, 200);
                uint32_t ph = t % 1200, dA = ph < 600 ? ph * 255 / 600 : (1200 - ph) * 255 / 600;
                depth[31] = (uint8_t)dA;       /* A */
                depth[37] = (uint8_t)(dA / 2); /* J: half way */
                for (int b = 0; b < 16; b++)
                    audio[b] = (uint8_t)(128 + 120 * ((b * 13 + t / 40) % 16) / 16 - 60);
                struct fx_in in = {t + 1000, depth, heat, (const uint8_t(*)[3])pic, user, audio, screen, hint, hint_rgb,
                                  (uint8_t)(t / 6 > 255 ? 255 : t / 6)};
                uint8_t out[FX_LEDS][3];
                fx_render(&S, &L, &in, out);
                if (t == 100u + (uint32_t)(frame * step)) {
                    int ox = frame * FW + 4, oy = (e * 2 + rb) * FH + 4;
                    for (int i = 0; i < FX_LEDS; i++) {
                        int x0 = ox + led_x[i] * PITCH, y0 = oy + (led_y[i] - 1) * PITCH;
                        for (int y = 0; y < KEY; y++)
                            for (int x = 0; x < KEY; x++) {
                                uint8_t *px = img + ((size_t)(y0 + y) * W + x0 + x) * 3;
                                memcpy(img_rgb, out[i], 3);
                                if (!img_rgb[0] && !img_rgb[1] && !img_rgb[2])
                                    img_rgb[0] = img_rgb[1] = img_rgb[2] = 18; /* a dark key, not the gap */
                                memcpy(px, img_rgb, 3);
                            }
                    }
                    frame++;
                }
            }
        }
    FILE *f = fopen(argv[1], "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img, 3, (size_t)W * H, f);
    fclose(f);
    for (int e = 0; e < n; e++)
        printf("%d%s", list[e], e + 1 < n ? " " : "\n");
    free(img);
    return 0;
}
