/* Analog outputs over USB: keys with role axis drive a HID gamepad, keys with role midi play MIDI notes whose
 * velocity is the key's speed on the way down (docs/07-analog.md). Both read only the analog layer. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AXIS_DEAD_UM 300u  /* the first 0.3 mm do nothing: a resting finger */
#define AXIS_FULL_UM 3000u /* full deflection 0.4 mm before bottom-out */
#define VEL_FULL     600   /* um/ms for velocity 127: the fastest presses in the tap test (0.8 mm in 1.3 ms) */

void aout_scan(void);              /* every scan, after the decisions: gamepad report when axes changed */
void aout_key(int k, bool down);   /* press / release of a key with role midi: note on (with velocity) / off */
uint8_t aout_velocity(int k);      /* velocity the key would have now (for the console) */
void aout_pad_test(void);          /* sweep the left stick for 3 s, no keys needed */
void aout_mouse_tick(void);        /* every 1 ms: keys with role mouse move the pointer by their depth */
extern uint32_t aout_pad_sent, aout_pad_busy, aout_pad_fail;
extern int8_t aout_pad_axes[6];
