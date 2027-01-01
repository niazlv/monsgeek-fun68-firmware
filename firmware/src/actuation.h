/* Per-key behaviour on top of the analog layer: where a key counts as pressed (in micrometres, not ADC counts) and
 * what it does. Settings live in flash (settings.keycfg); zero bytes mean the defaults, so an older settings page
 * reads as "every key normal".
 *
 *   mode normal   press at `act` depth, release `ACT_HYST_UM` above it                (default act 2.0 mm)
 *   mode rapid    rapid trigger: press when the key moved `rt_down` down from its highest point, release when it
 *                 moved `rt_up` up from its deepest point; never pressed above RT_FLOOR_UM (default 0.2 / 0.2 mm)
 *   role hid      a normal key (default)
 *   role axis     a gamepad axis: depth = deflection (arg: axis and direction), no key press
 *   role midi     a MIDI note: arg = note, velocity from the speed of the press, no key press
 *   role off      ignored */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define KEY_UNIT_UM   20u   /* act / rt_down / rt_up are stored in 20 um steps: 0.02 .. 5.1 mm */
#define ACT_DEFAULT   100u  /* 2.0 mm: where the old fixed threshold (300 of ~1000 counts, "1.0 mm" on a straight line)
                               really was on the stock's travel curve (2.02 mm), so typing feels the same */
#define RT_DEFAULT    10u   /* 0.2 mm */
#define ACT_HYST_UM   400u  /* normal mode: release 0.4 mm above the actuation point (old: 300 -> 150 counts) */
#define RT_LOCK_US    4000u /* rapid trigger: no new press / release within 4 ms of the last change (bottom bounce) */
#define RT_BOTTOM_DZ_UM 400u /* rapid trigger: no release in the last 0.4 mm of travel (the bounce off the bottom);
                                settings.rt_dz overrides */
#define RT_FIRST_UM   1000u /* rapid trigger: the first press at 1.0 mm unless the key sets its own; rapid below it */
#define RT_FLOOR_UM   300u  /* rapid trigger never fires in the top 0.3 mm: at the top of the curve the rest noise
                               alone is ~0.1 mm, plus a finger resting on the cap */

enum key_mode { KEY_MODE_NORMAL = 0, KEY_MODE_RAPID = 1, KEY_MODE_RAPID_CONT = 2 }; /* CONT: rapid trigger stays on
                                                                                   until the key is back at the top */
enum key_role { KEY_ROLE_HID = 0, KEY_ROLE_AXIS = 1, KEY_ROLE_MIDI = 2, KEY_ROLE_OFF = 3, KEY_ROLE_MOUSE = 4 };
/* mouse role, arg: the deeper the key, the faster (moves, wheel); buttons press at 1.0 mm */
enum { MOUSE_UP, MOUSE_DOWN, MOUSE_LEFT, MOUSE_RIGHT, MOUSE_BTN_L, MOUSE_BTN_R, MOUSE_WHEEL_UP, MOUSE_WHEEL_DOWN };

/* axis codes for role axis (arg): low 3 bits = axis, bit 3 = negative direction */
enum { AXIS_LX, AXIS_LY, AXIS_RX, AXIS_RY, AXIS_LT, AXIS_RT };
#define AXIS_NEG 0x08u

struct key_cfg {
    uint8_t mode, act, rt_down, rt_up, role, arg;
};

bool actuation_decide(int k, bool held);
/* rapid trigger journal: each press / release with its depth and the point it was measured from */
#define RT_LOG 64
struct rt_event {
    uint32_t ms;
    uint8_t k;
    bool down;
    uint16_t um, from;
};
extern struct rt_event rt_log[RT_LOG];
extern uint32_t rt_log_n;  /* new pressed state of key k from its depth, mode and history */
uint32_t actuation_point_um(int k);       /* where it presses now (rapid: the moving threshold) */
const struct key_cfg *actuation_cfg(int k);
