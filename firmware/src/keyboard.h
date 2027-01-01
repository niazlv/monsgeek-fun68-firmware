/* Keyboard logic shared by the examples (moved out of example 06): rest calibration, press/release with
 * hysteresis, HID boot-keyboard reports, Fn layer (F1..F12), Fn+H "Hello, world", Esc-at-boot recovery. */
#pragma once
#include <stdbool.h>
#include <stdint.h>

/* Called on every press/release. fn = Fn is held. Return true on a press to keep that key away from the
 * host until it is released (the example used it, e.g. Fn+L for a lighting mode). */
typedef bool (*keyboard_hook)(int group, int pos, bool down, bool fn);

/* Where key reports go: NULL = USB HID (default), or e.g. the radio. Returns false when it cannot take
 * the report now (paced or busy); the same report is retried on the next keyboard_task(). */
typedef bool (*keyboard_sink)(uint8_t mod, const uint8_t keys[6]);
void keyboard_set_sink(keyboard_sink sink);

int keyboard_init(void);          /* sensors, Esc-at-boot check, rest levels. Call with the LED supply in
                                     its working state: it shifts sensor readings by ~11%. */
void keyboard_set_hook(keyboard_hook hook);
void keyboard_task(void);         /* scan once, update keys, send HID if changed */
void keyboard_recalibrate(void);
int32_t keyboard_median(int32_t *v, int n); /* of n numbers, which it moves around; 4096 for none */
bool keyboard_is_held(int group, int pos);
uint8_t keymap_code(int k);              /* what the key types: its remap, else the printed code; 0 for Fn keys */
#define REMAP_FN 0xFEu                    /* settings.remap value: this key is Fn (any number of keys may be) */
bool keyboard_key_is_fn(int k);          /* remapped to Fn, or the printed Fn unless it was remapped away while another
                                            key is Fn: the keyboard always keeps one */
void keyboard_hello(void);               /* the built-in Hello, world macro */
const char *keyboard_label(int g, int c); /* the name the key goes by now: the printed name of the code it types
                                            ("Fn" for Fn keys), so the built-in Fn+ keys follow moved keycaps */
bool keyboard_sent(int k);
extern bool keyboard_sim;         /* the virtual finger is on: sensors replaced, reports to the console */
extern bool keyboard_sim_host;    /* ... and to the computer too, over the channel in use (`sim host`) */
void keyboard_sim_on(bool on);
void keyboard_sim_key(int k, uint32_t um, uint32_t ms);        /* held and in the last report: SOCD did not drop it */       /* the key's HID code: remapped (settings.remap) or as printed */
int32_t keyboard_rest_noise(void); /* largest |reading - rest| among released keys in the last scan */
extern bool keyboard_log;          /* log presses to the serial console (default true) */
int32_t keyboard_scale_q12(void);  /* common-mode ratio reading/rest, 4096 = 1.0 (supply shifts) */
int32_t keyboard_group_scale_q12(int group);
void keyboard_print_state(void);
uint16_t keyboard_raw(int group, int pos); /* last scan, raw ADC (also the empty slots, e.g. the battery) */
int32_t keyboard_rest(int group, int pos); /* rest level taken at power-up (before the common-mode scale) */
extern uint32_t keyboard_scans;            /* completed scans since power-up */
extern bool keyboard_timing;               /* tap timing: log travel/hold of every press, send nothing */
void keyboard_print_taps(void);            /* tap count, shortest hold/travel/gap, hold histogram */
void keyboard_reset_taps(void);   /* scale, per-group scale, rest noise, held keys -> console */
