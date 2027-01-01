/* The text stage (docs/19-cheats.md): sits between a decided key press and the report and remembers what it has put on
 * the screen, so it can take letters back and type them again. Everything built on that is off by default, is switched
 * from the software (console `cheat ...`) and can be put on any key as an action (actions.h: ACT_TEXT_FIX .. ACT_MODE_ALL):
 *   layout   no layout switching: tells the language of every word from its keys, retypes the word when it was wrong
 *   clip     IDCLIP: the 4 likeliest next keys press almost at a touch; a touch that was not a press is taken back
 *   dqd      IDDQD: an unlikely key brushed next to a likely one must go deeper to count
 *   tachyon  types the next letter before the finger does, when sure; a wrong one is taken back
 *   back     remembers the last 4 KB typed and types the lost text again
 * While all are off, and in the game mode, keys go past this file untouched. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { CHEAT_LAYOUT = 1, CHEAT_CLIP = 2, CHEAT_DQD = 4, CHEAT_TACHYON = 8, CHEAT_BACK = 16, CHEAT_ALL = 31 };

/* how a Russian letter reaches the computer (settings.layout_how) */
enum {
    LAYOUT_CAPS = 0,   /* our layout file: Caps Lock on = Russian. The computer reports Caps Lock back, so we always
                          know where it stands; programs do not take it for a shortcut */
    LAYOUT_RALT = 1,   /* our layout file: right Alt + the key (Linux level 3, Windows AltGr; on a Mac it is Option, and
                          programs have shortcuts with that) */
    LAYOUT_SWITCH = 2, /* no file: we press the computer's own layout switch (settings.layout_key) */
};
enum { SWITCH_CTRL_SPACE, SWITCH_CAPS, SWITCH_ALT_SHIFT, SWITCH_WIN_SPACE, SWITCH_CTRL_SHIFT, SWITCHES };

/* actions a key can have instead of a code: in settings.remap / settings.fnmap */

extern bool text_live;                    /* something of ours is down or waits to go out */
extern uint8_t text_deep;                 /* CHEAT_CLIP | CHEAT_DQD when they act now (actuation.c) */

void text_apply(void);                    /* settings.cheats changed */
void text_set(uint8_t cheats);            /* switches and saves */
bool text_press(int k, uint8_t code, uint8_t mods); /* a key went down; true: this file sends it */
void text_release(int k);
void text_other(void);                    /* something else reached the computer: the cursor may have moved */
void text_action(uint8_t code);
extern bool text_caps, text_caps_known;   /* the computer's Caps Lock, and whether it tells us */
void text_task(uint32_t now);             /* every ms, after predict_task() */
bool text_wait(void);                     /* the next step of a correction is not due yet */
int text_codes(uint8_t *mod, uint8_t *keys, int n, int max); /* what we hold down now, into the report */
void text_sent(void);                     /* that report went out */
int text_decide(int k, bool held, uint32_t um, uint32_t point); /* 1 pressed, 0 not, -1 as usual */
void text_command(const char *a);         /* console: cheat ... */
