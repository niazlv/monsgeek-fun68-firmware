/* 08 — wireless: Bluetooth and the 2.4 GHz dongle through the PAN1080, same keys as the stock.
 *
 *   Fn + E / R / T   Bluetooth channel 1 / 2 / 3        hold 3 s: pairing ("FUN68 BT1/2/3")
 *   Fn + Y           2.4 GHz dongle                     hold 3 s: pairing with the dongle
 *   Fn + U           USB (keys go over the cable again; only with the cable in, as on the stock)
 *   typing, Fn+1..= (F1..F12), Fn+H ("Hello, world"), Esc at plug-in: as in 06
 *
 * LEDs: the key of the current channel (Bluetooth blue, 2.4 GHz green, USB white) is steady when the host is
 * connected, blinks slowly (1 Hz) while the radio looks for its host, fast (4 Hz) while pairing;
 * Caps Lock lights when the host over the radio reports Caps Lock on.
 * The USB cable can stay in: the serial console keeps working and logs every radio frame and reply.
 * Check: python3 -I tools/serial_term.py --seconds 0
 *
 * Console commands (type in serial_term, or tools/fun68_name.py does it for you):
 *   name                 list the Bluetooth names
 *   name 2 My keyboard   name for Bluetooth 2 (UTF-8, up to 20 bytes), kept in flash at 0x0803F000
 *   name 2 default       back to "FUN68 BT2"
 *   pair 2               pairing on Bluetooth 2, same as holding Fn+R for 3 s
 *   mode usb|1|2|3|dongle
 *   cable                PC13 (cable), PC14 (charger), USB state
 *   events               what switched the mode since power-up (with the sensor common-mode scale)
 *   keys                 sensor scale (all keys and per group), rest noise, keys held now
 *   power [perf|eco|sleep|halt|auto]   profile (see below); without an argument: profile, scans/s
 *   battery              battery slot reading, percent (stock formula), charger pin
 *   rate                 USB keyboard reports per second the host takes (1 s of empty reports)
 *   sleepafter N         idle seconds on battery before sleep, kept in flash (0 = never, 300 = default)
 *   leds on|off|white|force  LED supply / whole keyboard white / white and on in every profile (power bench)
 *   sleepclk 8|216       core clock in sleep (default 8 MHz HICK, PLL and crystal off)
 *   ecoclk 8|216         core clock in economy when the LEDs are off (bench, default 216)
 *   bright N             LED brightness 0..255
 *   ecohz 1000|500|250|125|auto  scan rate of the economy profile (auto: 500 Hz Bluetooth, 1 kHz dongle)
 *   taps on|off, taps    tap timing: travel rest->press and hold of every press (not typed), summary
 *   detach N P           bench: off the USB bus for N s in profile P (perf|eco|sleep|halt), still on cable power
 *   key NAME|all [...]   analog key: act 1.2 | rt 0.2 0.3 | first 0.8 | normal | hid | off | axis lx- | midi 60 |
 *                        mouse up|down|left|right|lclick|rclick|wheelup|wheeldown | dks 3.0 LShift | dks off | default
 *   depth [NAME [s]]     depth of pressed keys, or one key every 10 ms (t, um, um/ms) for plotting
 *   cal [learn on|off]   calibration summary (stock factory page / learned / default)
 *   demo [NAME]          backlight demo: off | depth | magnet [per mille] | scales | snake (Fn+D/M/W/S too)
 *   predict [type TEXT]  next-key guess and layout guess; `type` feeds text as if typed (test)
 *   game [on|off|socd ..] game mode (Fn+G): rapid trigger + SOCD on the game keys; release / re-press measurements
 *   game first|rt|dz MM  game mode thresholds: first press, rapid trigger step, bottom dead zone
 *   latency              sensor sample -> decision -> report queued -> host took it, medians of the last presses
 *   stats [reset|json|save] typing (kept in flash): presses, bottom-outs, errors, speed, distance, spring work; heat map: Fn+K (x2: errors)
 *   stream on|off        one JSON line per key release for the app: K {"k":..,"c":..,"p":..,"a":..,"h":..,"t":..}
 *   light [only] K R G B the app paints keys (demo host); light clear | off
 *   cfg json             all key settings for the app
 *   live A[,D..] [HZ]|off the depth of up to 4 keys for the app: L <name> <um> <held> <sent>
 *   profile [json|1..4|name N T|copy A B|reset N]  four profiles (Fn+Z/X/C/V); remap|fnmap NAME KEY|default
 *   adv NAME off|mt T H [MS]|toggle [K]|dks D1 D2 K:MASK..; adv json   advanced keys (docs/15-advanced-keys.md)
 *   cal start|stop|json|apply|clear   calibration wizard; Fn+Tab: tune a key's actuation on the keyboard itself
 *   scope NAME|sum R S   raw sensor values at R Hz for S s (S lines); hum: 50/100 Hz amplitude of every sensor (JSON)
 *   Fn+B battery on the number row, Fn+N light-touch training (green = typed without the bottom, red = bottom)
 *   field                the 68 Hall sensors as a magnetometer: per mille vs rest, a 5 x 15 grid
 *   weigh [s]            scales: grams on the keycaps (spring preload + k x depth), every 250 ms for s seconds
 *   weigh cal G|reset    add the known weight G now on the keys to the fit of the spring preload (saved), or reset
 *   weigh preload P      set the effective preload in grams (32.75 from six placements of 264 g, CHANGELOG 32)
 *   stockcal             the stock's factory calibration pages and our rest levels
 *   jiggle N GAP         link test: +-1 px mouse moves over the radio every GAP us for N s (count them on the host)
 *
 * Power profiles (auto by default): cable in -> performance, on battery -> economy, on battery and no key for
 * `sleepafter` (300 s) -> sleep, any key -> economy again (that key still counts).
 *   performance  sensors scanned back to back (~11k scans/s measured), USB reports every 125 us (8 kHz)
 *   economy      500 Hz on Bluetooth, 1 kHz with the dongle; sensor groups unpowered and the core in WFI between scans
 *   sleep        LED supply off (PB13), one scan per 20 ms, WFI, core on HICK 8 MHz (PLL, crystal off)
 *   halt         bench only: no scanning, LEDs off, WFI; back to auto after 3 min
 *   spin         bench only: no scanning, LEDs off, the core busy (no WFI): what the CPU alone costs
 * The name goes to the radio only when pairing starts: after a rename, pair that channel again.
 *
 * Cable and radio, like the stock FUN_08016670 at power-up plus switching on the fly:
 *   power-up with the cable in -> USB; on battery -> the last wireless channel (kept in flash, BT1 if none)
 *   plugged into a computer (it configures us) -> USB;  cable out while on USB -> the last wireless channel
 *   cable in but no computer within 3 s (a charger) -> the last wireless channel
 *   Fn+E/R/T/Y with the cable in -> radio until the next plug-in (charging while typing over Bluetooth)
 */
#include <stdbool.h>
#include <string.h>
#include "cdc_io.h"
#include "clock.h"
#include "fw.h"
#include "gpio.h"
#include "guard.h"
#include "light.h"
#include "macro.h"
#include "actions.h"
#include "usb_desc.h"
#include "words.h"
#include "regs.h"
#include "keyboard.h"
#include "keymap_fun68.h"
#include "actuation.h"
#include "analog.h"
#include "aout.h"
#include "demos.h"
#include "predict.h"
#include "text.h"
#include "game.h"
#include "typing.h"
#include "leds.h"
#include "radio.h"
#include "aircon.h"
#include "adv.h"
#include "profiles.h"
#include "rycompat.h"
#include "sensors.h"
#include "settings.h"
#include "tusb.h"

#define HID_KEY_E 0x08
#define HID_KEY_R 0x15
#define HID_KEY_T 0x17
#define HID_KEY_Y 0x1C
#define HID_KEY_U 0x18
#define PAIR_HOLD_MS  3000u
#define PAIR_BLINK_MS 30000u

#define CABLE_PIN     (1u << 13) /* PC13, pull-up: 0 = USB power present (stock FUN_08016670 / FUN_08016700) */
#define CHARGE_PIN    (1u << 14) /* PC14, pull-up: charger status, stock lights PB7 from it */
#define CABLE_DEBOUNCE_MS 50u
#define HOST_WAIT_MS  3000u

static int held_g = -1, held_c = -1;
static uint8_t held_mode;
static uint32_t held_at, pair_at;
static bool held_paired, pairing, pair_unlinked;

static const char *mode_name(uint8_t m)
{
    switch (m) {
    case RADIO_MODE_BT1: return "Bluetooth 1";
    case RADIO_MODE_BT2: return "Bluetooth 2";
    case RADIO_MODE_BT3: return "Bluetooth 3";
    case RADIO_MODE_24G: return "2.4 GHz dongle";
    default: return "USB";
    }
}

/* ---- what switched the mode: kept in RAM while the battery holds, printed when the terminal comes back ---- */
struct mode_event {
    uint32_t ms;
    const char *what;
    const char *to;
    int32_t scale; /* sensor common-mode ratio x1000 at that moment */
};
static struct mode_event events[16];
static uint32_t n_events;
static void event_to(const char *what, const char *to);

static void event(const char *what, uint8_t mode)
{
    event_to(what, mode_name(mode));
}

static const char *mode_name(uint8_t m);

static void event_to(const char *what, const char *to)
{
    events[n_events++ % 16] = (struct mode_event){fw_millis(), what, to, keyboard_scale_q12() * 1000 / 4096};
}

static void print_events(void)
{
    uint32_t first = n_events > 16 ? n_events - 16 : 0;
    cdc_fmt("events since power-up:\r\n");
    for (uint32_t i = first; i < n_events; i++) {
        const struct mode_event *e = &events[i % 16];
        cdc_fmt("  %.1u s  %s -> %s, sensors x%u/1000\r\n", e->ms / 100u, e->what, e->to,
                (uint32_t)e->scale);
    }
}

static bool cable_raw(void)
{
    return !(gpio_read(GPIOC) & CABLE_PIN);
}

/* on battery the mode key lights only while it has something to say: 5 s after a channel or link change, while the
 * radio looks for its host or pairs, and when Fn is pressed. Dark LEDs let economy run at 8 MHz (27 vs 40 mA) */
static uint32_t indicator_until;
static uint32_t gauge_until; /* Fn+B: battery gauge on the number row until then */
static uint32_t profile_flash_until; /* Fn+Z/X/C/V: the profile number on the number row until then */
/* Fn+Tab: tune without the computer (like Razer's on-board actuation): press a key to pick it, Up/Down move its
 * actuation point by 0.1 mm, Left/Right by 0.02 mm; the number row shows the point (blue) and the key's depth (green);
 * Esc or Fn+Tab saves and leaves; nothing types meanwhile */
static bool fn_used;             /* a key was pressed with this Fn: no Fn map until Fn is let go (the effect shows) */
static uint32_t meter_until;     /* brightness / speed just changed: their step on 1..5 */
static bool meter_speed;

static uint8_t ui_bright = 96; /* our own screens (demos, gauges, tuning); the effects bring their own brightness */
static bool fn_down;
static uint32_t fn_since, ind_until; /* Fn held since; the mode key shows until (2 s after connecting, as the stock) */
static bool gauge_hold;              /* Fn+Space held: the battery on the number row (stock) */
static uint8_t bat_pct;

static bool tune_on, tune_dirty;
static int tune_k = -1;
static uint32_t tune_seen;

static void tune_adjust(int k, int32_t d_um)
{
    struct key_cfg *c = &settings.keycfg[k];
    bool rapid = c->mode >= KEY_MODE_RAPID;
    int32_t um = (int32_t)((c->act ? c->act * KEY_UNIT_UM : rapid ? RT_FIRST_UM : ACT_DEFAULT * KEY_UNIT_UM)) + d_um;
    int32_t lo = rapid ? 300 : 100;
    um = um < lo ? lo : um > 3400 ? 3400 : um;
    c->act = (uint8_t)((um + (int32_t)KEY_UNIT_UM / 2) / (int32_t)KEY_UNIT_UM);
    game_refresh(); /* a key with its own point leaves the game set */
    tune_dirty = true;
}

static void tune_leave(void)
{
    tune_on = false;
    tune_k = -1;
    if (tune_dirty)
        settings_save();
    tune_dirty = false;
}

static void indicator_poke(void)
{
    indicator_until = fw_millis() + 5000u;
}

static void set_mode(uint8_t m, bool manual)
{
    indicator_poke();
    if (m != radio_mode() || m != RADIO_MODE_USB)
        radio_set_mode(m);
    keyboard_set_sink(m == RADIO_MODE_USB ? 0 : radio_send_keyboard);
    pairing = pair_unlinked = false;
    if (m == RADIO_MODE_USB) /* the stock: USB lights its key 2 s; a radio channel blinks until it connects */
        ind_until = fw_millis() + 2000u;
    if (manual && m != RADIO_MODE_USB && settings_save_radio_mode(m))
        cdc_fmt("could not save the channel to flash\r\n");
    cdc_fmt("mode: %s\r\n", mode_name(m));
}

static bool cable;          /* debounced PC13 */
static uint32_t settle_at;  /* note the sensor scale once the supply has settled after a cable change */
static bool host_wait;      /* cable in, waiting for a computer to configure us */
static uint32_t host_wait_from;
static volatile bool host_configured;
static uint32_t safe_flash_until; /* safe mode: the keyboard flashes orange 3 times */
static uint32_t frow_shown_until; /* Fn+Esc: the number row shows which row it is for 1.5 s */
static uint32_t hint_shown_until; /* Fn+P: P blue = the hint on, grey = off, for 1.5 s */
static uint32_t mac_hold_at, mac_shown_until; /* Fn+O: when it went down; the new mode shown on O for 2 s */
static uint32_t remount_at; /* usb_parts_task connected again on purpose: that mount is no reason to leave the radio */

void tud_mount_cb(void)
{
    host_configured = true;
}

static void cable_task(uint32_t now)
{
    static uint32_t raw_since;
    static bool raw_last;
    bool raw = cable_raw();
    if (raw != raw_last) {
        raw_last = raw;
        raw_since = now;
    }
    if (settle_at && now >= settle_at) {
        settle_at = 0;
        event(cable ? "  sensors on USB power" : "  sensors on battery", radio_mode());
    }
    if (raw != cable && now - raw_since >= CABLE_DEBOUNCE_MS) {
        cable = raw;
        settle_at = now + 500u;
        if (cable) {
            event("cable in", radio_mode());
            host_wait = true; /* tud_mount_cb decides: a computer -> USB; a charger -> stay on the radio */
            host_wait_from = now;
        } else if (radio_mode() == RADIO_MODE_USB) {
            host_wait = false;
            set_mode(settings.radio_mode, false);
            event("cable out", settings.radio_mode);
        } else {
            host_wait = false;
            event("cable out", radio_mode());
        }
    }
    if (host_configured) {
        host_configured = false;
        host_wait = false;
        if (remount_at && now - remount_at < 5000u) { /* our own reconnect (usb_parts_task): stay where we are */
            remount_at = 0;
        } else {
            if (radio_mode() != RADIO_MODE_USB)
                set_mode(RADIO_MODE_USB, false);
            event("computer connected", RADIO_MODE_USB);
        }
    }
    if (host_wait && now - host_wait_from >= HOST_WAIT_MS) {
        host_wait = false;
        if (radio_mode() == RADIO_MODE_USB && !tud_mounted()) {
            set_mode(settings.radio_mode, false);
            event("cable without a computer", settings.radio_mode);
        }
    }
}

/* ---- power ---- */
enum { PWR_PERF, PWR_ECO, PWR_SLEEP, PWR_HALT, PWR_SPIN };
static const char pwr_names[] = "performance\0economy\0sleep\0halt\0spin\0";
static const char *pwr_name(int p) { return word_at(pwr_names, p); }
static uint8_t pwr = PWR_PERF;
static bool pwr_auto = true;
static uint32_t pwr_since, last_activity, sleep_after_ms = 300000u;
static bool leds_bench_off, leds_bench_white, leds_bench_force; /* force: supply on in every profile (bench) */
static bool sleep_slow_clock = true; /* sleep runs the core from HICK 8 MHz (console `sleepclk 216|8`) */
static bool eco_slow_clock = true;   /* economy on HICK 8 MHz when the LEDs are dark and no host (`ecoclk 8|216`) */
static void set_power(uint8_t p);
static uint32_t eco_period_ms = 1; /* economy: one scan per this many 1 ms ticks (1, 2, 4 -> 1000, 500, 250 Hz) */
static bool eco_forced_hz;       /* set by the console `ecohz`: no automatic rate */
static bool detach_pending;
static bool detaching;  /* bench detach: off the bus, so the slow clock cannot cut the console */
static uint32_t detach_until;
static uint8_t detach_profile;

/* runs the bench "detach" outside the console handler: no USB, the given profile, back after the time */
static void detach_run(void)
{
    detach_pending = false;
    bool was_auto = pwr_auto;
    pwr_auto = false;
    tud_disconnect();
    REG32(0x40040038) &= ~(1u << 16); /* OTGHS GCCFG: PHY power down */
    detaching = true;
    if (pwr == detach_profile)
        pwr = PWR_PERF;               /* make set_power() apply the clock choice even for the same profile */
    set_power(detach_profile);
    event_to("bench: off the bus", pwr_name(detach_profile));
    uint32_t last = 0xFFFFFFFFu;
    while ((int32_t)(fw_millis() - detach_until) < 0) {
        fw_poll();
        radio_task();
        uint32_t now = fw_millis();
        if (pwr == PWR_PERF || now != last) {
            if (pwr != PWR_HALT && pwr != PWR_SPIN && (pwr != PWR_SLEEP || now % 20u == 0) &&
                (pwr != PWR_ECO || now % eco_period_ms == 0))
                keyboard_task();
            if (pwr != PWR_PERF)
                sensors_idle();
            last = now;
        }
        if (pwr != PWR_PERF && pwr != PWR_SPIN)
            __asm volatile("wfi");
    }
    set_power(PWR_PERF);                  /* 216 MHz and PLLU back before USB */
    detaching = false;
    REG32(0x40040038) |= 1u << 16;
    tud_connect();
    event_to("bench: back on the bus", pwr_name(detach_profile));
    pwr_auto = was_auto;
    for (uint32_t t0 = fw_millis(); !tud_mounted();) {
        fw_poll();
        if (fw_millis() - t0 > 10000u)
            guard_reset(); /* did not come back: a reboot brings USB up from scratch */
    }
}
static uint32_t scans_per_s, frames_per_s;

static bool leds_wanted(void)
{
    if (pwr == PWR_SLEEP || pwr == PWR_HALT || pwr == PWR_SPIN || leds_bench_off)
        return false;
    if (demo_get() != DEMO_OFF || tune_on || (int32_t)(fw_millis() - gauge_until) < 0 ||
        (int32_t)(fw_millis() - profile_flash_until) < 0)
        return true; /* a demo or the battery gauge is the backlight: on battery too */
    if (leds_bench_white || fw_cable())
        return true;
    return (int32_t)(fw_millis() - indicator_until) < 0 || (int32_t)(fw_millis() - ind_until) < 0 || pairing ||
           gauge_hold || light_menu_on() || macro_rec || mac_hold_at || (held_g >= 0 && !held_paired) || (int32_t)(frow_shown_until - fw_millis()) > 0 || (int32_t)(hint_shown_until - fw_millis()) > 0 || (int32_t)(safe_flash_until - fw_millis()) > 0 || (int32_t)(mac_shown_until - fw_millis()) > 0 || (radio_mode() != RADIO_MODE_USB && !radio_connected()) ||
           (light_on() && !(bat_pct && bat_pct <= 20u)); /* the effects on battery too, as the stock; off at 20 % */
}

static bool leds_supply(void)
{
    return leds_wanted() || leds_bench_force;
}

static bool clock_slow; /* core on HICK 8 MHz right now */

static bool slow_clock_allowed(void)
{
    return sleep_slow_clock && (!fw_cable() || detaching); /* with a host on the cable USB needs PLLU */
}

static void clock_fast(void)
{
    if (!clock_slow)
        return;
    if (clock_wake_216mhz())
        guard_reset(); /* no PLL: a reboot starts the clocks from scratch */
    fw_set_cpu_mhz(216);
    sensors_set_timer_mhz(216);
    clock_slow = false;
}

static void clock_down(void)
{
    if (clock_slow)
        return;
    if (clock_sleep_hick())
        return; /* stay fast: costs power, breaks nothing */
    fw_set_cpu_mhz(8);
    sensors_set_timer_mhz(8);
    clock_slow = true;
}

static bool leds_now = true; /* leds_init() switched the supply on */

/* clock and LED supply for the current profile; called on a profile change and every 1 ms tick */
static void apply_power(void)
{
    bool leds = leds_supply();
    bool slow = (pwr == PWR_SLEEP && slow_clock_allowed()) ||
                (pwr == PWR_ECO && eco_slow_clock && !leds && (!fw_cable() || detaching));
    if (!slow)
        clock_fast();                /* before the LEDs: their SPI timing needs 216 MHz */
    if (leds != leds_now) {
        leds_power(leds);            /* the sensor common-mode correction absorbs the supply step */
        leds_now = leds;
    }
    if (slow)
        clock_down();                /* PLL, crystal and a 216 MHz core: measured in docs/06-power.md */
    sensors_background(pwr == PWR_PERF && !clock_slow); /* performance: scan in the background, ~18k frames/s */
}

static void set_power(uint8_t p)
{
    if (p == pwr)
        return;
    pwr = p;
    pwr_since = fw_millis();
    apply_power();
    analog_rest_step(); /* the sensors rest between two scans now, or no longer */
    event_to("power", pwr_name(p));
}

static void power_task(uint32_t now)
{
    if ((pwr == PWR_HALT || pwr == PWR_SPIN) && now - pwr_since > 180000u)
        pwr_auto = true; /* a bench left the keyboard without scanning: never for long */
    if (!pwr_auto)
        return;
    uint8_t want = cable ? PWR_PERF : PWR_ECO;
    if (!cable && sleep_after_ms && now - last_activity >= sleep_after_ms && demo_get() == DEMO_OFF)
        want = PWR_SLEEP; /* a demo keeps it awake: the magnetometer is used without pressing keys */
    if (want == PWR_SLEEP && pwr != PWR_SLEEP)
        typing_save_if_dirty(); /* the battery may run out while asleep */
    /* economy rate follows the link (docs/06-power.md): Bluetooth carries ~100 reports/s on a Mac, the shortest
     * measured press is 6.1 ms -> 500 Hz (3x margin, +1 ms mean delay); the dongle may take 4-8k/s -> 1 kHz */
    if (!eco_forced_hz)
        eco_period_ms = radio_mode() == RADIO_MODE_24G ? 1u : 2u;
    set_power(want);
    apply_power();
}

/* ---- battery: the stock reads it from an empty sensor slot (group 5, channel 4 = PA0 with PA8 selected)
 * and maps the 8-sample average 1156..1257..1510 to 0..20..100 % (code @0x08016BEC..0x08016C64) ---- */
#define BAT_GROUP 4
#define BAT_POS   4
static uint16_t bat_raw[8];
static uint32_t bat_n;
static uint32_t battery_avg(void)
{
    uint32_t n = bat_n < 8 ? bat_n : 8, sum = 0;
    for (uint32_t i = 0; i < n; i++)
        sum += bat_raw[i];
    return n ? sum / n : 0;
}

static uint8_t battery_percent(uint32_t v)
{
    if (v >= 1510u)
        return 100;
    if (v <= 1156u)
        return 1;
    if (v <= 1257u)
        return (uint8_t)(20u - (1257u - v) * 20u / 101u);
    return (uint8_t)(20u + (v - 1257u) * 80u / 253u);
}

/* the stock's three discrete LEDs (re: FUN_080184A4, FUN_08015F88): PB6 Caps Lock, PB7 charging (off when full) and
 * blinking at <= 20 % on battery, PB8 Win lock. Whether the FUN68 board has them fitted is not known; the stock drives
 * them as push-pull outputs and switches them off for sleep, so we do the same */
#define LED_CAPS   (1u << 6)
#define LED_CHARGE (1u << 7)
#define LED_WIN    (1u << 8)
static void status_leds(uint32_t now)
{
    static uint32_t last;
    if (now - last < 10u)
        return;
    last = now;
    uint32_t on = 0;
    if (pwr != PWR_SLEEP && pwr != PWR_HALT && pwr != PWR_SPIN) {
        const struct radio_status *s = radio_get_status();
        extern uint8_t usb_kbd_leds;
        if (radio_mode() == RADIO_MODE_USB ? (usb_kbd_leds & 2u) : (s->valid && (s->flags & 2)))
            on |= LED_CAPS;
        if (settings.locks & LOCK_WIN)
            on |= LED_WIN;
        if (cable ? !(gpio_read(GPIOC) & CHARGE_PIN) : (bat_pct && bat_pct <= 20u && ((now / 400u) & 1u)))
            on |= LED_CHARGE; /* PC14 low = charging */
    }
    gpio_high(GPIOB, on);
    gpio_low(GPIOB, (LED_CAPS | LED_CHARGE | LED_WIN) & ~on);
}

static void battery_task(uint32_t now)
{
    static uint32_t last;
    if (now - last < 500u)
        return;
    last = now;
    bat_raw[bat_n++ % 8] = keyboard_raw(BAT_GROUP, BAT_POS);
    if (bat_n < 8)
        return;
    uint8_t p = battery_percent(battery_avg());
    if (!bat_pct || cable || p < bat_pct) /* on battery it only goes down: no jumps up after a load drop */
        bat_pct = p;
    radio_set_battery(bat_pct);
}

/* Safe mode: the printed Fn held at power-up (down within 0.4 s of the start, still down 0.7 s later) runs the keyboard
 * as from the factory - the printed layout and Fn layer, no functions moved, no advanced keys, roles or own points -
 * until `safe off` or a restart. Nothing saved is touched (actions.h). The boot check already gives a key held at
 * power-up its true rest (analog_fix_rest), so its depth reads right */
static void safe_check(uint32_t now)
{
    static uint8_t stage;
    static uint32_t start, cand;
    if (stage == 3)
        return;
    int fk = akey_from_name("Fn");
    uint32_t um = fk >= 0 ? akey_v_um[fk] : 0;
    if (stage == 0) {
        start = now;
        stage = 1;
    } else if (stage == 1) {
        if (um > 1500u) {
            cand = now;
            stage = 2;
        } else if (now - start > 400u) {
            stage = 3;
        }
    } else if (um < 800u) {
        stage = 3;
    } else if (now - cand >= 700u) {
        keyboard_safe = true;
        adv_reset();
        safe_flash_until = now + 1500u;
        event("safe mode: Fn held at power-up, everything as from the factory", radio_mode());
        stage = 3;
    }
}

/* ---- media keys (consumer control): pressed while their key is down; sent to USB report 1 of interface 1 or the
 * radio's 0x81 [3, lo, hi]; with the virtual finger printed as "C usage" ---- */
static uint16_t consumer_now;
static bool consumer_dirty;
static int8_t media_g = -1, media_c = -1;

static void consumer_tick(void)
{
    if (!consumer_dirty)
        return;
    bool ok;
    if (keyboard_sim)
        cdc_fmt("C %04X\r\n", consumer_now);
    if (keyboard_sim && !keyboard_sim_host) {
        ok = true;
    } else if (radio_mode() == RADIO_MODE_USB) {
        ok = !tud_mounted() || !(usb_parts & USB_PART_MEDIA) ||
             (tud_hid_n_ready(1) && tud_hid_n_report(1, 1, &consumer_now, sizeof consumer_now));
    } else {
        ok = radio_send_consumer(consumer_now);
    }
    if (ok)
        consumer_dirty = false;
}

static void consumer_set(uint16_t usage)
{
    consumer_now = usage;
    consumer_dirty = true;
    consumer_tick();
}

/* the key that started a function that lasts while it is held (a connection key: tap or pair; Windows / Mac; the
 * charge while held): its release ends it, whether Fn is still down or not */
static int8_t hold_g = -1, hold_c = -1;
static uint8_t hold_act;

static void run_action(int a, int g, int c, bool down) /* a built-in function (actions.h) went down / up */
{
    static const uint8_t mode_of[5] = {RADIO_MODE_BT1, RADIO_MODE_BT2, RADIO_MODE_BT3, RADIO_MODE_24G, RADIO_MODE_USB};
    static const uint8_t demo_of[ACT_SOFT - ACT_DEPTH + 1] = {DEMO_DEPTH, DEMO_MAGNET, DEMO_SCALES, DEMO_SNAKE,
                                                             DEMO_PREDICT, DEMO_HEAT, DEMO_SOFT};
    uint32_t now = fw_millis();
    if (action_consumer(a)) { /* a media key: held while its key is down (on_key ends it) */
        if (down) {
            media_g = (int8_t)g;
            media_c = (int8_t)c;
            consumer_set(action_consumer(a));
        }
        return;
    }
    if (a == ACT_FROW) {
        if (down) {
            settings.frow ^= 1;
            settings_save();
            frow_shown_until = now + 1500u;
            event(settings.frow ? "Fn + number row: media" : "Fn + number row: F1..F12", radio_mode());
        }
        return;
    }
    if (a >= ACT_LIGHTS && a <= ACT_REACT_NEXT) {
        if (down) {
            light_action(a);
            if (a >= ACT_BRIGHT_UP && a <= ACT_SPEED_UP) { /* brightness, speed: show the step */
                meter_until = now + 1200u;
                meter_speed = a >= ACT_SPEED_DOWN;
            }
        }
        return;
    }
    if (a == ACT_OS || a == ACT_BATTERY_HOLD || (a >= ACT_BT1 && a <= ACT_USB)) {
        if (!down)
            return; /* ended by the release of the key that started it (on_key) */
        hold_g = (int8_t)g;
        hold_c = (int8_t)c;
        hold_act = (uint8_t)a;
        if (a == ACT_OS)
            mac_hold_at = now | 1u;
        else if (a == ACT_BATTERY_HOLD)
            gauge_hold = true;
        else {
            held_g = g; /* tapped: switch on release; held 3 s: pair (the main loop) */
            held_c = c;
            held_mode = mode_of[a - ACT_BT1];
            held_at = now;
            held_paired = false;
        }
        return;
    }
    if (!down)
        return;
    if (a >= ACT_PROFILE1 && a <= ACT_PROFILE4) {
        int i = a - ACT_PROFILE1;
        profile_switch(i);
        ry_profile_changed(i);
        profile_flash_until = now + 1500u;
        event_to("profile", word_at("1\0" "2\0" "3\0" "4\0", i));
    } else if (a == ACT_PREDICT) { /* the hint over the effect, not a demo on a dark keyboard: dark until you type, it
                                      looked like "Fn+P switches everything off" (31.12) */
        settings.light.over ^= FXV_HINT;
        settings_save();
        hint_shown_until = now + 1500u;
    } else if (a >= ACT_DEPTH && a <= ACT_SOFT) {
        demo_toggle(demo_of[a - ACT_DEPTH]);
    } else {
        switch (a) {
        case ACT_BATTERY: gauge_until = now + 3000u; break; /* the charge on the number row for 3 s */
        case ACT_GAME:
            game_set(settings.game ^ GAME_ON);
            indicator_poke();
            event(game_on() ? "game mode on" : "game mode off", radio_mode());
            break;
        case ACT_TUNE:
            if (tune_on)
                tune_leave();
            else {
                tune_on = true;
                tune_seen = now;
            }
            break;
        case ACT_MACRO_REC: macro_rec_toggle(); break;
        case ACT_LIGHT_MENU: light_menu_toggle(); break;
        case ACT_WINLOCK:
            settings.locks ^= LOCK_WIN;
            settings_save();
            break;
        case ACT_HELLO: keyboard_hello(); break;
        default: text_action((uint8_t)a); break; /* ACT_TEXT_FIX .. ACT_MODE_ALL (text.c) */
        }
    }
}

static bool on_key(int g, int c, bool down, bool fn)
{
    const char *kn = keyboard_label(g, c); /* by what the key is now: moved keycaps take their Fn+ along */
    int kk = akey_from_slot(g, c);
    bool is_fn = kk >= 0 && keyboard_key_is_fn(kk);
    if (down)
        last_activity = fw_millis();
    if (is_fn) {
        fn_down = down;
        fn_since = fw_millis();
        fn_used = false;
        if (!down)
            gauge_hold = false;
    } else if (down && fn) {
        fn_used = true; /* Fn+something: show what it does, not the map */
    }
    if (light_menu_on()) { /* the lighting menu takes every key (light.c) */
        if (down && is_fn)
            return true;
        if (down) {
            light_press(kk >= 0 ? kk : 0, fw_millis());
            light_menu_key(kn);
        }
        return true;
    }
    /* what this key does now: a function of the table (actions.h), nothing, or ACT_NONE (as configured) */
    int a = is_fn ? ACT_NONE : fn ? action_fn(kk) : action_main(kk);
    if (macro_rec == REC_BIND && down && !is_fn) { /* the key that gets the recording; the recording key cancels */
        if (a == ACT_MACRO_REC)
            macro_rec_toggle();
        else if (kk >= 0 && macro_rec_bind(kk, fn) < 0)
            event("macro: no free slot (16 used)", radio_mode());
        return true;
    }
    if (down && is_fn)
        indicator_poke(); /* Fn shows the mode key on battery */
    if (down && kk >= 0)
        light_press(kk, fw_millis()); /* ripples, glows, lasers */
    if (!down && g == media_g && c == media_c) { /* the media key let go */
        media_g = media_c = -1;
        consumer_set(0);
        return true;
    }
    if (!down && g == hold_g && c == hold_c) { /* the end of a function held down */
        if (hold_act == ACT_OS) {
            if (mac_hold_at) /* let go before 3 s: show the system (O) and the number row that are on now */
                mac_shown_until = frow_shown_until = fw_millis() + 1500u;
            mac_hold_at = 0;
        } else if (hold_act == ACT_BATTERY_HOLD) {
            gauge_hold = false;
        } else if (g == held_g && c == held_c) {
            if (!held_paired && held_mode == RADIO_MODE_USB && !cable) {
                cdc_fmt("no cable: USB ignored, staying on the radio\r\n");
            } else if (!held_paired) {
                set_mode(held_mode, true);
                event(held_mode == RADIO_MODE_USB ? "Fn+U" : "Fn key", held_mode);
            }
            held_g = held_c = -1;
        }
        hold_g = hold_c = -1;
        return true;
    }
    if (tune_on) { /* tuning on the keyboard: a key picks, arrows move its point, Esc or the tune key leaves */
        if (!down || is_fn)
            return true;
        tune_seen = fw_millis();
        if (a == ACT_TUNE || !strcmp(kn, "Esc"))
            tune_leave();
        else if (tune_k >= 0 && (!strcmp(kn, "Up") || !strcmp(kn, "Down") || !strcmp(kn, "Left") || !strcmp(kn, "Right")))
            tune_adjust(tune_k, !strcmp(kn, "Up") ? -100 : !strcmp(kn, "Down") ? 100 : !strcmp(kn, "Left") ? -20 : 20);
        else
            tune_k = kk;
        return true;
    }
    if (a == ACT_OFF)
        return true; /* nothing: switched off on this layer */
    if (a >= ACT_BT1) {
        run_action(a, g, c, down);
        return true;
    }
    if (demo_key(g, c, down, fn)) /* the demos that take the keys swallow them; the predictor follows the text */
        return true;
    return down && demo_takes_keys();
}

static void start_pairing(uint8_t m)
{
    set_mode(m, true);
    indicator_poke();
    event("pairing", m);
    radio_pair();
    pairing = true;
    pair_unlinked = false;
    pair_at = fw_millis();
    char buf[BT_NAME_BYTES + 4];
    cdc_fmt("pairing on %s", mode_name(m));
    if (m <= RADIO_MODE_BT3) {
        cdc_fmt(" as \"%s\"", settings_bt_name(m, buf));
    }
    cdc_fmt("\r\n");
}

/* ---- console ---- */
static void list_names(void)
{
    char buf[BT_NAME_BYTES + 4];
    for (int i = 0; i < BT_CHANNELS; i++) {
        cdc_fmt("name %u: %s%s", (uint32_t)i + 1, settings_bt_name(i, buf),
                settings.bt_name[i][0] ? "\r\n" : " (default)\r\n");
    }
}

static int channel_arg(const char *s)
{
    return (s[0] >= '1' && s[0] <= '3' && (s[1] == 0 || s[1] == ' ')) ? s[0] - '1' : -1;
}

/* ---- analog keys: console ---- */
static int parse_mm(const char *s, uint32_t *um) /* "1.25" -> 1250; returns chars used, 0 = not a number */
{
    uint32_t v = 0, frac = 0, div = 1;
    int i = 0;
    while (s[i] >= '0' && s[i] <= '9')
        v = v * 10u + (uint32_t)(s[i++] - '0');
    if (s[i] == '.' || s[i] == ',') {
        i++;
        while (s[i] >= '0' && s[i] <= '9') {
            if (div < 1000u) {
                frac = frac * 10u + (uint32_t)(s[i] - '0');
                div *= 10u;
            }
            i++;
        }
    }
    if (!i)
        return 0;
    *um = v * 1000u + frac * 1000u / div;
    return i;
}

static const char axis_name[] = "lx\0ly\0rx\0ry\0lt\0rt\0";
static const char mouse_name[] = "up\0down\0left\0right\0lclick\0rclick\0wheelup\0wheeldown\0";

static int code_of_name(const char *n) /* "LShift" -> 0xE1, "A" -> 0x04; or a number; -1 if none */
{
    if (*n >= '0' && *n <= '9' && n[1]) {
        uint32_t v = 0;
        bool hex = n[0] == '0' && n[1] == 'x';
        for (const char *q = n + (hex ? 2 : 0); *q; q++) {
            int d = *q >= '0' && *q <= '9' ? *q - '0' : (*q | 32) >= 'a' && (*q | 32) <= 'f' ? (*q | 32) - 'a' + 10 : -1;
            if (d < 0 || (!hex && d > 9))
                return -1;
            v = v * (hex ? 16u : 10u) + (uint32_t)d;
        }
        return v < 256u ? (int)v : -1;
    }
    int k = akey_from_name(n);
    return k >= 0 ? keymap_fun68[akey_group(k)][akey_pos(k)] : -1;
}

static void print_key(int k)
{
    const struct key_cfg *c = actuation_cfg(k);
    cdc_fmt("%s: ", akey_name(k));
    if (c->mode >= KEY_MODE_RAPID) {
        cdc_fmt("%sfirst press at %.2u mm, then rapid trigger down %.2u mm up %.2u mm",
                c->mode == KEY_MODE_RAPID_CONT ? "continuous: " : "",
                (c->act ? c->act * KEY_UNIT_UM : RT_FIRST_UM) / 10u,
                ((c->rt_down ? c->rt_down : RT_DEFAULT) * KEY_UNIT_UM) / 10u,
                ((c->rt_up ? c->rt_up : RT_DEFAULT) * KEY_UNIT_UM) / 10u);
    } else {
        cdc_fmt("press at %.2u mm", ((c->act ? c->act : ACT_DEFAULT) * KEY_UNIT_UM) / 10u);
    }
    cdc_puts(c->role == KEY_ROLE_AXIS ? ", gamepad " : c->role == KEY_ROLE_MIDI ? ", MIDI note " :
             c->role == KEY_ROLE_OFF ? ", off" : c->role == KEY_ROLE_MOUSE ? ", mouse " : ", key");
    if (c->role == KEY_ROLE_MOUSE)
        cdc_puts(word_at(mouse_name, c->arg < 8u ? c->arg : 0));
    if (settings.dks[k].depth)
        cdc_fmt(", deeper than %.2u mm sends HID 0x%02X", (settings.dks[k].depth * KEY_UNIT_UM) / 10u,
                settings.dks[k].code);
    if (c->role == KEY_ROLE_AXIS)
        cdc_fmt("%s%s", word_at(axis_name, (c->arg & 7u) < 6u ? (int)(c->arg & 7u) : 0), c->arg & AXIS_NEG ? "-" : "+");
    else if (c->role == KEY_ROLE_MIDI)
        cdc_fmt("%u", c->arg);
    cdc_fmt("\r\n  now %.2u mm (%u %% of travel), speed %d um/ms, raw %u, full press = %u/1000 of rest (%s)\r\n",
            akey_um(k) / 10u, akey_frac(k) * 100u / 65536u, akey_speed(k), akey_raw(k), akey_span_q16(k) * 1000u / 65536u,
            word_at("default\0stock factory\0learned\0our calibration\0", akey_cal_source(k)));
}

static bool key_apply(int k, const char *a)
{
    struct key_cfg *c = &settings.keycfg[k];
    uint32_t um, um2;
    int n;
    if (!strncmp(a, "act ", 4) && (n = parse_mm(a + 4, &um)) > 0) {
        if (um < 100u || um > 3400u)
            return false;
        c->mode = KEY_MODE_NORMAL;
        c->act = (uint8_t)((um + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
    } else if (!strncmp(a, "rt ", 3) && (n = parse_mm(a + 3, &um)) > 0) {
        um2 = um;
        if (a[3 + n] == ' ')
            parse_mm(a + 4 + n, &um2);
        if (um < 20u || um > 2000u || um2 < 20u || um2 > 2000u)
            return false;
        c->mode = KEY_MODE_RAPID;
        c->rt_down = (uint8_t)((um + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
        c->rt_up = (uint8_t)((um2 + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
    } else if (!strcmp(a, "normal")) {
        c->mode = KEY_MODE_NORMAL;
        c->act = 0;
    } else if (!strcmp(a, "hid") || !strcmp(a, "key")) {
        c->role = KEY_ROLE_HID;
    } else if (!strcmp(a, "off")) {
        c->role = KEY_ROLE_OFF;
    } else if (!strncmp(a, "midi ", 5)) {
        uint32_t note;
        take_num(a + 5, &note);
        if (note > 127u)
            return false;
        c->role = KEY_ROLE_MIDI;
        c->arg = (uint8_t)note;
    } else if (!strncmp(a, "axis ", 5)) {
        int ax = -1;
        for (int i = 0; i < 6; i++)
            if (!strncmp(a + 5, word_at(axis_name, i), 2))
                ax = i;
        if (ax < 0)
            return false;
        c->role = KEY_ROLE_AXIS;
        c->arg = (uint8_t)ax | (a[7] == '-' ? AXIS_NEG : 0u);
    } else if (!strncmp(a, "first ", 6) && (n = parse_mm(a + 6, &um)) > 0) { /* rapid trigger with its first point */
        if (um < 300u || um > 3400u)
            return false;
        c->mode = KEY_MODE_RAPID;
        c->act = (uint8_t)((um + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
    } else if (!strcmp(a, "cont")) { /* rapid trigger stays on until the key is back at the top */
        if (c->mode == KEY_MODE_NORMAL) {
            c->rt_down = c->rt_down ? c->rt_down : (uint8_t)RT_DEFAULT;
            c->rt_up = c->rt_up ? c->rt_up : (uint8_t)RT_DEFAULT;
        }
        c->mode = KEY_MODE_RAPID_CONT;
    } else if (!strcmp(a, "dks off")) {
        settings.dks[k].depth = 0;
        settings.dks[k].code = 0;
    } else if (!strncmp(a, "dks ", 4) && (n = parse_mm(a + 4, &um)) > 0 && a[4 + n] == ' ') {
        int code = code_of_name(a + 5 + n);
        if (um < 1000u || um > 3500u || code <= 0)
            return false;
        settings.dks[k].depth = (uint8_t)((um + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
        settings.dks[k].code = (uint8_t)code;
    } else if (!strncmp(a, "mouse ", 6)) {
        int m = word_find(mouse_name, a + 6);
        if (m < 0)
            return false;
        c->role = KEY_ROLE_MOUSE;
        c->arg = (uint8_t)m;
    } else if (!strcmp(a, "default")) {
        *c = (struct key_cfg){0};
        settings.dks[k].depth = 0;
        settings.dks[k].code = 0;
    } else {
        return false;
    }
    return true;
}

static void key_command(const char *a)
{
    char name[16];
    a = take_word(a, name);
    const char *rest = *a == ' ' ? a + 1 : "";
    bool all = !strcmp(name, "all");
    int k = all ? 0 : akey_from_name(name);
    if (k < 0) {
        cdc_fmt("error no such key (names as in `keys`: W, Space, LShift, Backspace ...)\r\n");
        return;
    }
    if (!*rest) {
        print_key(k);
        cdc_fmt("ok\r\n");
        return;
    }
    for (int j = all ? 0 : k; j < (all ? AKEYS : k + 1); j++)
        if (!key_apply(j, rest)) {
            cdc_fmt("error usage: key NAME|all  act 0.1..3.4 | rt DOWN [UP] | first 0.3..3.4 (mm) | normal | hid | "
                    "off | axis lx+|lx-|ly+|ly-|rx+|rx-|ry+|ry-|lt|rt | midi NOTE | mouse "
                    "up|down|left|right|lclick|rclick|wheelup|wheeldown | dks DEPTH KEY|CODE | dks off | default\r\n");
            return;
        }
    game_refresh(); /* which keys the game mode covers depends on their own config */
    if (settings_save()) {
        cdc_fmt("error flash write failed\r\n");
        return;
    }
    if (!all)
        print_key(k);
    cdc_fmt("ok saved\r\n");
}

static void depth_command(const char *a)
{
    if (!*a) { /* every key that is down by more than 0.2 mm (the rest noise is ~0.1 mm at the top) */
        int shown = 0;
        for (int k = 0; k < AKEYS; k++)
            if (akey_um(k) > 200u) {
                cdc_fmt("%s %.2u mm  ", akey_name(k), akey_um(k) / 10u);
                shown++;
            }
        cdc_puts(shown ? "\r\nok\r\n" : "nothing pressed\r\nok\r\n");
        return;
    }
    /* depth NAME [seconds]: one line every 10 ms (t ms, um, um/ms) for plotting a press */
    char name[16];
    a = take_word(a, name);
    int k = akey_from_name(name);
    uint32_t secs = 3;
    if (*a == ' ')
        secs = (uint32_t)(a[1] - '0');
    if (k < 0 || secs < 1u || secs > 9u) {
        cdc_fmt("error usage: depth [NAME [1..9 s]]\r\n");
        return;
    }
    cdc_fmt("t_ms um um_per_ms\r\n");
    uint32_t t0 = fw_millis(), next = t0;
    while (fw_millis() - t0 < secs * 1000u) {
        fw_poll();
        radio_task();
        keyboard_task();
        if ((int32_t)(fw_millis() - next) >= 0) {
            next += 10u;
            cdc_fmt("%u %u %d\r\n", fw_millis() - t0, akey_um(k), akey_speed(k));
            cdc_flush();
        }
    }
    cdc_fmt("ok\r\n");
}

/* ---- demos: console ---- */
static uint32_t weigh_until, weigh_next;

static void print_weight(void)
{
    struct weight w;
    analog_rest_hold();
    demo_weigh(&w);
    cdc_fmt("weight %u g (%u..%u): moved %u, hidden %u, preload %.1u g %s", (w.est_mg + 500u) / 1000u,
            (w.min_mg + 500u) / 1000u, (w.max_mg + 500u) / 1000u, (uint32_t)w.moved, (uint32_t)w.hidden,
            demo_preload_mg() / 100u,
            settings.scale_preload_cg ? "(weigh cal)" : "(Akko)");
    for (int k = 0; k < AKEYS && (w.moved || w.hidden); k++)
        if (demo_moved(k) || demo_hidden(k)) {
            cdc_fmt("  %s ", akey_name(k));
            if (demo_moved(k))
                cdc_fmt("%.2u mm", akey_um(k) / 10u);
            else
                cdc_fmt("hidden");
        }
    cdc_fmt("\r\n");
}

static void print_field(void) /* the 5 x 15 sensor grid, reading vs rest in per mille, + = like a pressed key */
{
    analog_rest_hold();
    cdc_fmt("field, per mille of rest (+ = like a pressed key's magnet, . = no key)\r\n");
    int32_t worst = 0;
    const char *at = "";
    for (int g = 0; g < SENSOR_GROUPS; g++) {
        for (int c = 0; c < SENSOR_CHANNELS; c++) {
            int k = akey_from_slot(g, c);
            if (k < 0) {
                cdc_fmt("    .");
                continue;
            }
            int32_t v = demo_field_permille(k), m = v < 0 ? -v : v;
            if (m > (worst < 0 ? -worst : worst)) {
                worst = v;
                at = akey_name(k);
            }
            char b[6] = "     ";
            uint32_t u = (uint32_t)m;
            int i = 4;
            do {
                b[i--] = (char)('0' + u % 10u);
                u /= 10u;
            } while (u && i > 0);
            if (v < 0 && i >= 0)
                b[i] = '-';
            cdc_puts(b);
        }
        cdc_fmt("\r\n");
        cdc_flush();
    }
    cdc_fmt("strongest: %d at %s\r\n", worst, *at ? at : "-");
}

static void predict_command(const char *a)
{
    bool typed = !strncmp(a, "type ", 5);
    if (!strcmp(a, "reset"))
        predict_reset();
    else if (typed)
        predict_type(a + 5);
    else if (*a) {
        cdc_fmt("error usage: predict [reset | type TEXT]\r\n");
        return;
    }
    int l = predict_lang();
    char word[48];
    predict_context(word, sizeof word);
    cdc_fmt("layout: %s (balance of the recent keys %d: above 32 Russian, below -32 English), word \"%s\", next:",
            l == PRED_RU ? "Russian" : "English", predict_balance(), word);
    uint8_t codes[4], p[4];
    uint32_t cycles = *(volatile uint32_t *)0xE0001004u; /* DWT */
    int n = predict_next(codes, p);
    cycles = *(volatile uint32_t *)0xE0001004u - cycles;
    for (int i = 0; i < n; i++) {
        const char *t = predict_letter(codes[i], l);
        cdc_fmt(" %s", codes[i] == 0x2C ? "space" : t);
    }
    if (typed) { /* after a key the guess is worked out anew: how long that took */
        cdc_fmt(" (%u cycles)", cycles);
    }
    for (int L = 0; L < 2; L++) {
        uint32_t tn, t1, t4;
        predict_stats(L, &tn, &t1, &t4);
        cdc_fmt("%s%u", L ? "; Russian typed " : "\r\nlive since reset: English typed ", tn);
        if (tn) {
            cdc_fmt(", top guess %u %%, among the 4 %u %%", t1 * 100u / tn, t4 * 100u / tn);
        }
    }
    cdc_fmt("\r\nok\r\n");
}

static void demo_command(const char *a)
{
    if (*a) {
        int d = -1;
        for (int i = 0; i < DEMO_COUNT; i++)
            if (!strncmp(a, demo_name(i), strlen(demo_name(i))))
                d = i;
        if (d < 0) {
            cdc_fmt("error usage: demo off|depth|magnet [FULL_PER_MILLE]|scales|snake|predict|heat\r\n");
            return;
        }
        if (d == DEMO_MAGNET && a[6] == ' ') {
            uint32_t v;
            take_num(a + 7, &v);
            if (v >= 10u && v <= 400u)
                demo_magnet_fs = (uint16_t)v;
        }
        demo_set(d);
    }
    cdc_fmt("demo: %s", demo_name(demo_get()));
    if (demo_get() == DEMO_MAGNET) {
        cdc_fmt(", full colour at %u per mille", demo_magnet_fs);
    } else if (demo_get() == DEMO_SNAKE) {
        cdc_fmt(", score %u", demo_snake_score());
    }
    cdc_fmt("%s\r\nFn+D depth, Fn+M magnet, Fn+W scales, Fn+S snake, Fn+P predict, Fn+K heat map; the same again or "
            "`demo off` to leave\r\nok\r\n", demo_takes_keys() ? " (keys do not type, Esc leaves)" : "");
}


static void cal_command(const char *a)
{
    if (!strcmp(a, "learn on") || !strcmp(a, "learn off")) {
        analog_learn(a[7] == 'n');
        cdc_fmt("ok\r\n");
        return;
    }
    if (!strcmp(a, "start") || !strcmp(a, "stop")) { /* the wizard: press every key to the bottom, then `cal apply` */
        analog_cal_start(a[2] == 'a');
        cdc_fmt("ok\r\n");
        return;
    }
    if (!strcmp(a, "apply")) {
        int n = analog_cal_apply();
        cdc_fmt("%u keys calibrated\r\n%s", n, settings_save() ? "error flash write failed\r\n" : "ok saved\r\n");
        return;
    }
    if (!strcmp(a, "clear")) {
        analog_cal_clear();
        cdc_puts(settings_save() ? "error flash write failed\r\n" : "ok saved\r\n");
        return;
    }
    if (!strcmp(a, "json")) { /* {"running":1,"keys":[[name,source,span_q16,seen_q16,depth_um],..]} */
        cdc_fmt("{\"running\":%u,\"keys\":[", analog_cal_running() ? 1u : 0u);
        for (int k = 0; k < AKEYS; k++) {
            cdc_fmt("%s\"%-s\"", k ? ",[" : "[", akey_name(k));
            uint32_t f[4] = {(uint32_t)akey_cal_source(k), akey_span_q16(k), analog_cal_seen_q16(k), akey_v_um[k]};
            for (int i = 0; i < 4; i++) {
                cdc_fmt(",%u", f[i]);
            }
            cdc_fmt("]");
            if ((k & 7) == 7)
                cdc_flush();
        }
        cdc_fmt("]}\r\nok\r\n");
        return;
    }
    uint32_t lo = 0xFFFFFFFFu, hi = 0, n[3] = {0, 0, 0};
    for (int k = 0; k < AKEYS; k++) {
        uint32_t v = akey_span_q16(k);
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
        n[akey_cal_source(k)]++;
    }
    cdc_fmt("calibration: %u keys from the stock factory page, %u learned, %u default; full press = %u..%u/1000 of "
            "rest; travel %.2u mm, travel curve: the stock's for Akko Glare; rest levels of %u keys held down at "
            "power-up taken from the stock pattern, %u raised since (a key read above its rest), all taken again after "
            "%u supply steps\r\nok\r\n",
            n[AKEY_CAL_STOCK], n[AKEY_CAL_LEARNED], n[AKEY_CAL_DEFAULT], lo * 1000u / 65536u, hi * 1000u / 65536u,
            AKEY_TRAVEL_UM / 10u, analog_rest_fixed(), analog_rest_healed(), analog_rest_steps());
}

/* ---- oscilloscope and mains hum: started by a command, run from the 1 ms tick, end with "ok" ---- */
static struct {
    bool on;
    uint32_t left, seq, rate;
    int n;
    uint32_t v[50];
} scope;
static bool hum_wait;
static uint32_t hum_frames;
static uint64_t hum_d[2]; /* 2 - 2 cos w, Q40: small, so it keeps its digits (cos w itself would lose them) */

static uint32_t frame_rate(void) /* background frames per second, from the last frame's cycle count */
{
    uint32_t c = sensors_frame_cycles();
    return c ? fw_cpu_mhz * 1000000u / c : 0;
}

static uint64_t hum_step(uint32_t hz, uint32_t fs) /* 2 - 2 cos w, w = 2 pi hz / fs < 0.7: the series w^2 - w^4/12 + w^6/360 */
{
    uint64_t w = 26986075409ull * hz / fs; /* 2 pi in Q32 */
    uint64_t w2 = w * w >> 24, t = w2 >> 8; /* Q40, Q32 */
    uint64_t w4 = t * t >> 24;
    return w2 - w4 / 12u + ((w4 >> 8) * t >> 24) / 360u;
}

static uint64_t hum_part(uint64_t d, uint64_t v) /* d * v, d in Q40 below 1 */
{
    int s = 40;
    for (; d >> 32; s--)
        d >>= 1;
    return ((v >> 32) * d + ((uint32_t)v * d >> 32)) >> (s - 32);
}

static uint32_t isqrt64(uint64_t x)
{
    uint64_t r = 0, b = 1ull << 62;
    while (b > x)
        b >>= 2;
    while (b) {
        if (x >= r + b) {
            x -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
        b >>= 2;
    }
    return (uint32_t)r;
}

void fw_before_iap(void) /* flashing goes through the bootloader: keep the typing statistics */
{
    typing_save_if_dirty();
}

/* `live NAME [HZ]`: the depth of one key while the app's settings tab shows it: L <um> <held> when it moved by
 * 10 um or its state changed, at most HZ times a second (60 on the cable, the app asks 20 over Bluetooth) */
#define LIVE_MAX 4 /* `live A,D` for the SOCD / depth-priority testers */
static int8_t live_k[LIVE_MAX];
static int live_n;
static uint32_t live_gap = 16, live_at, live_um[LIVE_MAX];
static bool live_held[LIVE_MAX], live_sent[LIVE_MAX];

static void live_tick(uint32_t now)
{
    if (!live_n || now - live_at < live_gap)
        return;
    bool any = false;
    for (int i = 0; i < live_n; i++) {
        int k = live_k[i];
        uint32_t um = akey_v_um[k];
        bool held = keyboard_is_held(akey_group(k), akey_pos(k)), sent = keyboard_sent(k);
        uint32_t d = um > live_um[i] ? um - live_um[i] : live_um[i] - um;
        if (d < 10u && held == live_held[i] && sent == live_sent[i])
            continue;
        live_um[i] = um;
        live_held[i] = held;
        live_sent[i] = sent;
        any = true;
        cdc_fmt("L "); /* L <name> <um> <held> <sent>: sent = in the report after SOCD */
        cdc_fmt("%s %u%s%s", akey_name(k), um, held ? " 1" : " 0", sent ? " 1\r\n" : " 0\r\n");
    }
    if (any) {
        live_at = now;
        cdc_flush();
    }
}

static void console_tick(void)
{
    live_tick(fw_millis());
    if (scope.on) {
        uint32_t buf[64];
        int n = sensors_scope_read(buf, 64);
        for (int i = 0; i < n && scope.left; i++) {
            scope.v[scope.n++] = buf[i];
            scope.left--;
            if (scope.n == 50 || !scope.left) {
                cdc_fmt("S %u %u", scope.seq++, scope.rate);
                for (int j = 0; j < scope.n; j++) {
                    cdc_fmt(" %u", scope.v[j]);
                }
                cdc_fmt("\r\n");
                scope.n = 0;
            }
        }
        if (!scope.left) {
            scope.on = false;
            sensors_scope_stop();
            cdc_fmt("ok\r\n");
        }
        cdc_flush();
    }
    if (hum_wait && !sensors_hum_busy()) {
        hum_wait = false;
        /* Goertzel: |X|^2 = s1^2 + s2^2 - c s1 s2, the sine amplitude 2 |X| / N; printed x100 in ADC counts */
        cdc_fmt("{\"fs\":%u,\"n\":%u,\"keys\":[", frame_rate(), hum_frames);
        for (int k = 0; k < AKEYS; k++) {
            cdc_fmt("%s[\"%-s\"", k ? "," : "", akey_name(k));
            for (int q = 0; q < 2; q++) {
                int32_t a1, a2;
                sensors_hum_state(q, k, &a1, &a2);
                int64_t diff = (int64_t)a1 - a2; /* the same as (s1 - s2)^2 + (2 - 2 cos w) s1 s2 */
                int64_t p = (int64_t)a1 * a2;
                uint64_t mag = (uint64_t)(diff * diff);
                mag = p < 0 ? mag - hum_part(hum_d[q], (uint64_t)-p) : mag + hum_part(hum_d[q], (uint64_t)p);
                uint64_t amp100 = (uint64_t)isqrt64(mag) * 200u / (hum_frames ? hum_frames : 1u);
                cdc_fmt(",%u", (uint32_t)amp100);
            }
            cdc_fmt("]");
            if ((k & 7) == 7)
                cdc_flush();
        }
        cdc_fmt("]}\r\nok\r\n");
        cdc_flush();
    }
}

/* the whole configuration for the app: {"v":1,"game":bits,"first":um,"rt":um,"dz":um,"def":um,
 * "profile":n,"keys":[[name,act_um,mode,rt_down_um,rt_up_um,role,arg,dks_um,dks_code,game_key,remap,fnmap,adv_type,
 * printed_code],...]} (0 = default) */
static void cfg_json(void)
{
    cdc_fmt("{\"v\":1,\"game\":%u,\"first\":%u,\"rt\":%u,\"dz\":%u,\"def\":%u,\"pre\":%u,\"k\":%u,\"profile\":%u,"
            "\"keys\":[", settings.game,
            settings.game_first * KEY_UNIT_UM, settings.game_rt * KEY_UNIT_UM, settings.rt_dz * KEY_UNIT_UM,
            /* spring: force = pre + k * depth, milligram-force and mgf/mm (`weigh cal` refits pre) */
            ACT_DEFAULT * KEY_UNIT_UM, demo_preload_mg(), SPRING_K_MGF_PER_MM, settings.profile);
    for (int k = 0; k < AKEYS; k++) {
        const struct key_cfg *c = &settings.keycfg[k];
        /* +3 in v6: remap code, Fn-layer code, advanced type (details: `adv json`), printed code */
        cdc_fmt("%s[\"%-s\",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]", k ? "," : "", akey_name(k), c->act * KEY_UNIT_UM,
                c->mode, c->rt_down * KEY_UNIT_UM, c->rt_up * KEY_UNIT_UM, c->role, c->arg,
                settings.dks[k].depth * KEY_UNIT_UM, settings.dks[k].code, game_rapid[k], settings.remap[k],
                settings.fnmap[k], settings.adv[k].type, keymap_fun68[akey_group(k)][akey_pos(k)]);
        if ((k & 7) == 7)
            cdc_flush();
    }
    cdc_fmt("]}\r\n");
    cdc_flush();
}

/* ---- what USB shows: only what something can reach (usb_desc.h). A key role or a macro binding in any of the four
 * profiles counts, so switching profiles never makes the keyboard connect again; a change of settings may (1 s
 * after the last save, on the cable). ---- */
static uint32_t usb_check_at;

static uint8_t usb_parts_wanted(void)
{
    uint8_t want = (settings.locks & LOCK_NO_SERIAL) ? 0 : USB_PART_SERIAL;
    for (int n = 0; n < PROFILES; n++) {
        const struct profile_page *pp = n == settings.profile ? 0 : profile_peek(n);
        if (n != settings.profile && !pp)
            continue;
        const struct key_cfg *kc = pp ? pp->keycfg : settings.keycfg;
        const struct adv_key *adv = pp ? pp->adv : settings.adv;
        const uint8_t *fnm = pp ? pp->fnmap : settings.fnmap;
        for (int k = 0; k < AKEYS; k++) {
            want |= kc[k].role == KEY_ROLE_AXIS ? USB_PART_GAMEPAD : kc[k].role == KEY_ROLE_MIDI ? USB_PART_MIDI :
                    kc[k].role == KEY_ROLE_MOUSE ? USB_PART_MOUSE : 0;
            int m = adv[k].type == ADV_MACRO ? (int)adv[k].a : fnm[k] >= MACRO_FN ? (int)(fnm[k] - MACRO_FN) : -1;
            if (m >= 0 && macro_uses_mouse(m))
                want |= USB_PART_MOUSE;
            for (int l = 0; l < 2 && pp; l++)
                if (pp->act[l][k] >= ACT_SCREEN_DOWN && pp->act[l][k] <= ACT_FROW)
                    want |= USB_PART_MEDIA; /* a media key, or the top-row switch, in another profile */
        }
        if (pp && pp->frow == 2)
            want |= USB_PART_MEDIA;
    }
    for (int a = ACT_SCREEN_DOWN; a <= ACT_FROW; a++) /* this profile: the media row on, or a key that turns it on */
        if (action_key_of(a) >= 0)
            want |= USB_PART_MEDIA;
    return want;
}

void fw_settings_changed(void)
{
    usb_check_at = fw_millis() + 1000u;
}

static void usb_parts_task(uint32_t now)
{
    if (!usb_check_at || (int32_t)(now - usb_check_at) < 0)
        return;
    usb_check_at = 0;
    uint8_t want = usb_parts_wanted();
    if (want == usb_parts)
        return;
    usb_parts = want;
    if (fw_cable()) { /* the computer reads the new set when we connect again */
        remount_at = now | 1u;
        tud_disconnect();
        for (uint32_t t0 = fw_millis(); fw_millis() - t0 < 300u;)
            guard_feed(); /* the watchdog bites at 0.5 s */
        tud_connect();
    }
}

/* `unlock` in this session (until the serial port closes): the console commands that stop the keyboard working for a
 * while - `sim on` (keys do not type, up to 30 s), `power halt|spin` (no scanning, up to 3 min), `detach N` (gone from
 * USB up to 10 min). A program that opens every serial port looking for a 3D printer or a modem sends G-code or AT
 * commands (upper case, not ours); this is for the unlikely rest. Flashing is not on the console at all: only the
 * MonsGeek protocol's bootloader command on the vendor HID interface, as with the stock */
static bool console_unlocked;
static uint32_t unlocked_at;

static void command(char *line)
{
    const char *a;
    if (!strcmp(line, "unlock")) {
        console_unlocked = true;
        unlocked_at = fw_millis();
        cdc_fmt("ok unlocked until the serial port closes or for 30 min\r\n");
        return;
    }
    if (!console_unlocked && (!strcmp(line, "sim on") || !strcmp(line, "sim host") || !strcmp(line, "power halt") || !strcmp(line, "power spin") ||
                              !strncmp(line, "detach ", 7))) {
        cdc_fmt("error locked: this stops the keys for a while; send `unlock` first\r\n");
        return;
    }
    if (scope.on && strcmp(line, "scope stop")) { /* a new command ends a running scope */
        scope.on = false;
        sensors_scope_stop();
    }
    if (!strcmp(line, "scope stop")) {
        scope.on = false;
        sensors_scope_stop();
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "scope ", 6)) {
        /* scope NAME|sum RATE SECONDS: S <seq> <rate> v1..v50 lines of raw sensor values, then ok */
        char nm[16];
        const char *a = take_word(line + 6, nm);
        uint32_t rate = 0, secs = 0;
        const char *q = a;
        while (*q == ' ')
            q++;
        q = take_num(q, &rate);
        while (*q == ' ')
            q++;
        q = take_num(q, &secs);
        int k = strcmp(nm, "sum") ? akey_from_name(nm) : -1;
        uint32_t fs = frame_rate();
        if ((k < 0 && strcmp(nm, "sum")) || rate < 10u || rate > 4000u || secs < 1u || secs > 5u) {
            cdc_fmt("error usage: scope NAME|sum RATE(10..4000) SECONDS(1..5)\r\n");
            return;
        }
        if (fs < 1000u || pwr != PWR_PERF) {
            cdc_fmt("error the scope needs the background scan: performance mode (cable or `power perf`)\r\n");
            return;
        }
        uint32_t div = (fs + rate / 2u) / rate;
        div = div ? div : 1u;
        scope.rate = (fs + div / 2u) / div;
        scope.left = scope.rate * secs;
        scope.seq = 0;
        scope.n = 0;
        sensors_scope_start(k < 0 ? -1 : akey_group(k) * SENSOR_CHANNELS + akey_pos(k), div);
        scope.on = true;
    } else if (!strcmp(line, "hum")) {
        /* the mains field: amplitude at 50 and 100 Hz of every sensor over one second */
        uint32_t fs = frame_rate();
        if (fs < 1000u || pwr != PWR_PERF) {
            cdc_fmt("error hum needs the background scan: performance mode (cable or `power perf`)\r\n");
            return;
        }
        int32_t c[2];
        for (int qq = 0; qq < 2; qq++) {
            hum_d[qq] = hum_step(50u * (uint32_t)(qq + 1), fs);
            c[qq] = (int32_t)(0x80000000u - (uint32_t)((hum_d[qq] + 512u) >> 10)); /* 2 cos w in Q30 */
        }
        hum_frames = fs;
        sensors_hum_start(fs, c[0], c[1]);
        hum_wait = true;
    } else if (!strncmp(line, "air ping", 8)) { /* input report 6 to a Bluetooth host: does it arrive? */
        uint8_t d[64] = {0xF1, 0xEE, 11, 'h', 'e', 'l', 'l', 'o', ' ', 'h', 'o', 's', 't', '!'};
        radio_host_send(d, line[8] == 'f');
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "air")) { /* the console over the radio: what came from the host */
        const struct radio_status *rs = radio_get_status();
        cdc_fmt("radio replies %u, bad %u, state %u, mode %u, flags %02X\r\nhost reports over the air: %u, last starts",
                rs->replies, rs->bad, rs->state, rs->mode, rs->flags, radio_host_frames);
        for (int i = 0; i < 8; i++) {
            cdc_fmt(" %02X", radio_host_last[i]);
        }
        cdc_fmt("\r\nodd replies (long or bad sum): %u,", radio_odd);
        for (int i = 0; i < 12; i++) {
            cdc_fmt(" %02X", radio_odd_raw[i]);
        }
        cdc_fmt("\r\nother replies: %u", radio_other_n);
        for (uint32_t j = 0; j < 8u && j < radio_other_n; j++) {
            const uint8_t *o = radio_other[(radio_other_n - 1u - j) % 8u];
            cdc_fmt("\r\n  type %02X len %u:", o[0], o[1]);
            for (int i = 2; i < 8; i++) {
                cdc_fmt(" %02X", o[i]);
            }
        }
        cdc_fmt("\r\nok\r\n");
    } else if (!strncmp(line, "live ", 5)) {
        char nm[40];
        int i = 0;
        const char *a = line + 5;
        while (a[i] && a[i] != ' ' && i < 39) {
            nm[i] = a[i];
            i++;
        }
        nm[i] = 0;
        uint32_t hz = 0;
        for (const char *q = a; *q; q++)
            if (*q >= '0' && *q <= '9')
                hz = hz * 10u + (uint32_t)(*q - '0');
        if (!strcmp(nm, "off")) {
            live_n = 0;
        } else {
            int n = 0;
            char *t = nm;
            while (*t && n < LIVE_MAX) { /* A or A,D,W */
                char *comma = strchr(t, ',');
                if (comma)
                    *comma = 0;
                int k = akey_from_name(t);
                if (k < 0) {
                    cdc_fmt("error usage: live NAME[,NAME..] [HZ] | live off\r\n");
                    return;
                }
                live_k[n] = (int8_t)k;
                live_um[n] = 0xFFFFFFFFu; /* the first line goes at once */
                n++;
                if (!comma)
                    break;
                t = comma + 1;
            }
            live_n = n;
            live_gap = 1000u / (hz >= 1u && hz <= 200u ? hz : 60u);
        }
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "profile") || !strcmp(line, "profile json")) {
        /* {"active":0,"profiles":[{"name":"..","used":1},..]} */
        char nb[PROFILE_NAME_BYTES + 1];
        cdc_fmt("{\"active\":%u,\"profiles\":[", settings.profile);
        for (int i = 0; i < PROFILES; i++) {
            cdc_fmt("%s{\"name\":\"%-s\",\"used\":%u}", i ? "," : "", profile_name(i, nb), profile_used(i) ? 1u : 0u);
        }
        cdc_fmt("]}\r\nok\r\n");
    } else if (!strncmp(line, "profile ", 8)) {
        /* profile N | profile name N TEXT | profile copy A B | profile reset N   (N = 1..4) */
        const char *a = line + 8;
        int r = -1;
        if (a[0] >= '1' && a[0] <= '4' && !a[1]) {
            r = profile_switch(a[0] - '1');
        } else if (!strncmp(a, "name ", 5) && a[5] >= '1' && a[5] <= '4' && (a[6] == ' ' || !a[6])) {
            r = profile_set_name(a[5] - '1', a[6] ? a + 7 : "");
        } else if (!strncmp(a, "copy ", 5) && a[5] >= '1' && a[5] <= '4' && a[6] == ' ' && a[7] >= '1' && a[7] <= '4' &&
                   !a[8]) {
            r = profile_copy(a[5] - '1', a[7] - '1');
        } else if (!strncmp(a, "reset ", 6) && a[6] >= '1' && a[6] <= '4' && !a[7]) {
            r = profile_reset(a[6] - '1');
        } else if (!strncmp(a, "drop ", 5) && a[5] >= '1' && a[5] <= '4' && !a[6]) {
            r = profile_drop(a[5] - '1');
        } else {
            cdc_fmt("error usage: profile [json] | profile 1..4 | profile name N TEXT | profile copy A B | profile "
                    "reset N | profile drop N\r\n");
            return;
        }
        cdc_puts(r ? "error flash write failed\r\n" : "ok\r\n");
    } else if (!strncmp(line, "remap ", 6) || !strncmp(line, "fnmap ", 6)) {
        /* remap NAME KEY|CODE|default: the key sends another code; fnmap: the same with Fn held */
        bool fnl = line[0] == 'f';
        char nm[16];
        const char *a = take_word(line + 6, nm);
        int k = akey_from_name(nm);
        const char *v = *a == ' ' ? a + 1 : "";
        int code = !strcmp(v, "default") ? 0 : !fnl && !strcmp(v, "fn") ? (int)REMAP_FN : !strncmp(v, "macro ", 6) && fnl ? (int)MACRO_FN + (v[6] - '0') * (v[7] ? 10 : 1) + (v[7] ? v[7] - '0' : 0) : code_of_name(v);
        if (code > (int)MACRO_FN + MACROS - 1 && code != 0 && !strncmp(v, "macro ", 6))
            code = -1;
        if (k < 0 || code < 0 || !*v) {
            cdc_fmt("error usage: remap NAME KEY|0xCODE|fn|default, fnmap NAME KEY|0xCODE|macro N|default\r\n");
            return;
        }
        (fnl ? settings.fnmap : settings.remap)[k] = (uint8_t)code;
        if (!fnl && code == (int)REMAP_FN)
            settings.adv[k].type = ADV_NONE; /* an Fn key has no advanced role */
        if (fnl && code)
            settings.act[1][k] = ACT_NONE; /* a code or macro instead of a function on the Fn layer */
        int kept = actions_keep_connections(); /* a remap can take away the last E (Bluetooth 1) ... */
        if (settings_save()) {
            cdc_fmt("error flash write failed\r\n");
        } else {
            cdc_fmt("ok saved");
            actions_put_kept(kept);
            cdc_fmt("\r\n");
        }
    } else if (!strcmp(line, "adv json")) {
        /* the keys with an advanced role: [[name,type,a,b,ms10,c0,c1,c2,c3,m0,m1,m2,m3],..] */
        cdc_fmt("{\"adv\":[");
        bool first = true;
        for (int k = 0; k < AKEYS; k++) {
            const struct adv_key *v = &settings.adv[k];
            if (v->type == ADV_NONE)
                continue;
            cdc_fmt("%s[\"%-s\",%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u]", first ? "" : ",", akey_name(k), v->type, v->a, v->b,
                    v->ms10, v->code[0], v->code[1], v->code[2], v->code[3], v->mask[0], v->mask[1], v->mask[2],
                    v->mask[3]);
            first = false;
        }
        cdc_fmt("]}\r\nok\r\n");
    } else if (!strncmp(line, "adv ", 4)) {
        /* adv NAME off | mt TAP HOLD [MS] | toggle [KEY] | dks D1 D2 KEY:MASK [KEY:MASK ..]  (docs/15-advanced-keys.md) */
        char nm[16];
        const char *a = take_word(line + 4, nm);
        int k = akey_from_name(nm);
        const char *q = *a == ' ' ? a + 1 : "";
        struct adv_key v;
        memset(&v, 0, sizeof v);
        bool ok = k >= 0;
        char w[4][16];
        int nw = 0;
        while (ok && *q && nw < 4 + 1) { /* words after the type */
            while (*q == ' ')
                q++;
            if (!*q)
                break;
            if (nw == 4)
                break;
            int j = 0;
            while (*q && *q != ' ' && j < 15)
                w[nw][j++] = *q++;
            w[nw][j] = 0;
            nw++;
        }
        const char *rest = q; /* DKS bindings after four words */
        if (!ok || !nw) {
            ok = false;
        } else if (!strcmp(w[0], "off")) {
            v.type = ADV_NONE;
        } else if (!strcmp(w[0], "mt") && nw >= 3) {
            int t = code_of_name(w[1]), h = code_of_name(w[2]);
            uint32_t ms = 0;
            if (nw >= 4)
                take_num(w[3], &ms);
            ok = t > 0 && h > 0 && ms <= 2550u;
            v.type = ADV_MODTAP;
            v.a = (uint8_t)(t > 0 ? t : 0);
            v.b = (uint8_t)(h > 0 ? h : 0);
            v.ms10 = (uint8_t)(ms / 10u);
        } else if (!strcmp(w[0], "macro") && nw >= 2) { /* adv NAME macro N [once|toggle|hold] */
            int m = w[1][0] - '0';
            if (w[1][1] >= '0' && w[1][1] <= '9')
                m = m * 10 + w[1][1] - '0';
            ok = m >= 0 && m < MACROS;
            v.type = ADV_MACRO;
            v.a = (uint8_t)m;
            v.b = nw >= 3 && w[2][0] == 't' ? MACRO_TOGGLE : nw >= 3 && w[2][0] == 'h' ? MACRO_HOLD : MACRO_ONCE;
        } else if (!strcmp(w[0], "toggle")) {
            int t = nw >= 2 ? code_of_name(w[1]) : 0;
            ok = t >= 0;
            v.type = ADV_TOGGLE;
            v.a = (uint8_t)(t > 0 ? t : 0);
        } else if (!strcmp(w[0], "dks") && nw >= 4) {
            uint32_t d1 = 0, d2 = 0;
            ok = parse_mm(w[1], &d1) > 0 && parse_mm(w[2], &d2) > 0 && d1 >= 300u && d2 > d1 + 300u && d2 <= 3550u;
            v.type = ADV_DKS;
            v.a = (uint8_t)((d1 + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
            v.b = (uint8_t)((d2 + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
            /* w[3] is the first binding, the rest follow in `rest` */
            char bind[4][24];
            int nb = 0;
            strcpy(bind[nb++], w[3]);
            while (*rest && nb < 4) {
                while (*rest == ' ')
                    rest++;
                if (!*rest)
                    break;
                int j = 0;
                while (*rest && *rest != ' ' && j < 23)
                    bind[nb][j++] = *rest++;
                bind[nb][j] = 0;
                nb++;
            }
            for (int b = 0; b < nb && ok; b++) {
                char *colon = strchr(bind[b], ':');
                if (!colon) {
                    ok = false;
                    break;
                }
                *colon = 0;
                int code = code_of_name(bind[b]);
                uint32_t m = 0;
                for (const char *d = colon + 1; *d; d++) { /* the mask: 0x.. or decimal */
                    if (d == colon + 1 && d[0] == '0' && d[1] == 'x') {
                        d++;
                        continue;
                    }
                    int x = *d >= '0' && *d <= '9' ? *d - '0' : (*d | 32) >= 'a' && (*d | 32) <= 'f' ? (*d | 32) - 'a' + 10 : -1;
                    if (x < 0) {
                        ok = false;
                        break;
                    }
                    m = (colon[1] == '0' && colon[2] == 'x') ? m * 16u + (uint32_t)x : m * 10u + (uint32_t)x;
                }
                ok = ok && code > 0 && m > 0 && m < 128u;
                v.code[b] = (uint8_t)(code > 0 ? code : 0);
                v.mask[b] = (uint8_t)m;
            }
        } else {
            ok = false;
        }
        if (!ok) {
            cdc_fmt("error usage: adv NAME off | mt TAP HOLD [MS] | toggle [KEY] | dks D1 D2 KEY:MASK [KEY:MASK..] "
                    "(mask bits: 0 tap@1, 1 hold 1-2, 2 tap@2, 3 hold 2-3, 4 tap@3, 5 hold 3-4, 6 tap@4)\r\n");
            return;
        }
        settings.adv[k] = v;
        adv_reset();
        cdc_puts(settings_save() ? "error flash write failed\r\n" : "ok saved\r\n");
    } else if (!strncmp(line, "act ", 4)) { /* functions on keys (actions.c) */
        actions_command(line + 4);
    } else if (!strncmp(line, "swap ", 5)) { /* two keys trade places like keycaps (actions.c) */
        swap_command(line + 5);
    } else if ((a = args_of(line, "layout")) != 0) {
        layout_command(a);
    } else if (!strcmp(line, "safe") || !strcmp(line, "safe off") || !strcmp(line, "safe on")) {
        if (line[4]) { /* safe on: as if Fn was held at power-up (tests); safe off: back to the saved layout */
            keyboard_safe = line[6] == 'n';
            adv_reset();
        }
        if (keyboard_safe)
            cdc_fmt("safe 1: everything as from the factory until `safe off` or a restart\r\nok\r\n");
        else
            cdc_fmt("safe 0\r\nok\r\n");
    } else if (!strcmp(line, "os") || !strcmp(line, "os mac") || !strcmp(line, "os win")) { /* = Fn+O held 3 s */
        if (line[2]) {
            settings.locks = (uint8_t)(line[3] == 'm' ? settings.locks | LOCK_MAC : settings.locks & ~LOCK_MAC);
            settings.frow = line[3] == 'm'; /* the top row follows: media on a Mac, F1..F12 on Windows */
            settings_save();
        }
        if (settings.locks & LOCK_MAC)
            cdc_fmt("os mac (this profile): Option and Command where a Mac has them\r\nok\r\n");
        else
            cdc_fmt("os win (this profile)\r\nok\r\n");
    } else if ((a = args_of(line, "macro")) != 0) { /* macros (macro.c) */
        macro_command(a);
    } else if (!strcmp(line, "usb") || !strcmp(line, "usb serial on") || !strcmp(line, "usb serial off")) {
        if (line[3]) { /* the console port: hiding it from here means the HID console (keytrace, fun68_hidcon) to undo */
            settings.locks = (uint8_t)(line[12] == 'f' ? settings.locks | LOCK_NO_SERIAL : settings.locks & ~LOCK_NO_SERIAL);
            settings_save();
        }
        static const char part[] = " serial\0 gamepad\0 midi\0 mouse\0 media\0";
        uint8_t want = usb_parts_wanted();
        cdc_fmt("usb now:");
        for (int i = 0; i < 5; i++)
            if (usb_parts & (1u << i))
                cdc_puts(word_at(part, i));
        cdc_fmt("; reachable:");
        for (int i = 0; i < 5; i++)
            if (want & (1u << i))
                cdc_puts(word_at(part, i));
        if (want != usb_parts)
            cdc_fmt(" (connecting again in a moment)");
        cdc_fmt("\r\nok\r\n");
    } else if ((a = args_of(line, "fx")) != 0) { /* lighting (light.c) */
        light_command(a);
    } else if (!strcmp(line, "vlog")) { /* what the host sent to the vendor interface lately (the MonsGeek driver) */
        extern uint8_t vendor_log[32][2];
        extern uint32_t vendor_log_n, vendor_gets;
        cdc_fmt("vendor SETs %u, GETs %u, last:", vendor_log_n, vendor_gets);
        for (uint32_t i = vendor_log_n > 32u ? vendor_log_n - 32u : 0; i < vendor_log_n; i++) {
            cdc_fmt(" %02X/%02X", vendor_log[i % 32u][0], vendor_log[i % 32u][1]);
        }
        extern uint8_t usb_req_log[16][4];
        extern uint32_t usb_req_n;
        cdc_fmt("\r\nHID requests %u:", usb_req_n);
        for (uint32_t i = usb_req_n > 16u ? usb_req_n - 16u : 0; i < usb_req_n; i++) {
            const uint8_t *e = usb_req_log[i % 16u];
            char d[2] = {(char)e[0], 0};
            cdc_fmt(" %s%ut%u#%u", d, e[1], e[2], e[3]);
        }
        cdc_fmt("\r\nok\r\n");
    } else if (!strncmp(line, "sim ", 4)) {
        /* the virtual finger: sim on | sim host (types for real) | sim off | sim NAME UM [MS] (tools/sim_test.py,
         * tools/air_test.py) */
        const char *a = line + 4;
        if (!strcmp(a, "on") || !strcmp(a, "host") || !strcmp(a, "off")) {
            keyboard_sim_host = a[0] == 'h';
            keyboard_sim_on(a[1] != 'f');
            cdc_fmt("ok\r\n");
            return;
        }
        char nm[16];
        a = take_word(a, nm);
        uint32_t um = 0, ms = 0;
        const char *q = a;
        while (*q == ' ')
            q++;
        q = take_num(q, &um);
        while (*q == ' ')
            q++;
        q = take_num(q, &ms);
        int k = akey_from_name(nm);
        if (!keyboard_sim || k < 0) {
            cdc_fmt("error usage: sim on|host|off | sim NAME UM [MS] (after sim on)\r\n");
            return;
        }
        keyboard_sim_key(k, um, ms);
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "cfg json")) {
        cfg_json();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "name")) {
        list_names();
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "name ", 5)) {
        int ch = channel_arg(line + 5);
        const char *text = line[6] ? line + 7 : "";
        if (ch < 0 || line[6] != ' ' || !*text) {
            cdc_fmt("error usage: name 1..3 <text> | name 1..3 default\r\n");
            return;
        }
        if (!strcmp(text, "default")) {
            settings.bt_name[ch][0] = 0;
        } else if (settings_name_valid(text)) {
            memset(settings.bt_name[ch], 0, sizeof settings.bt_name[ch]);
            memcpy(settings.bt_name[ch], text, strlen(text));
        } else {
            cdc_fmt("error name must be 1..20 bytes of printable UTF-8 (a Cyrillic letter takes 2)\r\n");
            return;
        }
        int rc = settings_save();
        if (rc) {
            cdc_fmt("error flash write failed %u\r\n", (uint32_t)-rc);
            return;
        }
        list_names();
        cdc_fmt("ok saved; the radio takes it at the next pairing (pair %u or hold Fn+E/R/T 3 s)\r\n",
                (uint32_t)ch + 1);
    } else if (!strncmp(line, "pair ", 5) && channel_arg(line + 5) >= 0 && !line[6]) {
        start_pairing((uint8_t)channel_arg(line + 5));
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "mode ", 5)) {
        const char *a = line + 5;
        int m = !strcmp(a, "usb") ? RADIO_MODE_USB : !strcmp(a, "dongle") ? RADIO_MODE_24G : channel_arg(a);
        if (m < 0 || (m <= RADIO_MODE_BT3 && a[1])) {
            cdc_fmt("error usage: mode usb|1|2|3|dongle\r\n");
            return;
        }
        set_mode((uint8_t)m, true);
        event("console", (uint8_t)m);
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "cable")) {
        uint32_t in = gpio_read(GPIOC);
        cdc_fmt("PC13 %u%s, PC14 %u, USB %s%s, last wireless channel %s\r\nok\r\n", (in & CABLE_PIN) ? 1 : 0,
                cable ? " = cable in" : " = on battery", (in & CHARGE_PIN) ? 1 : 0,
                tud_mounted() ? "configured" : "not configured", tud_suspended() ? ", suspended" : "",
                mode_name(settings.radio_mode));
    } else if (!strcmp(line, "power")) {
        cdc_fmt("%s%s, scans/s %u%s", pwr_name(pwr), pwr_auto ? " (auto)" : " (forced)", scans_per_s,
                sensors_background_on() ? " (background, sensor frames/s " : "");
        if (sensors_background_on()) {
            cdc_fmt("%u)", frames_per_s);
        }
        cdc_fmt(", one scan %u us, LEDs %s, sleep after %u s idle\r\nok\r\n", sensors_last_scan_cycles() / 216u,
                leds_wanted() ? "on" : "off", sleep_after_ms / 1000u);
    } else if (!strncmp(line, "power ", 6)) {
        const char *a = line + 6;
        int p = !strcmp(a, "perf") ? PWR_PERF : !strcmp(a, "eco") ? PWR_ECO : !strcmp(a, "sleep") ? PWR_SLEEP
              : !strcmp(a, "halt") ? PWR_HALT : !strcmp(a, "spin") ? PWR_SPIN : !strcmp(a, "auto") ? 99 : -1;
        if (p < 0) {
            cdc_fmt("error usage: power perf|eco|sleep|halt|spin|auto\r\n");
            return;
        }
        pwr_auto = p == 99;
        if (!pwr_auto)
            set_power((uint8_t)p);
        last_activity = fw_millis();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "leds on") || !strcmp(line, "leds off") || !strcmp(line, "leds white") ||
               !strcmp(line, "leds force")) {
        bool was = leds_supply();
        leds_bench_off = line[6] == 'f';
        leds_bench_white = line[5] == 'w' || line[5] == 'f';
        leds_bench_force = line[5] == 'f';  /* white and kept on: a known load above the telemetry floor */
        if (leds_supply() != was)
            leds_power(leds_supply());
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "detach ", 7)) {
        /* bench: leave the bus (pull-up off, PHY powered down) for N s in a profile, then come back. The keyboard
         * still runs from the cable, so the port telemetry shows the draw without USB, close to battery use */
        const char *a = line + 7;
        uint32_t secs = 0;
        a = take_num(a, &secs);
        while (*a == ' ')
            a++;
        int p = !strcmp(a, "perf") ? PWR_PERF : !strcmp(a, "eco") ? PWR_ECO : !strcmp(a, "sleep") ? PWR_SLEEP
              : !strcmp(a, "halt") ? PWR_HALT : !strcmp(a, "spin") ? PWR_SPIN : -1;
        if (!secs || secs > 600u || p < 0) {
            cdc_fmt("error usage: detach 1..600 perf|eco|sleep|halt|spin\r\n");
            return;
        }
        cdc_fmt("ok detaching\r\n");
        cdc_flush();
        for (uint32_t t0 = fw_millis(); fw_millis() - t0 < 50u;)
            fw_poll();
        detach_until = fw_millis() + secs * 1000u;
        detach_profile = (uint8_t)p;
        detach_pending = true;
    } else if (!strncmp(line, "jiggle ", 7)) {
        /* link test: mouse moves +1/-1 px over the radio as fast as `gap` us allows for N s; the host counts the
         * events (tools/event_rate.swift). The cursor ends where it was. */
        uint32_t secs = 0, gap = 0;
        const char *a = line + 7;
        a = take_num(a, &secs);
        while (*a == ' ')
            a++;
        a = take_num(a, &gap);
        if (radio_mode() == RADIO_MODE_USB || !secs || secs > 60u || gap < 100u) {
            cdc_fmt("error usage (radio mode only): jiggle 1..60 <gap_us >= 100>\r\n");
            return;
        }
        uint32_t sent = 0, t0 = fw_millis();
        int16_t dx = 1;
        while (fw_millis() - t0 < secs * 1000u) {
            fw_poll();
            radio_task();
            if (radio_send_mouse(0, dx, 0, 0, gap)) {
                sent++;
                dx = (int16_t)-dx;
            }
        }
        if (dx < 0) /* odd count: one more back so the cursor ends where it started */
            for (uint32_t t1 = fw_millis(); fw_millis() - t1 < 100u && !radio_send_mouse(0, -1, 0, 0, gap);)
                fw_poll();
        cdc_fmt("frames to the radio: %u in %u s = %u per second\r\nok\r\n", sent, secs, sent / secs);
    } else if (!strncmp(line, "bright ", 7)) {
        uint32_t v;
        take_num(line + 7, &v);
        ui_bright = (uint8_t)(v > 255u ? 255u : v);
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "ecoclk 216") || !strcmp(line, "ecoclk 8")) {
        eco_slow_clock = line[7] == '8';
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "sleepclk 216") || !strcmp(line, "sleepclk 8")) {
        sleep_slow_clock = line[9] == '8';
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "ecohz ", 6)) {
        uint32_t v;
        take_num(line + 6, &v);
        if (!strcmp(line + 6, "auto")) {
            eco_forced_hz = false;
            cdc_fmt("ok\r\n");
            return;
        }
        if (v != 1000u && v != 500u && v != 250u && v != 125u) {
            cdc_fmt("error usage: ecohz 1000|500|250|125\r\n");
            return;
        }
        eco_period_ms = 1000u / v;
        eco_forced_hz = true;
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "sleepafter ", 11)) {
        uint32_t v;
        take_num(line + 11, &v);
        if (v > 65535u)
            v = 65535u;
        sleep_after_ms = v * 1000u;
        last_activity = fw_millis();
        settings.sleep_after_s = (uint16_t)(v ? v : 65535u); /* 0 in flash means the default: store "never" as max */
        if (v == 300u)
            settings.sleep_after_s = 0;
        cdc_puts(settings_save() ? "error flash write failed\r\n" : "ok saved\r\n");
    } else if (!strcmp(line, "battery")) {
        uint32_t in = gpio_read(GPIOC);
        cdc_fmt("battery slot %u, 8-sample avg %u -> %u %%, reported %u %%, PC14 %u%s\r\nother empty slots: 3/12 %u, "
                "4/1 %u, 5/3 %u, 5/5 %u, 5/7 %u, 5/8 %u\r\nok\r\n", keyboard_raw(BAT_GROUP, BAT_POS), battery_avg(),
                battery_percent(battery_avg()), bat_pct, (in & CHARGE_PIN) ? 1 : 0,
                cable ? ", cable in" : ", on battery", keyboard_raw(2, 12), keyboard_raw(3, 1), keyboard_raw(4, 3),
                keyboard_raw(4, 5), keyboard_raw(4, 7), keyboard_raw(4, 8));
    } else if (!strcmp(line, "rate")) {
        if (radio_mode() != RADIO_MODE_USB || !tud_mounted() || tud_suspended()) {
            cdc_fmt("error rate: only in USB mode with the computer awake\r\n");
            return;
        }
        /* empty reports for 1 s: the endpoint is free again only after the host has polled it, so the count is the
         * polling rate the host really gives us. Keys are not scanned meanwhile. */
        static const uint8_t none[6] = {0};
        uint32_t n = 0, t0 = fw_millis();
        while (fw_millis() - t0 < 1000u) {
            fw_poll();
            if (tud_hid_n_ready(0) && tud_hid_n_keyboard_report(0, 0, 0, none))
                n++;
        }
        cdc_fmt("USB keyboard reports taken by the host: %u per second; sensor scans: %u per second (%s)\r\nok\r\n", n,
                scans_per_s, pwr_name(pwr));
    } else if (!strcmp(line, "taps on") || !strcmp(line, "taps off")) {
        keyboard_timing = line[6] == 'n';
        if (keyboard_timing)
            keyboard_reset_taps();
        if (keyboard_timing)
            cdc_fmt("tap timing on: presses are measured, not typed\r\n");
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "taps")) {
        keyboard_print_taps();
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "key ", 4)) {
        key_command(line + 4);
    } else if ((a = args_of(line, "depth")) != 0) {
        depth_command(a);
    } else if (!strcmp(line, "pad") || !strcmp(line, "pad test")) {
        if (line[3])
            aout_pad_test();
        cdc_fmt("gamepad:");
        for (int i = 0; i < 6; i++) {
            cdc_fmt(" %s %d", word_at("LX\0LY\0RX\0RY\0LT\0RT\0", i), aout_pad_axes[i]);
        }
        cdc_fmt("; reports sent %u, endpoint busy %u, failed %u\r\nok\r\n", aout_pad_sent, aout_pad_busy,
                aout_pad_fail);
    } else if ((a = args_of(line, "demo")) != 0) {
        demo_command(a);
    } else if ((a = args_of(line, "predict")) != 0) {
        predict_command(a);
    } else if ((a = args_of(line, "cheat")) != 0) {
        text_command(a);
    } else if ((a = args_of(line, "game")) != 0) {
        uint8_t b = settings.game;
        if (!strcmp(a, "on"))
            b |= GAME_ON;
        else if (!strcmp(a, "off"))
            b &= (uint8_t)~GAME_ON;
        else if (!strcmp(a, "socd last"))
            b &= (uint8_t)~(GAME_SOCD_NEUTRAL | GAME_SOCD_OFF | GAME_SOCD_DEEP);
        else if (!strcmp(a, "socd deep"))
            b = (uint8_t)((b & ~(GAME_SOCD_NEUTRAL | GAME_SOCD_OFF)) | GAME_SOCD_DEEP);
        else if (!strcmp(a, "socd neutral"))
            b = (uint8_t)((b & ~(GAME_SOCD_OFF | GAME_SOCD_DEEP)) | GAME_SOCD_NEUTRAL);
        else if (!strcmp(a, "socd off"))
            b |= GAME_SOCD_OFF;
        else if (!strcmp(a, "reset"))
            game_reset_stats();
        else if (!strncmp(a, "first ", 6) || !strncmp(a, "rt ", 3) || !strncmp(a, "dz ", 3)) {
            uint32_t um;
            const char *v = a + (a[0] == 'f' ? 6 : 3);
            if (!parse_mm(v, &um) || um < 20u || um > 3400u) {
                cdc_fmt("error usage: game first 0.3..3.4 | game rt 0.02..2.0 | game dz 0.0..1.0 (mm)\r\n");
                return;
            }
            uint8_t u = (uint8_t)((um + KEY_UNIT_UM / 2) / KEY_UNIT_UM);
            if (a[0] == 'f')
                settings.game_first = u;
            else if (a[0] == 'r')
                settings.game_rt = u;
            else
                settings.rt_dz = u;
            game_refresh();
            settings_save();
        }
        else if (!strcmp(a, "log")) { /* the last rapid trigger changes: time, key, press / release, depth, from */
            uint32_t n = rt_log_n < RT_LOG ? rt_log_n : RT_LOG;
            for (uint32_t i = rt_log_n - n; i < rt_log_n; i++) {
                const struct rt_event *e = &rt_log[i % RT_LOG];
                cdc_fmt("%u ms %s%s%.2u mm%s%.2u mm\r\n", e->ms, akey_name(e->k),
                        e->down ? " press at " : " release at ", e->um / 10u,
                        e->down ? ", from top " : ", from bottom ", e->from / 10u);
                if ((i & 7u) == 7u)
                    cdc_flush();
            }
            cdc_fmt("ok\r\n");
            return;
        }
        else if (*a) {
            cdc_fmt("error usage: game [on|off|socd last|socd deep|socd neutral|socd off|reset|log]\r\n");
            return;
        }
        if (b != settings.game)
            game_set(b);
        {
            cdc_fmt("%s%.2u mm, then rapid trigger %.2u mm, no release in the last %.2u mm; SOCD ",
                    game_on() ? "game mode on: W A S D Space and the arrows press at " : "game mode off (Fn+G); when on: press at ",
                    (settings.game_first ? settings.game_first * KEY_UNIT_UM : RT_FIRST_UM) / 10u,
                    ((settings.game_rt ? settings.game_rt : GAME_RT_UNITS) * KEY_UNIT_UM) / 10u,
                    (settings.rt_dz ? settings.rt_dz * KEY_UNIT_UM : RT_BOTTOM_DZ_UM) / 10u);
        }
        cdc_fmt("%s\r\n",
                settings.game & GAME_SOCD_OFF ? "off" : settings.game & GAME_SOCD_NEUTRAL ? "neutral" : settings.game & GAME_SOCD_DEEP ? "the deeper wins" : "last wins");
        game_print();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "latency")) {
        lat_print();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "stats") || !strcmp(line, "stats reset")) {
        if (line[5])
            typing_reset();
        typing_print();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "stats save")) { /* to flash now (it also saves itself every 10 min, before sleep and
                                                 before the bootloader) */
        int r = typing_save();
        cdc_puts(r ? "error flash write failed\r\n" : "ok\r\n");
    } else if (!strcmp(line, "stats json")) {
        typing_json();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "stream on") || !strcmp(line, "stream off")) {
        typing_stream = line[8] == 'n';
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "light ", 6)) {
        /* light clear | light off | light [only] NAME|all R G B: the app paints keys (demo host) */
        const char *a = line + 6;
        bool only = !strncmp(a, "only ", 5);
        if (only)
            a += 5;
        if (!strcmp(a, "clear")) {
            demo_light_clear();
            cdc_fmt("ok\r\n");
            return;
        }
        if (!strcmp(a, "off")) {
            demo_light_clear();
            if (demo_get() == DEMO_HOST)
                demo_set(DEMO_OFF);
            cdc_fmt("ok\r\n");
            return;
        }
        char name[16];
        a = take_word(a, name);
        int k = strcmp(name, "all") ? akey_from_name(name) : -1;
        uint32_t rgb[3] = {0, 0, 0};
        const char *q = a;
        for (int j = 0; j < 3; j++) {
            while (*q == ' ')
                q++;
            q = take_num(q, &rgb[j]);
        }
        if (k < 0 && strcmp(name, "all")) {
            cdc_fmt("error usage: light clear|off | light [only] NAME|all R G B\r\n");
            return;
        }
        if (only)
            demo_light_clear();
        demo_light(k, (uint8_t)(rgb[0] > 255u ? 255u : rgb[0]), (uint8_t)(rgb[1] > 255u ? 255u : rgb[1]),
                   (uint8_t)(rgb[2] > 255u ? 255u : rgb[2]));
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "field")) {
        print_field();
        cdc_fmt("ok\r\n");
    } else if (!strncmp(line, "weigh cal ", 10)) {
        uint32_t g;
        take_num(line + 10, &g);
        if (!strcmp(line + 10, "reset")) {
            demo_weigh_cal_reset();
            if (demo_weigh_set_preload(0))
                cdc_fmt("error flash write failed\r\n");
            else
                cdc_fmt("ok preload back to 25 g (Akko)\r\n");
        } else {
            int r = demo_weigh_cal(g);
            if (r == 0)
                cdc_fmt("ok saved, placements in the fit %u; ", demo_weigh_cal_count());
            else if (r == -1)
                cdc_fmt("error nothing on the keys; ");
            else if (r == -2)
                cdc_fmt("error that is not a spring preload (10..60 g): on the case?; ");
            else
                cdc_fmt("error flash write failed; ");
            print_weight();
        }
    } else if (!strncmp(line, "weigh preload ", 14)) {
        uint32_t mg;
        if (!parse_mm(line + 14, &mg) || demo_weigh_set_preload(mg)) /* "32.75" -> 32750 mg, as mm -> um */
            cdc_fmt("error usage: weigh preload 10..60 (grams), 0 = Akko 25\r\n");
        else
            print_weight();
    } else if ((a = args_of(line, "weigh")) != 0) {
        print_weight();
        uint32_t secs = *a ? (uint32_t)(*a - '0') : 0;
        if (secs >= 1u && secs <= 9u) { /* then every 250 ms in the main loop, the keyboard keeps running */
            weigh_until = fw_millis() + secs * 1000u;
            weigh_next = fw_millis() + 250u;
        }
        cdc_fmt("ok\r\n");
    } else if ((a = args_of(line, "cal")) != 0) {
        cal_command(a);
    } else if (!strcmp(line, "stockcal")) {
        /* the stock's own calibration, never erased by us: rest (0x08032000) and full press (0x08032800), 0xFC bytes =
         * 126 half-words each (its 21 x 6 table), valid when the page ends with 01 55 AA. Then our rest table. */
        static const uint32_t page[2] = {0x08032000u, 0x08032800u};
        for (int p = 0; p < 2; p++) {
            const volatile uint16_t *v = (const volatile uint16_t *)page[p];
            const volatile uint8_t *b = (const volatile uint8_t *)page[p];
            cdc_puts(p ? "stock press:" : "stock rest:");
            for (int i = 0; i < 126; i++) {
                cdc_fmt(" %u", v[i]);
            }
            cdc_fmt("\r\nmarker %02X%02X%02X\r\n", b[0x7FD], b[0x7FE], b[0x7FF]);
            fw_poll();
        }
        /* the stock's switch type per key: 0x08033000, its 21 x 6 table of bytes (0x7E), 'U' 0xAA at 0xFE..0xFF
         * (code @0x0800FC6C: the type picks one of the travel tables at 0x08019FEA + n x 0x1000) */
        const volatile uint8_t *sw = (const volatile uint8_t *)0x08033000u;
        cdc_fmt("stock switch:");
        for (int i = 0; i < 0x7E; i++) {
            cdc_fmt(" %u", sw[i]);
        }
        cdc_fmt("\r\nmarker %02X%02X\r\n", sw[0xFE], sw[0xFF]);
        fw_poll();
        cdc_fmt("our rest:");
        for (int g = 0; g < 5; g++)
            for (int c = 0; c < 15; c++) {
                cdc_fmt(" %u", keyboard_rest(g, c));
            }
        cdc_fmt("\r\nok\r\n");
    } else if (!strcmp(line, "keys")) {
        keyboard_print_state();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(line, "events")) {
        print_events();
        cdc_fmt("ok\r\n");
    } else if (line[0]) {
        cdc_fmt("error commands: name, name 1..3 <text>, name 1..3 default, pair 1..3, mode usb|1|2|3|dongle, cable, "
                "events, keys, power, battery, rate, leds, sleepafter\r\n");
    }
}

static void console_task(void)
{
    static char line[96];
    static uint32_t n;
    while (tud_cdc_available()) {
        int32_t ch = tud_cdc_read_char();
        if (ch == '\r' || ch == '\n') {
            if (!n)
                continue;
            while (n && line[n - 1] == ' ')
                n--;
            line[n] = 0;
            cdc_fmt("\r\n");
            command(line);
            n = 0;
        } else if (ch == 0x7F || ch == 0x08) {
            if (n) {
                n--;
                cdc_fmt("\b \b");
            }
        } else if (ch >= 0x20 && n < sizeof line - 1) {
            line[n++] = (char)ch;
            char echo[2] = {(char)ch, 0};
            cdc_puts(echo);
        }
    }
}

/* console input from a host polling over HID (src/aircon.c): the same commands, no echo */
static void aircon_task(void)
{
    static char line[256];
    static uint32_t n;
    int ch;
    while ((ch = aircon_getc()) >= 0) {
        if (ch == '\r' || ch == '\n') {
            if (!n)
                continue;
            line[n] = 0;
            command(line);
            n = 0;
        } else if (ch >= 0x20 && n < sizeof line - 1) {
            line[n++] = (char)ch;
        }
    }
}

static int led_of_code(uint8_t code) /* the key that types this code now: the Fn map follows moved keycaps */
{
    for (int k = 0; k < AKEYS; k++)
        if (keymap_code(k) == code && ledmap_fun68[akey_group(k)][akey_pos(k)] != 0xFF)
            return ledmap_fun68[akey_group(k)][akey_pos(k)];
    return -1;
}


/* an indicator over an effect: the effects run the LEDs at full brightness and scale themselves, an indicator at
 * full 255 would glare, so it takes our own screens' brightness */
static void ind(int led, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t k = leds_brightness == 255u ? ui_bright + 1u : 256u;
    if (led >= 0)
        leds_set(led, (uint8_t)(r * k >> 8), (uint8_t)(g * k >> 8), (uint8_t)(b * k >> 8));
}

static int led_of_action(int a) /* the LED of the key that holds this function, -1 if none */
{
    int k = action_key_of(a);
    int led = k >= 0 ? ledmap_fun68[akey_group(k)][akey_pos(k)] : 0xFF;
    return led == 0xFF ? -1 : led;
}

static void mode_key_light(uint8_t m, uint8_t v) /* Bluetooth blue, 2.4 GHz green, cable white: on its key */
{
    static const uint8_t act_of_mode[7] = {ACT_BT1, ACT_BT2, ACT_BT3, ACT_NONE, ACT_NONE, ACT_DONGLE, ACT_USB};
    int k = action_key_of(act_of_mode[m <= 6 ? m : 6]);
    int led = k >= 0 ? ledmap_fun68[akey_group(k)][akey_pos(k)] : -1;
    uint8_t r = m == RADIO_MODE_USB ? v : 0, g = (m == RADIO_MODE_24G || m == RADIO_MODE_USB) ? v : 0;
    ind(led == 0xFF ? -1 : led, r, g, m == RADIO_MODE_24G ? 0 : v);
}

/* Fn held: every key lights in the colour of what Fn+it does now (actions.h), the user's own Fn keys orange */
static void fn_map(void)
{
    static const uint8_t col[ACT_COUNT][3] = {
        [ACT_BT1] = {0, 0, 120}, [ACT_BT2] = {0, 0, 120}, [ACT_BT3] = {0, 0, 120}, [ACT_DONGLE] = {0, 120, 0},
        [ACT_USB] = {120, 120, 120}, [ACT_PROFILE1] = {0, 60, 70}, [ACT_PROFILE2] = {0, 60, 70},
        [ACT_PROFILE3] = {0, 60, 70}, [ACT_PROFILE4] = {0, 60, 70}, [ACT_BATTERY] = {200, 160, 0},
        [ACT_BATTERY_HOLD] = {200, 160, 0}, [ACT_GAME] = {160, 0, 0}, [ACT_TUNE] = {120, 0, 200},
        [ACT_MACRO_REC] = {255, 0, 0}, [ACT_LIGHT_MENU] = {0, 200, 255}, [ACT_WINLOCK] = {90, 90, 90},
        [ACT_OS] = {0, 40, 120}, [ACT_LIGHTS] = {200, 200, 200}, [ACT_EFFECT_NEXT] = {200, 200, 200},
        [ACT_EFFECT_PREV] = {200, 200, 200}, [ACT_BRIGHT_UP] = {90, 90, 90}, [ACT_BRIGHT_DOWN] = {90, 90, 90},
        [ACT_SPEED_DOWN] = {200, 200, 200}, [ACT_SPEED_UP] = {200, 200, 200}, [ACT_COLOR] = {200, 200, 200},
        [ACT_VARIANT] = {200, 200, 200}, [ACT_REACT_PREV] = {0, 120, 160}, [ACT_REACT_NEXT] = {0, 120, 160},
        [ACT_DEPTH] = {60, 0, 60}, [ACT_MAGNET] = {60, 0, 60}, [ACT_SCALES] = {60, 0, 60}, [ACT_SNAKE] = {60, 0, 60},
        [ACT_PREDICT] = {200, 200, 200}, [ACT_HEAT] = {60, 0, 60}, [ACT_SOFT] = {60, 0, 60}, [ACT_HELLO] = {60, 0, 60},
        [ACT_TEXT_FIX] = {60, 160, 0}, [ACT_TEXT_BACK] = {60, 160, 0}, [ACT_MODE_LAYOUT] = {60, 160, 0},
        [ACT_MODE_CLIP] = {60, 160, 0}, [ACT_MODE_DQD] = {60, 160, 0}, [ACT_MODE_TACHYON] = {60, 160, 0},
        [ACT_MODE_ALL] = {60, 160, 0},
        [ACT_SCREEN_DOWN] = {0, 150, 90}, [ACT_SCREEN_UP] = {0, 150, 90}, [ACT_MISSION] = {0, 150, 90},
        [ACT_LAUNCHPAD] = {0, 150, 90}, [ACT_SPOTLIGHT] = {0, 150, 90}, [ACT_DICTATION] = {0, 150, 90},
        [ACT_PREV_TRACK] = {0, 150, 90}, [ACT_PLAY] = {0, 150, 90}, [ACT_NEXT_TRACK] = {0, 150, 90},
        [ACT_MUTE] = {0, 150, 90}, [ACT_VOL_DOWN] = {0, 150, 90}, [ACT_VOL_UP] = {0, 150, 90}, [ACT_FROW] = {0, 220, 140}};
    leds_fill(0, 0, 0);
    for (int k = 0; k < AKEYS; k++) {
        int led = ledmap_fun68[akey_group(k)][akey_pos(k)], a = action_fn(k);
        if (led == 0xFF || keyboard_key_is_fn(k))
            continue;
        uint8_t ec = keymap_code(k);
        bool on = (a == ACT_GAME && game_on()) || (a == ACT_WINLOCK && (settings.locks & LOCK_WIN)) ||
                  (a == ACT_LIGHTS && (settings.locks & LOCK_LIGHTS_OFF));
        if (a >= ACT_PROFILE1 && a <= ACT_PROFILE4 && a - ACT_PROFILE1 == settings.profile % PROFILES)
            ind(led, 40, 220, 255); /* the active profile */
        else if (on)
            ind(led, 255, 0, 0);
        else if (a == ACT_OS && (settings.locks & LOCK_MAC))
            ind(led, 200, 200, 200);
        else if (a > ACT_OFF)
            ind(led, col[a][0], col[a][1], col[a][2]);
        else if (!keyboard_safe && !settings.act[1][k] && settings.fnmap[k])
            ind(led, 255, 110, 0); /* the user's own code or macro */
        else if (a == ACT_NONE && !settings.act[1][k] && ((ec >= HID_KEY_1 && ec <= HID_KEY_0) || ec == HID_KEY_MINUS || ec == HID_KEY_EQUAL))
            ind(led, 25, 25, 25); /* F1..F12 */
    }
    mode_key_light(radio_mode(), 255);
}

static void render(uint32_t now)
{
    leds_brightness = ui_bright;
    leds_balanced = !(settings.light.over & FXV_RAW);
    if (leds_bench_white) { /* bench: the whole keyboard white at the current brightness */
        leds_fill(255, 255, 255);
        return;
    }
    if (tune_on) {
        if (now - tune_seen > 60000u)
            tune_leave(); /* forgotten: save and go back to normal after a minute */
        leds_fill(3, 3, 6);
        if (tune_k >= 0) {
            int sel = ledmap_fun68[akey_group(tune_k)][akey_pos(tune_k)];
            if (sel != 0xFF)
                leds_set(sel, 255, 255, 255);
            uint32_t act = actuation_point_um(tune_k), um = akey_v_um[tune_k];
            for (uint32_t i = 0; i < 10u; i++) { /* 1..0 = 0.36 .. 3.6 mm */
                int led = ledmap_fun68[0][1 + i];
                uint32_t top = (i + 1u) * 360u;
                if (um >= top - 180u && um < top + 180u)
                    leds_set(led, 0, 255, 60);       /* where the key is now */
                else if (act >= top - 180u && act < top + 180u)
                    leds_set(led, 40, 120, 255);     /* its actuation point */
                else if (top < act)
                    leds_set(led, 6, 14, 40);
            }
        } else {
            for (int i = 0; i < 10; i++) /* waiting for a key: the row breathes */
                leds_set(ledmap_fun68[0][1 + i], 0, (uint8_t)(20 + 20 * ((now / 300u + (uint32_t)i) & 1u)), 40);
        }
        return;
    }
    if ((int32_t)(now - profile_flash_until) < 0) { /* profile switched: 1..4 dim, the active one bright */
        leds_fill(0, 0, 0);
        for (int i = 0; i < PROFILES; i++) {
            int led = ledmap_fun68[0][1 + i];
            if (i == settings.profile)
                leds_set(led, 40, 200, 255);
            else
                leds_set(led, 12, 12, 16);
        }
        return;
    }
    if ((int32_t)(now - gauge_until) < 0 || gauge_hold) { /* battery: 1..0, as the stock (FUN_08015F88): (pct+5)/10
                                                           keys, 1-2 red, 3-4 yellow, 5-10 green */
        leds_fill(0, 0, 0);
        uint32_t lit = (bat_pct + 5u) / 10u;
        for (uint32_t i = 0; i < 10u; i++) {
            int led = ledmap_fun68[0][1 + i];
            if (i < lit)
                leds_set(led, lit <= 4u ? 255 : 0, lit <= 2u ? 0 : 255, 0);
        }
        if (cable && (now / 400u) & 1u) /* on the cable: the last lit key blinks */
            leds_set(ledmap_fun68[0][lit ? lit : 1], 0, 0, 0);
        return;
    }
    bool fx = false;
    if (demo_get() != DEMO_OFF) {
        demo_render(now);
    } else {
        fx = light_on() && !(!cable && bat_pct && bat_pct <= 20u); /* the stock blanks the effects at 20 % */
        if (fx) { /* an effect (light.c) */
            leds_brightness = 255;
            light_render(now);
        } else {
            leds_fill(0, 0, 0);
        }
    }
    bool busy = (fx && settings.light.effect) || demo_get() != DEMO_OFF; /* lit: the indicators only with news */
    if (light_menu_on()) { /* the lighting menu over the running effect */
        light_menu_draw(ind, now);
        return;
    }
    if (keyboard_safe) { /* safe mode: three orange flashes, then the printed Fn breathes orange */
        if ((int32_t)(safe_flash_until - now) > 0 && ((safe_flash_until - now) / 250u) & 1u)
            leds_fill(255, 80, 0);
        int fk = akey_from_name("Fn");
        uint32_t br = (now / 8u) % 256u;
        br = br < 128u ? br * 2u : (255u - br) * 2u;
        if (fk >= 0)
            ind(ledmap_fun68[akey_group(fk)][akey_pos(fk)], (uint8_t)(255u * br / 255u), (uint8_t)(70u * br / 255u), 0);
    }
    uint32_t hold_from = mac_hold_at ? mac_hold_at : held_g >= 0 && !held_paired && held_mode != RADIO_MODE_USB ? held_at : 0;
    int32_t held_ms = hold_from ? (int32_t)(now - hold_from) : 0;
    if (held_ms >= 250) { /* a 3 s hold (Fn+O, pairing): the number row fills, so the finger knows to stay - white
                             for a Mac to come, blue otherwise (31.12) */
        uint32_t lit = (uint32_t)held_ms * 12u / 3000u;
        bool white = mac_hold_at && !(settings.locks & LOCK_MAC);
        for (int i = 0; i < 12; i++)
            if (i < (int)lit)
                ind(ledmap_fun68[0][1 + i], white ? 220 : 0, white ? 220 : 70, 255);
            else
                ind(ledmap_fun68[0][1 + i], 12, 12, 12);
    } else if ((int32_t)(frow_shown_until - now) > 0) /* Fn+Esc: the number row green = media, white = F1..F12 */
        for (int i = 0; i < 12; i++)
            ind(ledmap_fun68[0][1 + i], settings.frow ? 0 : 200, settings.frow ? 200 : 200, settings.frow ? 120 : 200);
    if ((int32_t)(hint_shown_until - now) > 0) {
        bool on = settings.light.over & FXV_HINT;
        ind(led_of_action(ACT_PREDICT), on ? 0 : 40, on ? 140 : 40, on ? 255 : 40);
    }
    if ((int32_t)(mac_shown_until - now) > 0) /* Fn+O: Mac white, Windows blue, for 2 s */
        ind(led_of_action(ACT_OS), settings.locks & LOCK_MAC ? 255 : 0, settings.locks & LOCK_MAC ? 255 : 60, 255);
    if (macro_rec) { /* Fn+Q: recording - Q blinks red; choosing the key - Q white, keys with macros orange */
        if (macro_rec == REC_BIND)
            for (int k = 0; k < AKEYS; k++)
                if (settings.adv[k].type == ADV_MACRO)
                    ind(ledmap_fun68[akey_group(k)][akey_pos(k)], 255, 90, 0);
        bool on = (now / (macro_rec == REC_ON ? 400u : 150u)) & 1u;
        ind(led_of_action(ACT_MACRO_REC), on ? 255 : 30, macro_rec == REC_ON ? 0 : on ? 255 : 30, macro_rec == REC_ON ? 0 : on ? 255 : 30);
    }
    if (fn_down && !fn_used && now - fn_since >= 300u) { /* Fn held alone: what the Fn keys do, over everything */
        fn_map();
        return;
    }
    if ((int32_t)(now - meter_until) < 0 && !(settings.locks & LOCK_LIGHTS_OFF)) { /* Fn+arrows / [ ]: the step */
        int step = light_step(meter_speed);
        for (int i = 0; i < 5; i++)
            if (i <= step)
                ind(ledmap_fun68[0][1 + i], meter_speed ? 0 : 255, 255, 255); /* brightness white, speed cyan */
            else
                ind(ledmap_fun68[0][1 + i], 12, 12, 12);
    }
    if (game_on() && !busy) /* the game keys glow red: rapid trigger + SOCD on them */
        for (int k = 0; k < AKEYS; k++)
            if (game_rapid[k]) {
                uint8_t l = ledmap_fun68[akey_group(k)][akey_pos(k)];
                if (l != 0xFF)
                    leds_set(l, 90, 0, 0);
            }
    uint8_t m = radio_mode();
    bool on;
    (void)busy;
    if (pairing) /* the stock (FUN_080184A4): pairing 0.1 s on / off, searching 0.9 s, connected 2 s solid, then dark */
        on = (now / 100u) & 1u;
    else if (m != RADIO_MODE_USB && !radio_connected())
        on = (now / 900u) & 1u;
    else
        on = (int32_t)(now - ind_until) < 0;
    if (on)
        mode_key_light(m, 255);
    const struct radio_status *s = radio_get_status();
    extern uint8_t usb_kbd_leds;
    if (m == RADIO_MODE_USB ? (usb_kbd_leds & 2u) : (s->valid && (s->flags & 2))) /* Caps Lock, every mode */
        ind(led_of_code(0x39), 255, 255, 255);
}

int main(void)
{
    fw_init();
    settings_load();
    profiles_init();
    light_init();
    if (settings.sleep_after_s)
        sleep_after_ms = settings.sleep_after_s == 65535u ? 0u : settings.sleep_after_s * 1000u;
    leds_brightness = 96;
    leds_init();          /* LED supply on before the rest levels are taken */
    int rc = keyboard_init();
    usb_parts = usb_parts_wanted(); /* after the key tables exist (it asks the action table), before the computer asks
                                       what we are: tud_task only runs in the loop below */
    radio_init();
    text_apply(); /* the modes of text.c, if the user switched any on */
    keyboard_set_hook(on_key);

    REG32(0x40023830) |= 1u << 2; /* CRM_AHB1EN: GPIOC */
    gpio_config(GPIOC, CABLE_PIN | CHARGE_PIN, GPIO_IN, GPIO_PULL_UP, GPIO_DRIVE_MODERATE);
    gpio_low(GPIOB, LED_CAPS | LED_CHARGE | LED_WIN); /* the stock's discrete LEDs, off until status_leds() */
    gpio_config(GPIOB, LED_CAPS | LED_CHARGE | LED_WIN, GPIO_OUT, GPIO_PULL_NONE, GPIO_DRIVE_MODERATE);
    for (uint32_t t0 = fw_millis(); fw_millis() - t0 < 2u;)
        fw_poll(); /* let the pull-ups settle */
    cable = cable_raw();
    if (cable) {
        event("power-up, cable in", RADIO_MODE_USB);
        ind_until = fw_millis() + 2000u; /* the stock: starting on USB lights U for 2 s */
        host_wait = true;
        host_wait_from = fw_millis();
    } else {
        set_mode(settings.radio_mode, false);
        event("power-up on battery", settings.radio_mode);
    }

    bool was_connected = false, connected = false;
    uint32_t last_frame = 0, last_report = 0, last_ms = 0xFFFFFFFFu;
    for (;;) {
        /* every pass: USB, radio, a scan. Everything else once per 1 ms tick: in performance mode the loop
         * otherwise spent ~39 us per pass on it next to the 55 us scan */
        fw_poll();
        radio_task();

        uint32_t now = fw_millis();
        static uint32_t last_scan, rate_at, rate_scans;
        bool scan = pwr == PWR_PERF || (pwr == PWR_ECO && now - last_scan >= eco_period_ms) ||
                    (pwr == PWR_SLEEP && now - last_scan >= 20u);
        if (scan) {
            keyboard_task();
            last_scan = now;
            if (pwr != PWR_PERF)
                sensors_idle();
            now = fw_millis(); /* again: a key pressed in this scan has the time of now, not of before it. One ms ahead
                                  read as 49 days ago: on battery the press put the keyboard to sleep for a moment */
        }
        if (now == last_ms) {
            if (pwr != PWR_PERF && pwr != PWR_SPIN)
                __asm volatile("wfi"); /* SysTick (1 ms), USB and DMA interrupts wake us */
            continue;
        }
        last_ms = now;
        console_tick();
        typing_task(now);
        light_sample(); /* the depth the lighting shows: an average over the frame (light.c) */
        predict_task(); /* here and not at the press: the press has already gone to the host */
        if (!keyboard_sim) { /* text.c: is the computer on the Russian layer of our layout file? */
            extern uint8_t usb_kbd_leds;
            const struct radio_status *rs = radio_get_status();
            text_caps_known = radio_mode() == RADIO_MODE_USB ? tud_mounted() : rs->valid;
            text_caps = radio_mode() == RADIO_MODE_USB ? (usb_kbd_leds & 2u) != 0 : (rs->flags & 2) != 0;
        }
        text_task(now); /* the letter ahead of the finger, the text played back */
        ry_task(now); /* the MonsGeek driver: deferred saves, live depth events */
        macro_task(now);
        consumer_tick(); /* a media key the radio or USB was too busy to take */
        usb_parts_task(now);
        safe_check(now);
        if (mac_hold_at && (int32_t)(now - mac_hold_at) >= 3000) { /* Fn+O held 3 s. Signed: a press handled after `now`
                                                                was read made it -1, and a tap switched at once (31.12) */
            mac_hold_at = 0;
            settings.locks ^= LOCK_MAC;
            settings.frow = (settings.locks & LOCK_MAC) != 0; /* a Mac: the media row as on Apple's, Windows: F1..F12 */
            settings_save();
            mac_shown_until = frow_shown_until = now + 2000u; /* the new system on O, its number row */
            event(settings.locks & LOCK_MAC ? "Mac mode" : "Windows mode", radio_mode());
        }
        light_task(now);
        if (now - rate_at >= 1000u) {
            static uint32_t rate_frames;
            scans_per_s = keyboard_scans - rate_scans;
            rate_scans = keyboard_scans;
            frames_per_s = sensors_frames() - rate_frames;
            rate_frames = sensors_frames();
            rate_at = now;
        }

        connected = tud_cdc_connected();
        if ((!connected && was_connected) || (console_unlocked && now - unlocked_at > 30u * 60000u))
            console_unlocked = false; /* the serial port closed, or 30 min: locked again. Not "while it is closed":
                                         the HID console (keytrace without the port, fun68_hidcon) could never
                                         unlock then (31.12) */
        if (connected && !was_connected) {
            cdc_fmt("\r\nFUN68 wireless (example 08). Fn+E/R/T Bluetooth 1-3, Fn+Y 2.4 GHz, Fn+U USB; hold 3 s to "
                    "pair.\r\n");
            if (rc)
                cdc_fmt("sensor init failed\r\n");
            cdc_fmt("mode: %s, up %u s\r\n", mode_name(radio_mode()), fw_millis() / 1000u);
            list_names();
            print_events();
        }
        was_connected = connected;
        if (connected)
            console_task();
        aircon_task(); /* the console over HID: keytrace on Bluetooth / 2.4 GHz, or WebHID on the cable */
        if (connected && weigh_until && (int32_t)(now - weigh_next) >= 0) {
            weigh_next = now + 250u;
            print_weight();
            if ((int32_t)(now - weigh_until) >= 0)
                weigh_until = 0;
        }

        now = fw_millis(); /* the console commands above note the time too */
        cable_task(now);
        power_task(now);
        battery_task(now);
        status_leds(now);
        if (detach_pending)
            detach_run();
        if (held_g >= 0 && !held_paired && keyboard_is_held(held_g, held_c) && (int32_t)(now - held_at) >= (int32_t)PAIR_HOLD_MS) {
            held_paired = true;
            if (held_mode != RADIO_MODE_USB)
                start_pairing(held_mode);
        }
        /* pairing is over when the link comes up after having been down (the old host drops first) */
        if (pairing && !radio_connected())
            pair_unlinked = true;
        if (pairing && ((pair_unlinked && radio_connected()) || (int32_t)(now - pair_at) > (int32_t)PAIR_BLINK_MS))
            pairing = false;

        static bool link_was;
        bool link = radio_connected();
        if (link != link_was) {
            indicator_poke();
            if (link)
                ind_until = now + 2000u; /* connected: 2 s solid (lost: the slow blink below) */
        }
        if (link != link_was && connected) {
            if (radio_mode() == RADIO_MODE_USB) {
                cdc_fmt("radio: off, keys go over USB");
            } else {
                cdc_fmt("%s%s", link ? "radio: host connected on " : "radio: no host on ", mode_name(radio_mode()));
            }
            cdc_fmt("\r\n");
        }
        link_was = link;

        if (leds_wanted() && !clock_slow && now - last_frame >= 16u) {
            render(now);
            if (leds_show())
                last_frame = now;
        }
        if (connected && now - last_report >= 5000u) {
            last_report = now;
            const struct radio_status *s = radio_get_status();
            cdc_fmt("radio: replies %u, bad %u", s->replies, s->bad);
            if (s->valid) {
                cdc_fmt(", state %u, radio mode %u", s->state, s->mode);
            }
            cdc_fmt("\r\n");
        }
        cdc_flush();
    }
}
