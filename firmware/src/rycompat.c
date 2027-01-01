#include "rycompat.h"
#include "macro.h"
#include "actions.h"
#include "light.h"
#include <string.h>
#include "adv.h"
#include "analog.h"
#include "fw.h"
#include "game.h"
#include "keyboard.h"
#include "keymap_fun68.h"
#include "profiles.h"
#include "settings.h"
#include "tusb.h"

/* ---- slots: slot = pos * 6 + group + 1 (row 0 = the FUN68's missing F-row), 128 of them ---- */
static int key_of_slot(int slot)
{
    if (slot < 0 || slot > 127 || slot % 6 == 0)
        return -1;
    int g = slot % 6 - 1, pos = slot / 6;
    if (g >= SENSOR_GROUPS || pos >= SENSOR_CHANNELS)
        return -1;
    return akey_from_slot(g, pos);
}

static int slot_of_key(int k)
{
    return akey_pos(k) * 6 + akey_group(k) + 1;
}

static bool fn_key(int k)
{
    return keyboard_key_is_fn(k); /* the printed Fn, or any key moved to Fn ([10, 1] from the app) */
}

/* ---- checksums: Bit7 everywhere, Bit8 for 0x07 / 0x08 (LED) ---- */
static bool sum_ok(const uint8_t *b)
{
    int n = (b[0] == 0x07 || b[0] == 0x08) ? 9 : 8;
    uint32_t s = 0;
    for (int i = 0; i < n; i++)
        s += b[i];
    return (s & 0xFFu) == 0xFFu;
}

/* ---- units: the driver's 0.005 mm vs our 20 um ---- */
static uint16_t raw_of(uint32_t units20) { return (uint16_t)(units20 * 4u); }
static uint8_t units_of(uint32_t raw)
{
    uint32_t u = (raw + 2u) / 4u;
    return (uint8_t)(u > 255u ? 255u : u);
}

static bool save_pending;
static uint32_t changed_ms;
static bool depth_on, cal_on;

static void changed(bool commit)
{
    changed_ms = fw_millis();
    if (commit)
        save_pending = true;
}

/* ---- what a key does, in the driver's 4-byte form ---- */
static void action_of(int k, int layer, uint8_t out[4], const struct key_cfg *cfg, const uint8_t *remap,
                      const struct adv_key *adv)
{
    memset(out, 0, 4);
    if (k < 0)
        return;
    if (fn_key(k)) {
        if (layer == 0) {
            out[0] = 10;
            out[1] = 1;
        }
        return;
    }
    const struct adv_key *a = &adv[k];
    uint8_t code = 0;
    if (a->type == ADV_MACRO) { /* [9, how, which, 0] */
        if (layer == 0) {
            out[0] = 9;
            out[1] = a->b;
            out[2] = a->a;
        }
        return;
    }
    if (a->type == ADV_MODTAP)
        code = layer == 0 ? a->b : layer == 1 ? a->a : 0; /* layer 0 = hold, layer 1 = tap */
    else if (a->type == ADV_DKS)
        code = a->code[layer];
    else if (a->type == ADV_TOGGLE)
        code = layer == 0 ? (a->a ? a->a : keymap_fun68[akey_group(k)][akey_pos(k)]) : 0;
    else if (layer == 0)
        code = cfg[k].role == KEY_ROLE_OFF ? 0 : remap[k] ? remap[k] : keymap_fun68[akey_group(k)][akey_pos(k)];
    out[2] = code;
}

static uint8_t mode_byte(int k)
{
    const struct key_cfg *c = &settings.keycfg[k];
    uint8_t t = settings.adv[k].type, m = t == ADV_DKS ? 2 : t == ADV_MODTAP ? 3 : t == ADV_TOGGLE ? 4 : 0;
    const struct key_cfg *e = actuation_cfg(k); /* the game mode counts too */
    if (e->mode >= KEY_MODE_RAPID || c->mode >= KEY_MODE_RAPID)
        m |= 0x80;
    return m;
}

/* DKS binding byte <-> our mask: p_n (2 bits per point): 1 tap at n, 2 hold n -> n+1, 3 hold from n to the end */
static uint8_t binding_of_mask(uint8_t m)
{
    uint8_t b = 0;
    for (int n = 0; n < 4; n++) {
        uint8_t p = 0;
        bool hold = n < 3 && (m & (1u << (2 * n + 1)));
        bool starts = hold && (n == 0 || !(m & (1u << (2 * n - 1))));
        if (starts) {
            bool through = n < 2 && (m & (1u << (2 * n + 3)));
            p = through ? 3 : 2;
        } else if (m & (1u << (2 * n))) {
            p = 1;
        }
        b |= (uint8_t)(p << (2 * n));
    }
    return b;
}

static uint8_t mask_of_binding(uint8_t b)
{
    uint8_t m = 0;
    for (int n = 0; n < 4; n++) {
        uint8_t p = (b >> (2 * n)) & 3u;
        if (p == 1)
            m |= (uint8_t)(1u << (2 * n));
        else if (p == 2 && n < 3)
            m |= (uint8_t)(1u << (2 * n + 1));
        else if (p == 3)
            for (int j = n; j < 3; j++)
                m |= (uint8_t)(1u << (2 * j + 1));
    }
    return m;
}

/* ---- the driver writes a key's action ---- */
static void set_action(int k, int layer, const uint8_t a[4])
{
    if (k < 0 || (fn_key(k) && (layer != 0 || a[0] == 10)))
        return; /* an Fn key: only something else on layer 0 changes it (the printed Fn then types that) */
    if (fn_key(k) && settings.remap[k] == REMAP_FN)
        settings.remap[k] = 0;
    struct adv_key *v = &settings.adv[k];
    uint8_t printed = keymap_fun68[akey_group(k)][akey_pos(k)];
    if (layer == 0 && a[0] == 10) { /* [10, 1, ...]: this key is Fn now */
        settings.remap[k] = REMAP_FN;
        v->type = ADV_NONE;
        return;
    }
    if (layer == 0 && a[0] == 9) { /* a macro: [9, how (0 N times, 1 on/off, 2 while held), which, 0] */
        if (a[2] < MACROS) {
            memset(v, 0, sizeof *v);
            v->type = ADV_MACRO;
            v->a = a[2];
            v->b = a[1] <= MACRO_HOLD ? a[1] : MACRO_ONCE;
        }
        return;
    }
    if (layer == 0 && v->type == ADV_MACRO)
        v->type = ADV_NONE; /* something else on a macro key: the macro goes */
    uint8_t code = a[0] == 0 ? a[2] : 0; /* only plain keys (type 0); mouse, media, macros: not ours */
    if (a[0] == 0 && !a[2] && a[1]) {    /* modifiers only, as a bit mask */
        for (int i = 0; i < 8; i++)
            if (a[1] & (1u << i)) {
                code = (uint8_t)(0xE0 + i);
                break;
            }
    }
    if (v->type == ADV_MODTAP) {
        if (layer == 0)
            v->b = code;
        else if (layer == 1)
            v->a = code;
    } else if (v->type == ADV_DKS) {
        v->code[layer] = code;
    } else if (v->type == ADV_TOGGLE) {
        if (layer == 0)
            v->a = code == printed ? 0 : code;
    } else if (layer == 0) {
        if (a[0] == 0 && !a[1] && !a[2] && !a[3]) {
            settings.keycfg[k].role = KEY_ROLE_OFF; /* [0,0,0,0] on layer 0: the key sends nothing */
        } else if (a[0] == 0) {
            if (settings.keycfg[k].role == KEY_ROLE_OFF)
                settings.keycfg[k].role = KEY_ROLE_HID;
            settings.remap[k] = code == printed ? 0 : code;
        }
    }
}

static void set_mode(int k, uint8_t m)
{
    if (k < 0)
        return;
    struct adv_key *v = &settings.adv[k];
    struct key_cfg *c = &settings.keycfg[k];
    uint8_t base = m & 0x7Fu, was = v->type;
    uint8_t want = base == 2 ? ADV_DKS : base == 3 ? ADV_MODTAP : (base == 4 || base == 5) ? ADV_TOGGLE : ADV_NONE;
    if (want != was) {
        uint8_t printed = keymap_fun68[akey_group(k)][akey_pos(k)];
        memset(v, 0, sizeof *v);
        v->type = want;
        if (want == ADV_MODTAP) {
            v->b = printed; /* the driver writes the layers right after */
            v->a = printed;
        } else if (want == ADV_DKS) {
            v->code[0] = printed;
            v->mask[0] = 0x55 & 0x7F; /* a tap at every point until the driver says otherwise */
        }
    }
    if (m & 0x80) {
        if (c->mode == KEY_MODE_NORMAL)
            c->mode = KEY_MODE_RAPID; /* keep continuous if it was */
    } else {
        c->mode = KEY_MODE_NORMAL;
    }
}

/* ---- 0xE5 / 0x65: per-key magnetism, one array per sub-command ---- */
static bool u16_sub(uint8_t sub) { return sub <= 4 || sub == 6 || sub == 0xFE; }

static uint16_t get_value(uint8_t sub, int k)
{
    const struct key_cfg *c = actuation_cfg(k);
    const struct adv_key *a = &settings.adv[k];
    switch (sub) {
    case 0x00:
    case 0x01: /* press, lift: our release is press - hysteresis; the driver shows them equal */
        return raw_of(c->mode >= KEY_MODE_RAPID ? (c->act ? c->act : RT_FIRST_UM / KEY_UNIT_UM)
                                                : (c->act ? c->act : ACT_DEFAULT));
    case 0x02: return raw_of(c->rt_down ? c->rt_down : RT_DEFAULT);
    case 0x03: return raw_of(c->rt_up ? c->rt_up : RT_DEFAULT);
    case 0x04: return a->type == ADV_DKS ? raw_of(a->a ? a->a : 50u) : 60u;
    case 0x05: return a->type == ADV_MODTAP ? (a->ms10 ? a->ms10 : 20u) : 0u;
    case 0x06: return raw_of(settings.rt_dz ? settings.rt_dz : RT_BOTTOM_DZ_UM / KEY_UNIT_UM);
    case 0x07: return mode_byte(k);
    case 0x09: return 0xFF; /* no snap tap pair */
    case 0xFB: return 0;    /* top dead zone */
    case 0xFC: return 25;   /* switch type: the stock's "炫光" for every key */
    case 0xFE: {            /* calibration screen: depth in 0.01 mm, 300 = done */
        uint32_t um = akey_v_um[k];
        if (cal_on && akey_span_q16(k)) {
            uint32_t d = analog_cal_seen_q16(k) * AKEY_TRAVEL_UM / akey_span_q16(k);
            um = d > AKEY_TRAVEL_UM ? AKEY_TRAVEL_UM : d;
        }
        return (uint16_t)(um / 10u);
    }
    default: return 0;
    }
}

static void set_value(uint8_t sub, int k, uint32_t v)
{
    if (k < 0)
        return;
    struct key_cfg *c = &settings.keycfg[k];
    struct adv_key *a = &settings.adv[k];
    switch (sub) {
    case 0x00: {
        uint8_t u = units_of(v);
        u = u < 5 ? 5 : u > 170 ? 170 : u; /* 0.1 .. 3.4 mm */
        c->act = u;
        break;
    }
    case 0x02: c->rt_down = units_of(v) ? units_of(v) : 1; break;
    case 0x03: c->rt_up = units_of(v) ? units_of(v) : 1; break;
    case 0x04: if (a->type == ADV_DKS) a->a = units_of(v) < 15 ? 15 : units_of(v); break;
    case 0x05: if (a->type == ADV_MODTAP) a->ms10 = (uint8_t)v; break;
    case 0x06: settings.rt_dz = units_of(v); break; /* ours is one for all keys: the last write wins */
    case 0x07: set_mode(k, (uint8_t)v); break;
    default: break; /* lift (0x01), snap (0x09), top zone (0xFB), switch type (0xFC): not in our model */
    }
}

static void e5_get(const uint8_t *req, uint8_t *resp)
{
    uint8_t sub = req[1], page = req[3];
    memset(resp, 0, 64);
    if (req[2] != 1) { /* single key: value in b[0..1] */
        int k = key_of_slot(req[3]);
        uint16_t v = k >= 0 ? get_value(sub, k) : 0;
        resp[0] = (uint8_t)v;
        resp[1] = (uint8_t)(v >> 8);
        return;
    }
    if (sub == 0x0A) { /* DKS bindings: page = row (binding) * 2 + half */
        int row = page >> 1, base = (page & 1) * 64;
        if (row > 3)
            return;
        for (int i = 0; i < 64; i++) {
            int k = key_of_slot(base + i);
            if (k >= 0 && settings.adv[k].type == ADV_DKS && settings.adv[k].code[row])
                resp[i] = binding_of_mask(settings.adv[k].mask[row]);
        }
        return;
    }
    bool wide = u16_sub(sub);
    int per = wide ? 32 : 64;
    if (page >= (wide ? 4 : 2))
        return;
    for (int i = 0; i < per; i++) {
        int k = key_of_slot(page * per + i);
        if (k < 0)
            continue;
        uint16_t v = get_value(sub, k);
        if (wide) {
            resp[2 * i] = (uint8_t)v;
            resp[2 * i + 1] = (uint8_t)(v >> 8);
        } else {
            resp[i] = (uint8_t)v;
        }
    }
}

static void e5_set(const uint8_t *req)
{
    uint8_t sub = req[1];
    bool commit = req[4] != 0;
    if (sub == 0xFE || sub == 0xFF || sub == 0x0A)
        return;
    if (req[2] == 0) { /* one key */
        int k = key_of_slot(req[3]);
        if (sub == 0x08) { /* DKS: 4 binding bytes */
            if (k >= 0 && settings.adv[k].type == ADV_DKS)
                for (int r = 0; r < 4; r++)
                    settings.adv[k].mask[r] = mask_of_binding(req[8 + r]);
        } else {
            set_value(sub, k, u16_sub(sub) ? (uint32_t)(req[8] | (req[9] << 8)) : req[8]);
        }
    } else if (req[2] == 1) { /* a chunk of the whole array */
        bool wide = u16_sub(sub);
        int chunk = req[3];
        if (chunk > (wide ? 4 : 2))
            return;
        int bytes = 56, first = chunk * 56;
        int total = wide ? 256 : 128;
        if (first + bytes > total)
            bytes = total - first;
        for (int i = 0; i < bytes; i += wide ? 2 : 1) {
            int slot = (first + i) / (wide ? 2 : 1);
            int k = key_of_slot(slot);
            set_value(sub, k, wide ? (uint32_t)(req[8 + i] | (req[9 + i] << 8)) : req[8 + i]);
        }
    }
    game_refresh();
    adv_reset();
    changed(commit);
}

/* ---- 0x8A / 0x0A key matrix, 0x90 / 0x10 Fn layer ---- */
static uint8_t matrix_buf[512];
static int matrix_layer = -1, fn_layer_buf = -1;

static void matrix_get(const uint8_t *req, uint8_t *resp)
{
    int prof = req[1], page = req[3], layer = req[4];
    memset(resp, 0, 64);
    if (req[2] != 0xFF || page > 7 || layer > 3 || prof > 3)
        return;
    const struct key_cfg *cfg = settings.keycfg;
    const uint8_t *remap = settings.remap;
    const struct adv_key *adv = settings.adv;
    if (prof != settings.profile) { /* another profile: from its page, or the defaults */
        static struct key_cfg zero_cfg[68]; /* never written; not const: zeros cost nothing in RAM's .bss, 1.3 KB in flash */
        static uint8_t zero_remap[68];
        static struct adv_key zero_adv[68];
        const struct profile_page *p = profile_peek(prof);
        cfg = p ? p->keycfg : zero_cfg;
        remap = p ? p->remap : zero_remap;
        adv = p ? p->adv : zero_adv;
    }
    for (int i = 0; i < 16; i++)
        action_of(key_of_slot(page * 16 + i), layer, resp + 4 * i, cfg, remap, adv);
}

static void matrix_set(const uint8_t *req)
{
    int prof = req[1];
    if (prof != settings.profile || prof > 3)
        return; /* only the active profile is edited from the driver */
    if (req[2] != 0xFF) { /* one key */
        int layer = req[6];
        if (layer <= 3)
            set_action(key_of_slot(req[2]), layer, req + 8);
        actions_keep_connections(); /* a remap can take away the last E (Bluetooth 1) ... */
        adv_reset();
        changed(req[5] != 0);
        return;
    }
    int chunk = req[3], len = req[4], last = req[5], layer = req[6];
    if (layer > 3 || chunk > 9 || len > 56 || chunk * 56 + len > 512)
        return;
    if (chunk == 0) {
        memset(matrix_buf, 0, sizeof matrix_buf);
        matrix_layer = layer;
    }
    if (layer != matrix_layer)
        return;
    memcpy(matrix_buf + chunk * 56, req + 8, (size_t)len);
    if (last) {
        for (int slot = 0; slot < 128; slot++)
            set_action(key_of_slot(slot), layer, matrix_buf + 4 * slot);
        matrix_layer = -1;
        adv_reset();
        actions_keep_connections();
        changed(true);
    }
}

static void fn_action(int k, uint8_t out[4])
{
    memset(out, 0, 4);
    if (k < 0)
        return;
    int a = action_fn(k); /* a function of the table, else the user's code or macro, else F1..F12 */
    uint8_t ec = keymap_code(k);
    int fi = ec >= 0x1E && ec <= 0x27 ? ec - 0x1E : ec == 0x2D ? 10 : ec == 0x2E ? 11 : -1;
    if (a >= ACT_BT1 && a <= ACT_USB) {
        static const uint8_t chv[5] = {0, 1, 2, 5, 6};
        out[0] = 14; /* channel: BT1..3, 2.4 GHz, USB, as the stock codes them */
        out[2] = chv[a - ACT_BT1];
    } else if (a >= ACT_PROFILE1 && a <= ACT_PROFILE4) {
        out[0] = 8; /* the stock's profile keys: [8, 0, 4, n] */
        out[2] = 4;
        out[3] = (uint8_t)(a - ACT_PROFILE1);
    } else if (a) {
        /* our other functions and "nothing": no stock code, [0, 0, 0, 0] */
    } else if (settings.fnmap[k] >= MACRO_FN) { /* a macro on the Fn layer: [9, once, which, 0] */
        out[0] = 9;
        out[2] = (uint8_t)(settings.fnmap[k] - MACRO_FN);
    } else if (settings.fnmap[k]) {
        out[2] = settings.fnmap[k];
    } else if (fi >= 0) {
        out[2] = (uint8_t)(0x3A + fi); /* Fn + number row = F1..F12, as the stock */
    }
}

static void fn_get(const uint8_t *req, uint8_t *resp)
{
    int page = req[4];
    memset(resp, 0, 64);
    if (req[3] != 0xFF || page > 7 || req[2] > 1)
        return;
    if (req[2] == 1)
        return; /* our Fn layer is one: the second one is empty */
    for (int i = 0; i < 16; i++)
        fn_action(key_of_slot(page * 16 + i), resp + 4 * i);
}

static void fn_set_one(int k, const uint8_t a[4])
{
    if (k < 0 || fn_key(k))
        return;
    uint8_t cur[4], def[4];
    fn_action(k, cur);
    if (!memcmp(cur, a, 4))
        return; /* as it is (the app writes back the whole layer it read) */
    settings.fnmap[k] = 0;
    settings.act[1][k] = ACT_NONE;
    fn_action(k, def);
    if (!memcmp(def, a, 4))
        return; /* the built-in one again */
    if (a[0] == 0 && a[2])
        settings.fnmap[k] = a[2]; /* a plain key */
    else if (a[0] == 0)
        settings.act[1][k] = ACT_OFF; /* [0, 0, 0, 0] over a built-in: nothing */
    else if (a[0] == 9 && a[2] < MACROS)
        settings.fnmap[k] = (uint8_t)(MACRO_FN + a[2]); /* a macro (played once from the Fn layer) */
    else if (a[0] == 14)
        settings.act[1][k] = (uint8_t)(a[2] <= 2 ? ACT_BT1 + a[2] : a[2] == 5 ? ACT_DONGLE : a[2] == 6 ? ACT_USB : ACT_NONE);
    else if (a[0] == 8 && a[2] == 4 && a[3] < 4)
        settings.act[1][k] = (uint8_t)(ACT_PROFILE1 + a[3]);
}

static void fn_set(const uint8_t *req)
{
    if (req[2] != 0)
        return; /* only the first Fn layer */
    if (req[3] != 0xFF) {
        fn_set_one(key_of_slot(req[3]), req + 8);
        actions_keep_connections();
        changed(true);
        return;
    }
    int chunk = req[4], len = req[5], last = req[6];
    if (chunk > 9 || len > 56 || chunk * 56 + len > 512)
        return;
    if (chunk == 0) {
        memset(matrix_buf, 0, sizeof matrix_buf);
        fn_layer_buf = 0;
    }
    if (fn_layer_buf != 0)
        return;
    memcpy(matrix_buf + chunk * 56, req + 8, (size_t)len);
    if (last) {
        for (int slot = 0; slot < 128; slot++)
            fn_set_one(key_of_slot(slot), matrix_buf + 4 * slot);
        fn_layer_buf = -1;
        actions_keep_connections();
        changed(true);
    }
}

/* ---- events: interface 1, report 5, 31 bytes after the id ---- */
static bool event(uint8_t type, uint8_t a, uint8_t b, uint8_t c)
{
    if (!tud_mounted() || !tud_hid_n_ready(1))
        return false;
    uint8_t e[31] = {type, a, b, c};
    return tud_hid_n_report(1, 5, e, sizeof e);
}

bool ry_event(uint8_t type, uint8_t a)
{
    return event(type, a, 0, 0);
}

int ry_key_of_slot(int slot)
{
    return key_of_slot(slot);
}

void ry_profile_changed(int p)
{
    event(0x01, (uint8_t)p, 0, 0);
}

void ry_task(uint32_t now)
{
    if (save_pending && now - changed_ms >= 50u) { /* the stock too: announce, write in the main loop, done */
        save_pending = false;
        event(0x0F, 1, 0, 0);
        settings_save();
        event(0x0F, 0, 0, 0);
    }
    static uint32_t last_ev;
    static bool zero_sent = true;
    if (depth_on && now - last_ev >= 8u) { /* the deepest key, ~120 events/s; the app shows one number */
        uint32_t best = 0;
        int bk = -1;
        for (int k = 0; k < AKEYS; k++)
            if (akey_v_um[k] > best) {
                best = akey_v_um[k];
                bk = k;
            }
        if (best >= 100u && bk >= 0) {
            uint32_t raw = best / 5u;
            if (event(0x1B, (uint8_t)raw, (uint8_t)(raw >> 8), (uint8_t)slot_of_key(bk))) {
                last_ev = now;
                zero_sent = false;
            }
        } else if (!zero_sent && event(0x1B, 0, 0, 0)) {
            zero_sent = true;
            last_ev = now;
        }
    }
}

/* ---- the dispatcher ---- */
void ry_request(const uint8_t req[64], uint8_t resp[64])
{
    if (req[0] == 0x0D || req[0] == 0x0E) { /* music / screen colour stream: up to 50 a second, maybe no sum */
        light_stream(req);
        return;
    }
    if (!sum_ok(req))
        return; /* the stock ignores a frame with a wrong sum: echo */
    switch (req[0]) {
    case 0x84: resp[1] = settings.profile < 2 ? settings.profile : 0; break; /* the app knows profiles 0..1 */
    case 0x04:
        if (req[1] < PROFILES && req[1] != settings.profile) {
            profile_switch(req[1]); /* flash: two pages, a few ms */
            event(0x01, req[1], 0, 0);
        }
        break;
    case 0x89: memset(resp + 1, 0, 5); break; /* Windows, Fn layer 0, no extras */
    case 0x83: resp[2] = 0; break;           /* 8 kHz */
    case 0x86: resp[1] = 0; break;           /* debounce 0 ms */
    case 0x91: {
        uint16_t s = settings.sleep_after_s ? settings.sleep_after_s : 300u, v[4] = {s, s, 780, 1680};
        memset(resp + 8, 0, 8);
        for (int i = 0; i < 4; i++) {
            resp[8 + 2 * i] = (uint8_t)v[i];
            resp[9 + 2 * i] = (uint8_t)(v[i] >> 8);
        }
        break;
    }
    case 0x11: {
        uint16_t s = (uint16_t)(req[8] | (req[9] << 8));
        if (s >= 30u && s != settings.sleep_after_s) {
            settings.sleep_after_s = s;
            changed(true);
        }
        break;
    }
    case 0x87: light_ry_get(resp); break;
    case 0x07: light_ry_set(req); break;
    case 0x88: { static const uint8_t l[8] = {0x88, 1, 3, 4, 8, 0xFF, 0xFF, 0xFF}; memcpy(resp, l, 8); break; }
    case 0x8A: matrix_get(req, resp); break;
    case 0x0A: matrix_set(req); break;
    case 0x90: fn_get(req, resp); break;
    case 0x10: fn_set(req); break;
    case 0xE5: e5_get(req, resp); break;
    case 0x65: e5_set(req); break;
    case 0x8B: macro_ry_get(req, resp); break;
    case 0x0B: macro_ry_set(req); break;
    case 0x8C: light_pic_get(req, resp); break;
    case 0x0C: light_pic_set(req); break;
    case 0x1B: depth_on = req[1] != 0; break;
    case 0x1E: /* the app's calibration: into our own wizard (our page), never the vendor's 0x08032800 */
        if (req[1]) {
            analog_cal_start(true);
            cal_on = true;
        } else if (cal_on) {
            cal_on = false;
            if (analog_cal_apply() > 0)
                changed(true);
        }
        break;
    case 0x1C: break; /* rest calibration: ours is taken at power-up; never 0x08032000 */
    case 0x01:        /* factory reset: never (our data stays; the app fills its own defaults) */
    case 0xAC:        /* external flash chip erase: never */
    default: break;   /* everything else: the echo, as the stock answers what it does not know */
    }
}
