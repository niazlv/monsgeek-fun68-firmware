#include "aout.h"
#include "cold.h"
#include <string.h>
#include "actuation.h"
#include "analog.h"
#include "settings.h"
#include "tusb.h"
#include "fw.h"
#include "radio.h"
#include "keyboard.h"

#define HID_INST_GAMEPAD 3

static uint32_t vmax[AKEYS]; /* fastest um/ms on the way down since the key left its top */
static uint32_t t_start[AKEYS]; /* DWT when the key passed VEL_START_UM on the way down (0 = not yet) */
uint32_t aout_pad_sent, aout_pad_busy, aout_pad_fail;
int8_t aout_pad_axes[6];
static uint32_t pad_test_until;
#define DWT_NOW (*(volatile uint32_t *)0xE0001004u)
#define VEL_START_UM 300u
#define VEL_T_FAST_US 1500u   /* 0.3 mm -> actuation this fast = velocity 127 */
#define VEL_T_SLOW_US 80000u  /* this slow = velocity 1 */

/* log2 in Q8 of x >= 1 (integer part from clz, 8 bits of fraction from the next mantissa bits, linear) */
static int32_t log2_q8(uint32_t x)
{
    int e = 31 - __builtin_clz(x);
    uint32_t frac = e >= 8 ? (x >> (e - 8)) & 0xFFu : (x << (8 - e)) & 0xFFu;
    return (e << 8) + (int32_t)frac;
}

/* velocity from the travel time 0.3 mm -> actuation, log scale like a piano: 1.5 ms -> 127, 80 ms -> 1 */
static uint8_t velocity_from_time(uint32_t us)
{
    if (us <= VEL_T_FAST_US)
        return 127;
    if (us >= VEL_T_SLOW_US)
        return 1;
    int32_t span = log2_q8(VEL_T_SLOW_US) - log2_q8(VEL_T_FAST_US);
    int32_t v = 1 + 126 * (log2_q8(VEL_T_SLOW_US) - log2_q8(us)) / span;
    return (uint8_t)(v < 1 ? 1 : v > 127 ? 127 : v);
}

COLD void aout_pad_test(void)
{
    pad_test_until = fw_millis() + 3000u;
}

static int32_t axis_value(uint32_t um)
{
    if (um <= AXIS_DEAD_UM)
        return 0;
    int32_t v = (int32_t)((um - AXIS_DEAD_UM) * 127u / (AXIS_FULL_UM - AXIS_DEAD_UM));
    return v > 127 ? 127 : v;
}

uint8_t aout_velocity(int k)
{
    if (t_start[k]) /* travel time from 0.3 mm to now (called at the actuation point) */
        return velocity_from_time((DWT_NOW - t_start[k]) / fw_cpu_mhz);
    uint32_t v = vmax[k] * 127u / VEL_FULL; /* fallback: pressed faster than one scan */
    return (uint8_t)(v < 1u ? 1u : v > 127u ? 127u : v);
}

void aout_scan(void)
{
    if (keyboard_sim)
        return; /* the virtual finger moves no mouse and no gamepad */
    /* skip the loop entirely when no key has an analog role (checked every 100 ms: settings change rarely) */
    static uint32_t checked_ms;
    static bool roles;
    if (fw_millis() - checked_ms >= 100u || !checked_ms) {
        checked_ms = fw_millis() | 1u;
        roles = false;
        for (int k = 0; k < AKEYS; k++)
            if (settings.keycfg[k].role == KEY_ROLE_AXIS || settings.keycfg[k].role == KEY_ROLE_MIDI ||
                settings.keycfg[k].role == KEY_ROLE_MOUSE)
                roles = true;
    }
    static uint32_t mouse_ms;
    if (roles && fw_millis() != mouse_ms) {
        mouse_ms = fw_millis();
        aout_mouse_tick();
    }
    bool test = (int32_t)(fw_millis() - pad_test_until) < 0;
    if (!roles && !test)
        return;
    /* gamepad: per axis the deepest + key minus the deepest - key */
    int32_t pos[6] = {0}, neg[6] = {0};
    bool any = false;
    for (int k = 0; k < AKEYS; k++) {
        const struct key_cfg *c = &settings.keycfg[k];
        if (c->role == KEY_ROLE_MIDI) {
            int32_t s = akey_v_speed[k];
            uint32_t um = akey_v_um[k];
            if (um < 200u) {
                vmax[k] = 0;
                t_start[k] = 0;
            } else if (s > 0 && (uint32_t)s > vmax[k]) {
                vmax[k] = (uint32_t)s;
            }
            if (um >= VEL_START_UM && !t_start[k])
                t_start[k] = DWT_NOW | 1u;
            continue;
        }
        if (c->role != KEY_ROLE_AXIS)
            continue;
        any = true;
        int a = c->arg & 7u;
        if (a > 5)
            continue;
        int32_t v = axis_value(akey_v_um[k]);
        if (c->arg & AXIS_NEG) {
            if (v > neg[a])
                neg[a] = v;
        } else if (v > pos[a]) {
            pos[a] = v;
        }
    }
    if (test) { /* pad test: left stick swept -127..127 over a second, three times */
        any = true;
        int32_t ph = (int32_t)(fw_millis() % 1000u) * 254 / 1000 - 127;
        pos[AXIS_LX] = ph > 0 ? ph : 0;
        neg[AXIS_LX] = ph < 0 ? -ph : 0;
    }
    if (!any || !tud_mounted())
        return;
    if (!tud_hid_n_ready(HID_INST_GAMEPAD)) {
        aout_pad_busy++;
        return;
    }
    /* TinyUSB's gamepad report: x, y (left stick), z, rz (right stick), rx, ry (triggers as axes) */
    static const uint8_t slot[6] = {0, 1, 2, 3, 4, 5};
    hid_gamepad_report_t r;
    memset(&r, 0, sizeof r);
    int8_t *f = (int8_t *)&r;
    for (int a = 0; a < 6; a++) {
        int32_t v = pos[a] - neg[a];
        if (a >= AXIS_LT) /* triggers: 0..127 -> -127..127 so that "released" is the far end */
            v = (pos[a] > neg[a] ? pos[a] : neg[a]) * 2 - 127;
        f[slot[a]] = (int8_t)(v < -127 ? -127 : v > 127 ? 127 : v);
    }
    memcpy(aout_pad_axes, f, 6);
    static hid_gamepad_report_t last;
    if (!memcmp(&r, &last, sizeof r))
        return;
    if (tud_hid_n_report(HID_INST_GAMEPAD, 0, &r, sizeof r)) {
        last = r;
        aout_pad_sent++;
    } else {
        aout_pad_fail++;
    }
}

/* ---- analog mouse: keys with role mouse; speed grows with the square of the depth past 0.3 mm, 3 px/ms at the
 * bottom (3000 px/s), the wheel up to 30 detents/s; buttons at 1.0 mm. USB: report 2 of interface 1; radio: moves
 * buttons and wheel (radio_send_mouse) ---- */
#define MOUSE_DEAD_UM 300
#define MOUSE_SPAN_UM 3000
#define MOUSE_VMAX_Q8 768   /* 3 px per ms, Q8 */
#define WHEEL_VMAX_Q8 8     /* 0.03 detent per ms, Q8 */
#define HID_INST_MOUSE 1

void aout_mouse_tick(void)
{
    static int32_t ax, ay, aw;
    static uint8_t last_btn;
    uint8_t btn = 0;
    bool any = false;
    for (int k = 0; k < AKEYS; k++) {
        const struct key_cfg *c = &settings.keycfg[k];
        if (c->role != KEY_ROLE_MOUSE)
            continue;
        any = true;
        int32_t um = (int32_t)akey_v_um[k];
        if (c->arg == MOUSE_BTN_L || c->arg == MOUSE_BTN_R) {
            if (um >= 1000)
                btn |= c->arg == MOUSE_BTN_L ? 1u : 2u;
            continue;
        }
        if (um <= MOUSE_DEAD_UM)
            continue;
        int32_t t = (um - MOUSE_DEAD_UM) * 256 / MOUSE_SPAN_UM; /* 0..256 */
        t = t > 256 ? 256 : t;
        int32_t v = c->arg >= MOUSE_WHEEL_UP ? WHEEL_VMAX_Q8 * t * t / 65536 : MOUSE_VMAX_Q8 * t * t / 65536;
        switch (c->arg) {
        case MOUSE_UP: ay -= v; break;
        case MOUSE_DOWN: ay += v; break;
        case MOUSE_LEFT: ax -= v; break;
        case MOUSE_RIGHT: ax += v; break;
        case MOUSE_WHEEL_UP: aw += v ? v : 1; break;
        case MOUSE_WHEEL_DOWN: aw -= v ? v : 1; break;
        default: break;
        }
    }
    if (!any)
        return;
    int32_t dx = ax / 256, dy = ay / 256, dw = aw / 256;
    dx = dx > 127 ? 127 : dx < -127 ? -127 : dx;
    dy = dy > 127 ? 127 : dy < -127 ? -127 : dy;
    if (!dx && !dy && !dw && btn == last_btn)
        return;
    bool sent;
    if (radio_mode() == RADIO_MODE_USB)
        sent = tud_mounted() && tud_hid_n_ready(HID_INST_MOUSE) &&
               tud_hid_n_mouse_report(HID_INST_MOUSE, 2, btn, (int8_t)dx, (int8_t)dy, (int8_t)dw, 0);
    else
        sent = radio_send_mouse(btn, (int16_t)dx, (int16_t)dy, (int8_t)dw, 1000u);
    if (sent) { /* what went out leaves the accumulators; the rest waits for the next ms */
        ax -= dx * 256;
        ay -= dy * 256;
        aw -= dw * 256;
        last_btn = btn;
    }
}

void aout_key(int k, bool down)
{
    const struct key_cfg *c = &settings.keycfg[k];
    if (c->role != KEY_ROLE_MIDI || !tud_mounted())
        return;
    uint8_t note = c->arg & 0x7Fu;
    uint8_t msg[3] = {down ? 0x90 : 0x80, note, down ? aout_velocity(k) : 0x40};
    tud_midi_stream_write(0, msg, 3);
    if (!down) {
        vmax[k] = 0;
        t_start[k] = 0;
    }
}
