/* Lighting on the keyboard: the fx engine fed with the keys, the settings, the MonsGeek app's light commands,
 * user pictures in flash, the Fn keys and the `fx` console commands (docs/17-lighting.md). */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define LIGHT_PICS 5
#define LIGHT_PIC_PAGE 0x08038000u /* free: above the stock's 0x08028000-0x08037FFF, below our 0x0803A000 pages */

void light_init(void);                     /* after settings_load: tables, pictures */
bool light_on(void);                       /* an effect is chosen */
void light_render(uint32_t now);           /* the frame, leds_set for all 68 */
void light_sample(void);                   /* every ms: key depths summed for the frame's average */
void light_press(int k, uint32_t now);     /* key k went down */
void light_task(uint32_t now);             /* main loop: deferred saves */
void light_action(int a);                  /* ACT_LIGHTS .. ACT_REACT_NEXT (actions.h): the stock's lighting keys */
int light_step(bool speed);                /* brightness / speed as the app's step 0..4 (the Fn meter) */
/* the lighting menu on the keyboard itself (Fn+Enter): every lighting setting without the app */
bool light_menu_on(void);
void light_menu_toggle(void);
void light_menu_key(const char *key);      /* a key went down while the menu is on (all keys are the menu's) */
void light_menu_draw(void (*set)(int led, uint8_t r, uint8_t g, uint8_t b), uint32_t now);
void light_command(const char *args);      /* console: fx ... */

void light_ry_get(uint8_t resp[64]);                 /* MonsGeek 0x87 */
void light_ry_set(const uint8_t req[64]);            /* 0x07 */
void light_pic_get(const uint8_t *req, uint8_t *resp); /* 0x8C */
void light_pic_set(const uint8_t *req);              /* 0x0C */
void light_stream(const uint8_t *req);               /* 0x0D music, 0x0E screen colour */
