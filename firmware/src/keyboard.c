#include "keyboard.h"
#include "actions.h"
#include "radio.h"
#include "macro.h"
#include <string.h>
#include "cdc_io.h"
#include "cold.h"
#include "fw.h"
#include "guard.h"
#include "keymap_fun68.h"
#include "actuation.h"
#include "analog.h"
#include "settings.h"
#include "aout.h"
#include "game.h"
#include "typing.h"
#include "adv.h"
#include "text.h"
#include "sensors.h"
#include "tusb.h"

/* press/release thresholds moved to actuation.c (micrometres, per key); default 1.0 mm / 0.6 mm = the old 300 / 150
 * counts of ~1000 */
#define ESC_BOOT_RAW  2000 /* Esc rest ~2550 (LED supply off) / ~2850 (on); pressed ~1400-1700 */
#define HID_KEY_H     0x0B
#define HID_KEY_F1    0x3A

bool keyboard_log = true;

static bool staged[AKEYS]; /* text.c sends this held key */
static uint16_t frame[SENSOR_GROUPS][SENSOR_CHANNELS];
static int32_t rest[SENSOR_GROUPS][SENSOR_CHANNELS];
static bool held[SENSOR_GROUPS][SENSOR_CHANNELS];
static bool consumed[SENSOR_GROUPS][SENSOR_CHANNELS];
static keyboard_hook hook;
static keyboard_sink sink; /* NULL = USB HID */
static int32_t noise;
static int init_rc;
uint32_t keyboard_scans;
bool keyboard_timing; /* tap timing: log every press, send nothing to the host */
#define DWT_NOW (*(volatile uint32_t *)0xE0001004u) /* enabled by sensors_init */
#define MOVE_DELTA 60 /* the key has started to move: well above the rest noise (8-20), well below the press (300) */
static uint32_t move_t[SENSOR_GROUPS][SENSOR_CHANNELS], down_t[SENSOR_GROUPS][SENSOR_CHANNELS];
static uint32_t taps_n, hold_min_us = 0xFFFFFFFFu, in_min_us = 0xFFFFFFFFu, gap_min_us = 0xFFFFFFFFu, last_up_t;
static uint32_t hold_hist[7]; /* <10, <20, <30, <50, <100, <200, >=200 ms */
static int32_t scale_q12 = 4096; /* common-mode ratio reading/rest of the last scan, 4096 = 1.0 */
static int32_t group_q12[SENSOR_GROUPS];
static int32_t ref_sum;          /* sum of all key readings when the median was last taken */
static uint32_t skipped_scans;   /* scans thrown away as a supply step (cable in/out mid-scan, LED supply) */
/* where a scan's time goes (cycles, max of the last second): scan, supply check + median, analog layer, decisions,
 * report. Printed by keyboard_print_state() */
static uint32_t prof[5], prof_sum[5], prof_n, prof_n_last, prof_at;

static const struct { uint8_t mod, key; } hello[] = {
    {0x02, 0x0B}, {0, 0x08}, {0, 0x0F}, {0, 0x0F}, {0, 0x12}, /* H e l l o */
    {0, 0x36}, {0, 0x2C},                                     /* , space */
    {0, 0x1A}, {0, 0x12}, {0, 0x15}, {0, 0x0F}, {0, 0x07},   /* w o r l d */
};
static int macro_pos = -1;

static int32_t iabs(int32_t v)
{
    return v < 0 ? -v : v;
}

static bool is_key(int g, int c)
{
    return keyname_fun68(g, c)[0] != 0;
}

/* Fn keys: the keys remapped to REMAP_FN, and the printed Fn unless it was remapped away while another key is Fn.
 * Worked out once a millisecond (a remap can come from the console, the app or a profile), not per scan */
static uint8_t fn_list[8];
static int fn_n;
static uint32_t fn_ms = 0xFFFFFFFFu;

static void fn_refresh(void)
{
    uint32_t now = fw_millis();
    if (now == fn_ms)
        return;
    fn_ms = now;
    fn_n = 0;
    static int printed = -2; /* the key with Fn printed on it, found once (main.c asks only after keyboard_init: before
                                it the key tables are empty and "none" would stick - 31.12) */
    if (printed == -2) {
        printed = -1;
        for (int k = 0; k < AKEYS; k++)
            if (!strcmp(keyname_fun68(akey_tab_g[k], akey_tab_c[k]), "Fn"))
                printed = k;
    }
    for (int k = 0; k < AKEYS && fn_n < 8 && !keyboard_safe; k++)
        if (settings.remap[k] == REMAP_FN)
            fn_list[fn_n++] = (uint8_t)k;
    if (keyboard_safe) { /* safe mode: the printed Fn and nothing else */
        if (printed >= 0)
            fn_list[fn_n++] = (uint8_t)printed;
        return;
    }
    if (printed >= 0 && (settings.remap[printed] == 0 || fn_n == 0) && settings.remap[printed] != REMAP_FN && fn_n < 8)
        fn_list[fn_n++] = (uint8_t)printed;
}

COLD void keyboard_hello(void) /* the built-in "Hello, world" macro (the hello function, Fn+H by default) */
{
    if (macro_pos < 0) {
        macro_pos = 0;
        if (keyboard_log)
            cdc_fmt("macro: Hello, world\r\n");
    }
}

bool keyboard_key_is_fn(int k)
{
    fn_refresh();
    for (int i = 0; i < fn_n; i++)
        if (fn_list[i] == k)
            return true;
    return false;
}

static bool is_fn(int g, int c)
{
    int k = akey_from_slot(g, c);
    return k >= 0 && keyboard_key_is_fn(k);
}

const char *keyboard_label(int g, int c)
{
    int k = akey_from_slot(g, c);
    if (k < 0)
        return keyname_fun68(g, c);
    if (keyboard_key_is_fn(k))
        return "Fn";
    uint8_t r = keyboard_safe ? 0 : settings.remap[k];
    if (!r)
        return keyname_fun68(g, c);
    for (int g2 = 0; g2 < SENSOR_GROUPS; g2++)
        for (int c2 = 0; c2 < SENSOR_CHANNELS; c2++)
            if (keymap_fun68[g2][c2] == r && keyname_fun68(g2, c2)[0])
                return keyname_fun68(g2, c2);
    return keyname_fun68(g, c); /* a code that is not on the board (F5, End): the key keeps its own Fn+ */
}

COLD static void average(int32_t out[SENSOR_GROUPS][SENSOR_CHANNELS], int n)
{
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            out[g][c] = 0;
    for (int i = 0; i < n; i++) {
        fw_poll();
        sensors_scan(frame);
        for (int g = 0; g < SENSOR_GROUPS; g++)
            for (int c = 0; c < SENSOR_CHANNELS; c++)
                out[g][c] += frame[g][c];
    }
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            out[g][c] /= n;
}

COLD void keyboard_recalibrate(void)
{
    average(rest, 64);
}

COLD int keyboard_init(void)
{
    init_rc = sensors_init();
    if (init_rc)
        return init_rc;
    static int32_t now[SENSOR_GROUPS][SENSOR_CHANNELS];
    average(now, 16);
    if (now[0][0] < ESC_BOOT_RAW) /* Esc held while plugging in -> vendor bootloader */
        guard_enter_iap_reason(GUARD_REASON_ESC_AT_BOOT);
    keyboard_recalibrate();
    analog_init();
    analog_fix_rest(rest); /* keys held at power-up: rest from the stock factory pattern instead */
    game_init();
    typing_load(); /* the statistics kept in flash */
    adv_reset();   /* which keys have an advanced role */
    return 0;
}

void keyboard_set_hook(keyboard_hook h)
{
    hook = h;
}

static bool (*last_drop)[SENSOR_CHANNELS]; /* SOCD: dropped in the last report */

bool keyboard_sent(int k) /* held and actually in the report (not dropped by SOCD, not consumed) */
{
    int g = akey_tab_g[k], c = akey_tab_c[k];
    return held[g][c] && !consumed[g][c] && !(last_drop && last_drop[g][c]);
}

uint8_t keymap_code(int k)
{
    if (k < 0 || k >= AKEYS)
        return 0;
    if (keyboard_key_is_fn(k))
        return 0;
    uint8_t r = keyboard_safe ? 0 : settings.remap[k];
    if (r)
        return r;
    uint8_t d = keymap_fun68[akey_tab_g[k]][akey_tab_c[k]];
    if ((settings.locks & LOCK_MAC) && !keyboard_safe) /* Mac mode, as the stock (FUN_080120f8): Control, Option, Command from the left, */
        d = d == 0xE3 ? 0xE2 : d == 0xE2 ? 0xE3 : d == 0xE6 ? 0xE7 : d; /* Command right of Space as on a Mac */
    return d;
}

bool keyboard_is_held(int g, int c)
{
    return held[g][c];
}

int32_t keyboard_rest_noise(void)
{
    return noise;
}

static bool fn_held(void)
{
    fn_refresh();
    for (int i = 0; i < fn_n; i++)
        if (held[akey_tab_g[fn_list[i]]][akey_tab_c[fn_list[i]]])
            return true;
    return false;
}

/* ---- the virtual finger (tools/sim_test.py): scripted depths replace the sensors, the reports go to the console as
 * R lines instead of the computer, nothing is typed; the typing statistics and analog outputs stay quiet. `sim host`
 * (tools/air_test.py) sends them to the computer as well: the way from a key to the computer over each channel ---- */
bool keyboard_sim, keyboard_sim_host;
static uint16_t sim_from[AKEYS], sim_to[AKEYS];
static uint32_t sim_t0[AKEYS], sim_ms[AKEYS], sim_seen;

COLD void keyboard_sim_on(bool on)
{
    memset(sim_from, 0, sizeof sim_from);
    memset(sim_to, 0, sizeof sim_to);
    memset(sim_ms, 0, sizeof sim_ms);
    sim_seen = fw_millis();
    keyboard_sim = on;
}

COLD void keyboard_sim_key(int k, uint32_t um, uint32_t ms) /* move to um over ms (0 = at once) */
{
    uint32_t now = fw_millis();
    sim_seen = now;
    if (k < 0 || k >= AKEYS)
        return;
    sim_from[k] = (uint16_t)akey_v_um[k];
    sim_to[k] = (uint16_t)(um > AKEY_TRAVEL_UM ? AKEY_TRAVEL_UM : um);
    sim_t0[k] = now;
    sim_ms[k] = ms;
}

COLD static void sim_apply(void)
{
    uint32_t now = fw_millis();
    if (now - sim_seen > 30000u) { /* the test died: give the keyboard back */
        keyboard_sim = false;
        return;
    }
    for (int k = 0; k < AKEYS; k++) {
        uint32_t t = now - sim_t0[k], um = sim_to[k];
        int32_t speed = 0; /* um/ms while the finger moves: how hard (the "force" lighting) */
        if (sim_ms[k] && t < sim_ms[k]) {
            um = (uint32_t)((int32_t)sim_from[k] + ((int32_t)sim_to[k] - (int32_t)sim_from[k]) * (int32_t)t / (int32_t)sim_ms[k]);
            speed = ((int32_t)sim_to[k] - (int32_t)sim_from[k]) / (int32_t)sim_ms[k];
        }
        akey_v_um[k] = um;
        akey_v_speed[k] = speed;
        akey_v_delta[k] = um ? 600 : 0;
    }
}

COLD static bool sim_send(uint8_t mod, const uint8_t keys[6])
{
    static bool caps_key;
    bool caps = memchr(keys, 0x39, 6) != 0; /* the computer of the test answers Caps Lock */
    if (caps && !caps_key && !keyboard_sim_host)
        text_caps = !text_caps;
    caps_key = caps;
    cdc_fmt("R %u %02X", fw_millis(), mod);
    for (int i = 0; i < 6; i++) {
        cdc_fmt(" %02X", keys[i]);
    }
    cdc_fmt("\r\n");
    return true;
}

static bool sink_ready(void)
{
    if (keyboard_sim && !keyboard_sim_host)
        return true;
    return sink ? true : (tud_mounted() && tud_hid_n_ready(0));
}

static bool sink_send(uint8_t mod, const uint8_t keys[6])
{
    if (keyboard_sim && !keyboard_sim_host)
        return sim_send(mod, keys);
    if (!(sink ? sink(mod, keys) : tud_hid_n_keyboard_report(0, 0, mod, keys)))
        return false;
    if (keyboard_sim)
        sim_send(mod, keys); /* the R line: when it left */
    return true;
}

static uint8_t fn_code(int k, uint8_t code) /* what the key sends with Fn held: the user's code, F1..F12, or nothing */
{
    uint8_t f = k >= 0 && !keyboard_safe ? settings.fnmap[k] : 0;
    /* Fn + the number row = F1..F12, by what the keys type (moved keycaps move it) */
    int fi = code >= HID_KEY_1 && code <= HID_KEY_0 ? code - HID_KEY_1 : code == HID_KEY_MINUS ? 10 : code == HID_KEY_EQUAL ? 11 : -1;
    return f ? (f >= MACRO_FN ? 0 : f) : fi >= 0 ? (uint8_t)(HID_KEY_F1 + fi) : 0;
}

static uint8_t held_mods(void) /* the modifiers held now, as codes: at a press only */
{
    uint8_t m = 0;
    for (int k = 0; k < AKEYS; k++) {
        uint8_t code = keymap_code(k);
        if (code >= 0xE0 && code <= 0xE7 && keyboard_sent(k) && !((code == 0xE3 || code == 0xE7) && (settings.locks & LOCK_WIN)))
            m |= (uint8_t)(1u << (code - 0xE0));
    }
    return m;
}

static int held_count; /* keys held now (any role) */
static bool deep[AKEYS]; /* DKS: the key is past its second point (settings.dks) */

static void send_keys(void)
{
    static uint8_t last_mod, last_keys[6];
    if (!held_count && !last_mod && !last_keys[0] && macro_pos < 0 && !adv_live && !macro_live && !text_live)
        return; /* nothing held, nothing to take back: most scans */
    if (!sink_ready() || text_wait())
        return;
    uint8_t mod = 0, keys[6] = {0};
    if (macro_pos >= 0) {
        if ((macro_pos & 1) == 0) {
            mod = hello[macro_pos / 2].mod;
            keys[0] = hello[macro_pos / 2].key;
        }
        if (!sink_send(mod, keys))
            return; /* paced or busy: same step next time */
        if (++macro_pos >= (int)(2 * (sizeof(hello) / sizeof(hello[0]))))
            macro_pos = -1;
        last_mod = mod;
        memcpy(last_keys, keys, 6);
        return;
    }
    bool fn = fn_held();
    /* SOCD in the game mode: of A+D (W+S, Left+Right, Up+Down) held together only the last pressed goes out (snap
     * tap), or neither (neutral); releasing it brings the other back */
    static bool drop[SENSOR_GROUPS][SENSOR_CHANNELS]; /* kept: keyboard_sent() reports it to the testers */
    memset(drop, 0, sizeof drop);
    last_drop = drop;
    if (game_on() && !(settings.game & GAME_SOCD_OFF) && !keyboard_safe) {
        const int8_t (*pr)[2];
        int np = game_socd_pairs(&pr);
        for (int i = 0; i < np; i++) {
            int a = pr[i][0], b = pr[i][1];
            if (a < 0 || b < 0)
                continue;
            int ga = akey_tab_g[a], ca = akey_tab_c[a], gb = akey_tab_g[b], cb = akey_tab_c[b];
            if (!held[ga][ca] || !held[gb][cb] || consumed[ga][ca] || consumed[gb][cb])
                continue;
            if (settings.game & GAME_SOCD_NEUTRAL) {
                drop[ga][ca] = drop[gb][cb] = true;
            } else if (settings.game & GAME_SOCD_DEEP) {
                if (akey_v_um[a] >= akey_v_um[b]) /* the deeper one wins */
                    drop[gb][cb] = true;
                else
                    drop[ga][ca] = true;
            } else if ((int32_t)(down_t[ga][ca] - down_t[gb][cb]) > 0) {
                drop[gb][cb] = true; /* a is the later one */
            } else {
                drop[ga][ca] = true;
            }
        }
    }
    int n = 0;
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++) {
            if (!held[g][c] || consumed[g][c] || is_fn(g, c) || drop[g][c])
                continue;
            int k = akey_from_slot(g, c);
            if (k >= 0 && ((settings.adv[k].type != ADV_NONE && !keyboard_safe) || staged[k]))
                continue; /* an advanced key sends what adv.c says, a letter what text.c says */
            uint8_t code = keymap_code(k);
            if (k >= 0 && !keyboard_safe && settings.act[fn][k])
                continue; /* nothing, or a built-in function (main.c runs it): no code */
            if (fn) {
                code = fn_code(k, code);
            }
            if (!fn && k >= 0 && deep[k] && !keyboard_safe) { /* DKS: past the second point */
                uint8_t dc = settings.dks[k].code;
                if (dc >= 0xE0 && dc <= 0xE7)
                    mod |= (uint8_t)(1u << (dc - 0xE0)); /* a modifier comes on top: deeper = Shift + the key */
                else
                    code = dc;                           /* another key instead */
            }
            if ((code == 0xE3 || code == 0xE7) && (settings.locks & LOCK_WIN) && !keyboard_safe)
                continue; /* Win lock (Fn+LGui, as the stock): the Windows keys do nothing */
            if (code >= 0xE0 && code <= 0xE7)
                mod |= (uint8_t)(1u << (code - 0xE0));
            else if (code && n < 6)
                keys[n++] = code;
        }
    if (adv_live)
        n = adv_codes(&mod, keys, n, 6); /* Mod-Tap, Toggle, DKS and their taps */
    if (macro_live)
        n = macro_codes(&mod, keys, n, 6);
    if (text_live)
        n = text_codes(&mod, keys, n, 6);
    if (macro_rec == REC_ON)
        macro_rec_report(mod, keys); /* Fn+Q: what the computer gets, with its timing */
    if (mod == last_mod && !memcmp(keys, last_keys, 6)) {
        adv_sent(); /* nothing new to send: a pending tap moves on as if sent */
        if (text_live)
            text_sent();
        return;
    }
    if (sink_send(mod, keys)) {
        last_mod = mod;
        memcpy(last_keys, keys, 6);
        lat_queued(DWT_NOW, !sink);
        adv_sent();
        if (text_live)
            text_sent();
    }
}

/* TinyUSB: the host took a report (the IN transfer completed): the end of the latency chain */
void tud_hid_report_complete_cb(uint8_t instance, uint8_t const *report, uint16_t len)
{
    (void)report;
    (void)len;
    if (instance == 0)
        lat_sent(DWT_NOW);
}

void keyboard_set_sink(keyboard_sink s)
{
    sink = s;
}

COLD static void log_key(int g, int c, bool down)
{
    if (!keyboard_log)
        return;
    cdc_fmt("%s%s\r\n", down ? "DOWN " : "UP   ", keyname_fun68(g, c));
}

/* k-th smallest by quickselect, O(n): the insertion sort it replaces cost ~30 us per scan on average */
static int32_t select_kth(int32_t *v, int n, int k)
{
    int lo = 0, hi = n - 1;
    while (lo < hi) {
        int32_t pivot = v[(lo + hi) >> 1];
        int i = lo, j = hi;
        while (i <= j) {
            while (v[i] < pivot)
                i++;
            while (v[j] > pivot)
                j--;
            if (i <= j) {
                int32_t t = v[i];
                v[i] = v[j];
                v[j] = t;
                i++;
                j--;
            }
        }
        if (k <= j)
            hi = j;
        else if (k >= i)
            lo = i;
        else
            break;
    }
    return v[k];
}

int32_t keyboard_median(int32_t *v, int n)
{
    return n ? select_kth(v, n, n / 2) : 4096;
}

/* A change of supply moves every sensor at once (LED supply on: -11%; battery -> USB power: phantom Fn+R hold,
 * pairing started by itself), a key press moves one. So the rest level is scaled by the median ratio
 * reading/rest over all keys before thresholding: up to half the keys can be held without fooling it. */
static void common_mode(bool groups)
{
    static int32_t all[SENSOR_GROUPS * SENSOR_CHANNELS];
    int32_t grp[SENSOR_CHANNELS];
    int n = 0;
    for (int g = 0; g < SENSOR_GROUPS; g++) {
        int k = 0;
        for (int c = 0; c < SENSOR_CHANNELS; c++) {
            if (!is_key(g, c) || rest[g][c] <= 0)
                continue;
            int32_t r = ((int32_t)frame[g][c] << 12) / rest[g][c];
            all[n++] = r;
            grp[k++] = r;
        }
        if (groups) /* per-group medians: only for the supply-step check and the console */
            group_q12[g] = keyboard_median(grp, k);
    }
    scale_q12 = keyboard_median(all, n);
}

int32_t keyboard_rest(int group, int pos)
{
    return group >= 0 && group < SENSOR_GROUPS && pos >= 0 && pos < SENSOR_CHANNELS ? rest[group][pos] : 0;
}

uint16_t keyboard_raw(int group, int pos)
{
    return group >= 0 && group < SENSOR_GROUPS && pos >= 0 && pos < SENSOR_CHANNELS ? frame[group][pos] : 0;
}

int32_t keyboard_scale_q12(void)
{
    return scale_q12;
}

int32_t keyboard_group_scale_q12(int group)
{
    return group >= 0 && group < SENSOR_GROUPS ? group_q12[group] : 0;
}


COLD void keyboard_print_taps(void)
{
    cdc_fmt("taps %u", taps_n);
    if (taps_n) {
        cdc_fmt(", shortest hold %.1u ms, fastest travel rest->press %.1u ms, shortest gap between taps %u ms\r\n"
                "hold <10 ms %u, <20 %u, <30 %u, <50 %u, <100 %u, <200 %u, >=200 %u", hold_min_us / 100u, in_min_us / 100u,
                gap_min_us == 0xFFFFFFFFu ? 0 : gap_min_us / 1000u, hold_hist[0],
                hold_hist[1], hold_hist[2], hold_hist[3], hold_hist[4], hold_hist[5], hold_hist[6]);
    }
    cdc_fmt("\r\n");
}

COLD void keyboard_reset_taps(void)
{
    taps_n = 0;
    hold_min_us = in_min_us = gap_min_us = 0xFFFFFFFFu;
    last_up_t = 0;
    memset(hold_hist, 0, sizeof hold_hist);
}

COLD void keyboard_print_state(void)
{
    cdc_fmt("sensor scale x%u/1000, groups", (uint32_t)scale_q12 * 1000u / 4096u);
    for (int g = 0; g < SENSOR_GROUPS; g++) {
        cdc_fmt(" %u", (uint32_t)group_q12[g] * 1000u / 4096u);
    }
    cdc_fmt(", rest noise %u, scans dropped as supply steps %u", noise, skipped_scans);
    static const char *const part[] = {"scan", "supply+median", "analog", "decide", "report"};
    cdc_fmt("\r\nmean cycles per scan in the last second:");
    uint32_t total = 0;
    for (int i = 0; i < 5; i++) {
        cdc_fmt(" %s %u", part[i], prof[i]);
        total += prof[i];
    }
    cdc_fmt(" = %u us of %u us per scan\r\nheld:", total / fw_cpu_mhz, prof_n_last ? 1000000u / prof_n_last : 0);
    int n = 0;
    for (int g = 0; g < SENSOR_GROUPS; g++)
        for (int c = 0; c < SENSOR_CHANNELS; c++)
            if (is_key(g, c) && held[g][c]) {
                cdc_fmt(" %s", keyname_fun68(g, c));
                n++;
            }
    cdc_puts(n ? "\r\n" : " none\r\n");
}

/* `taps on`: a press measured, not typed */
COLD static void tap_measured(int g, int c)
{
    uint32_t now = DWT_NOW, hold = (now - down_t[g][c]) / 216u;
    uint32_t in = move_t[g][c] ? (down_t[g][c] - move_t[g][c]) / 216u : 0;
    uint32_t gap = last_up_t ? (down_t[g][c] - last_up_t) / 216u : 0xFFFFFFFFu;
    last_up_t = now;
    taps_n++;
    if (hold < hold_min_us)
        hold_min_us = hold;
    if (in && in < in_min_us)
        in_min_us = in;
    if (gap < gap_min_us && gap > 0)
        gap_min_us = gap;
    uint32_t ms = hold / 1000u;
    hold_hist[ms < 10 ? 0 : ms < 20 ? 1 : ms < 30 ? 2 : ms < 50 ? 3 : ms < 100 ? 4 : ms < 200 ? 5 : 6]++;
    cdc_fmt("tap %s: travel %.1u ms, hold %.1u ms\r\n", keyname_fun68(g, c), in / 100u, hold / 100u);
}

void keyboard_task(void)
{
    uint32_t p0 = DWT_NOW;
    if (init_rc)
        return;
    if (sensors_background_on()) {
        if (!sensors_take(frame))
            return; /* no new frame yet: the loop does USB and radio meanwhile */
    } else if (sensors_scan(frame) != 0) {
        return;
    }
    uint32_t p1 = DWT_NOW;
    keyboard_scans++;
    /* The median costs ~30 us of sorting, so normally once per 1 ms tick. But a supply step can land between two ticks,
     * or in the middle of a scan: the cable went in during sleep and 1, 2, 3, 4 were typed by themselves (the first
     * group was read before the step, the others after; the median followed the majority). So every scan also sums
     * all readings (cheap): a jump of more than 2 % retakes the median now; more than 4 %, or groups disagreeing by
     * more than 3 %, means this scan mixes two supplies: no presses or releases from it, the next scan decides. */
    static uint32_t cm_ms = 0xFFFFFFFFu, cm_n;
    int32_t sum = 0; /* 68 x 4095 < 2^19; (sum - ref) * 4096 < 2^31 */
    for (int k = 0; k < AKEYS; k++)
        sum += frame[akey_tab_g[k]][akey_tab_c[k]];
    int32_t dev = ref_sum ? (int32_t)((sum - (int32_t)ref_sum) * 4096 / (int32_t)ref_sum) : 0;
    bool untrusted = false;
    bool jump = iabs(dev) > 82; /* 82/4096 = 2 % */
    if (jump || fw_millis() != cm_ms) {
        cm_ms = fw_millis();
        common_mode(jump || (++cm_n & 63u) == 0); /* group medians on a jump and every 64 ms for `keys` */
        if (!jump) {
            analog_track_rest(rest, frame, scale_q12);
            analog_retake_rest(rest, frame, scale_q12);
        }
        ref_sum = sum;
        int32_t lo = group_q12[0], hi = group_q12[0];
        for (int g = 1; g < SENSOR_GROUPS; g++) {
            if (group_q12[g] < lo)
                lo = group_q12[g];
            if (group_q12[g] > hi)
                hi = group_q12[g];
        }
        untrusted = jump && (iabs(dev) > 164 || hi - lo > 123); /* 4 %, 3 % */
    }
    if (untrusted) {
        skipped_scans++;
        send_keys(); /* held keys stay held */
        return;
    }
    uint32_t p2 = DWT_NOW;
    analog_update(frame, rest, scale_q12, DWT_NOW);
    if (keyboard_sim)
        sim_apply();
    uint32_t p3 = DWT_NOW;
    bool fn = fn_held();
    bool air = radio_mode() != RADIO_MODE_USB; /* gamepad and MIDI exist on USB only: over the air those keys type */
    int32_t worst = 0;
    uint32_t now_cyc = DWT_NOW; /* one read per scan: the register sits on the PPB, ~10 cycles a read */
    /* Pass 1, one tight loop over the 68 keys: which need the full decision (held, moved 0.2 mm, rapid trigger or a
     * mode of their own), and the worst resting delta. Kept apart from the decision on purpose: merged into one loop,
     * the compiler laid the "nothing to do" path 0x448 bytes away from the loop body, and with flash at 6 wait states
     * every taken branch to a far line costs a fetch: ~37 cycles more per key, 13.7k -> 11.1k scans/s (31.12). */
    uint8_t todo[AKEYS];
    int ntodo = 0;
    for (int k = 0; k < AKEYS; k++) {
        int g = akey_tab_g[k], c = akey_tab_c[k];
        /* a released key above 0.2 mm that has not started moving: nothing can happen to it, rapid trigger keys too
         * (their first press is 1.0 mm; the top they track only matters below it); a key with its own actuation point
         * shallower than 0.3 mm is always looked at */
        if (held[g][c] | (akey_v_um[k] >= 200u) | (move_t[g][c] != 0) |
            (settings.keycfg[k].act != 0 && settings.keycfg[k].act < 15u)) {
            todo[ntodo++] = (uint8_t)k;
        } else {
            int32_t d = iabs(akey_v_delta[k]);
            worst = d > worst ? d : worst;
        }
    }
    /* pass 2: the full decision, usually for none or a few keys */
    for (int t = 0; t < ntodo; t++) {
            int k = todo[t];
            int g = akey_tab_g[k], c = akey_tab_c[k];
            int32_t d = akey_v_delta[k]; /* + = pressed, supply shift removed */
            if (!held[g][c]) { /* when did it start to move: for the travel time rest -> press threshold */
                if (iabs(d) > MOVE_DELTA && !move_t[g][c])
                    move_t[g][c] = now_cyc | 1u;
                else if (iabs(d) < MOVE_DELTA / 2)
                    move_t[g][c] = 0;
            }
            game_track(k, akey_v_um[k], now_cyc); /* extremes since the last press / release (game.c) */
            if (settings.dks[k].depth) { /* DKS second point, 0.3 mm of hysteresis */
                uint32_t dd = settings.dks[k].depth * KEY_UNIT_UM;
                deep[k] = held[g][c] && (deep[k] ? akey_v_um[k] + 300u >= dd : akey_v_um[k] >= dd);
            } else {
                deep[k] = false;
            }
            if (adv_count && settings.adv[k].type != ADV_NONE)
                adv_key(k, fw_millis()); /* moved (on this path): DKS points */
            /* pressed or not: depth in micrometres against this key's actuation point / rapid trigger (actuation.c) */
            bool want = actuation_decide(k, held[g][c]);
            const struct key_cfg *kc = actuation_cfg(k);
            bool not_hid = kc->role != KEY_ROLE_HID && !keyboard_safe && !(air && (kc->role == KEY_ROLE_AXIS || kc->role == KEY_ROLE_MIDI)),
                 rapid = kc->mode >= KEY_MODE_RAPID;
            if (!held[g][c] && want) {
                held[g][c] = true;
                held_count++;
                down_t[g][c] = now_cyc;
                if (keyboard_timing || not_hid)
                    consumed[g][c] = true; /* measured / analog role: not typed */
                else
                    log_key(g, c, true);
                if (not_hid) {
                    aout_key(k, true); /* MIDI note on; gamepad axes and off: nothing per press */
                } else if (fn && settings.fnmap[k] >= MACRO_FN && !settings.act[1][k] && !keyboard_safe) { /* a macro on the Fn layer */
                    consumed[g][c] = true;
                    macro_press(settings.fnmap[k] - MACRO_FN, MACRO_ONCE, true);
                } else if (hook && hook(g, c, true, fn)) {
                    consumed[g][c] = true;
                }
                if (!not_hid && !consumed[g][c] && settings.adv[k].type != ADV_NONE && !keyboard_safe) {
                    consumed[g][c] = true; /* its own code never goes out: adv.c sends for it */
                    adv_press(k, true, fw_millis());
                } else if (!consumed[g][c]) {
                    adv_other_press(); /* a Mod-Tap still deciding becomes its hold key */
                }
                game_on_press(k, akey_v_um[k], now_cyc, rapid);
                if (!consumed[g][c]) {
                    lat_press(sensors_sample_time(g), now_cyc);
                    typing_key(k, keymap_code(k), true, fn);
                    if (settings.cheats) { /* plain keys go through text.c, the rest only tells it the cursor moved */
                        if (settings.adv[k].type == ADV_NONE && !settings.dks[k].depth && !is_fn(g, c))
                            staged[k] = text_press(k, fn ? fn_code(k, keymap_code(k)) : keymap_code(k), held_mods());
                        else if (!is_fn(g, c))
                            text_other();
                    }
                }
            } else if (held[g][c] && !want) {
                held[g][c] = false;
                held_count--;
                consumed[g][c] = false;
                if (staged[k])
                    text_release(k);
                staged[k] = false;
                typing_on_release(k, game_on_release(k, akey_v_um[k], now_cyc, rapid), game_press_point(k));
                typing_key(k, keymap_code(k), false, fn);
                if (settings.adv[k].type != ADV_NONE && !keyboard_safe)
                    adv_press(k, false, fw_millis());
                if (not_hid)
                    aout_key(k, false);
                if (keyboard_timing) {
                    tap_measured(g, c);
                } else {
                    log_key(g, c, false);
                }
                move_t[g][c] = 0;
                if (hook)
                    hook(g, c, false, fn);
            }
            if (!held[g][c] && iabs(d) > worst)
                worst = iabs(d);
        }
    noise = worst;
    aout_scan();
    if (adv_live)
        adv_scan(fw_millis()); /* the advanced keys not at rest: DKS points, Mod-Tap timers */
    uint32_t p4 = DWT_NOW;
    send_keys();
    uint32_t p5 = DWT_NOW;
    uint32_t d[5] = {p1 - p0, p2 - p1, p3 - p2, p4 - p3, p5 - p4};
    for (int i = 0; i < 5; i++)
        prof_sum[i] += d[i];
    prof_n++;
    if (fw_millis() - prof_at >= 1000u) { /* mean of the last second */
        prof_at = fw_millis();
        for (int i = 0; i < 5; i++) {
            prof[i] = prof_n ? prof_sum[i] / prof_n : 0;
            prof_sum[i] = 0;
        }
        prof_n_last = prof_n;
        prof_n = 0;
    }
}
