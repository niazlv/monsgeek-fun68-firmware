/* What a key does on each layer: the built-in functions as entries of a table (actions.h). */
#include <string.h>
#include "actions.h"
#include "adv.h"
#include "analog.h"
#include "cdc_io.h"
#include "keyboard.h"
#include "keymap_fun68.h"
#include "macro.h"
#include "settings.h"
#include "words.h"

bool keyboard_safe;

static const char names[] = /* from ACT_OFF on, in the order of the enum */
    "off\0" "bt1\0" "bt2\0" "bt3\0" "dongle\0" "usb\0" "profile1\0" "profile2\0" "profile3\0" "profile4\0"
    "battery\0" "battery_hold\0" "game\0" "tune\0" "macro_rec\0" "light_menu\0" "winlock\0" "os\0"
    "lights\0" "effect_next\0" "effect_prev\0" "bright_up\0" "bright_down\0" "speed_down\0" "speed_up\0"
    "color\0" "variant\0" "react_prev\0" "react_next\0"
    "depth\0" "magnet\0" "scales\0" "snake\0" "predict\0" "heat\0" "soft\0" "hello\0"
    "text_fix\0" "text_back\0" "mode_layout\0" "mode_clip\0" "mode_dqd\0" "mode_tachyon\0" "mode_all\0"
    "screen_down\0" "screen_up\0" "mission\0" "launchpad\0" "spotlight\0" "dictation\0"
    "prev_track\0" "play\0" "next_track\0" "mute\0" "vol_down\0" "vol_up\0" "frow\0";

/* HID consumer usages (macOS reads 0x29F as Mission Control, 0x2A2 as Launchpad, 0x6F / 0x70 as display brightness) */
static const uint16_t consumer[ACT_FROW - ACT_SCREEN_DOWN] = {0x070, 0x06F, 0x29F, 0x2A2, 0x221, 0x0CF,
                                                              0x0B6, 0x0CD, 0x0B5, 0x0E2, 0x0EA, 0x0E9};

uint16_t action_consumer(int a)
{
    return a >= ACT_SCREEN_DOWN && a < ACT_FROW ? consumer[a - ACT_SCREEN_DOWN] : 0;
}

/* the stock's Fn+ keys and ours, by the key's name (docs/fn-layer.html) */
static const char default_keys[] =
    "E\0" "R\0" "T\0" "Y\0" "U\0" "Z\0" "X\0" "C\0" "V\0" "B\0" "Space\0" "G\0" "Tab\0" "Q\0" "Enter\0" "LGui\0"
    "O\0" "L\0" "Delete\0" "Up\0" "Down\0" "[\0" "]\0" "\\\0" "/\0" "Left\0" "Right\0" "D\0" "M\0" "W\0" "S\0"
    "P\0" "K\0" "N\0" "H\0" "Esc\0";
static const uint8_t default_acts[] = {
    ACT_BT1, ACT_BT2, ACT_BT3, ACT_DONGLE, ACT_USB, ACT_PROFILE1, ACT_PROFILE2, ACT_PROFILE3, ACT_PROFILE4,
    ACT_BATTERY, ACT_BATTERY_HOLD, ACT_GAME, ACT_TUNE, ACT_MACRO_REC, ACT_LIGHT_MENU, ACT_WINLOCK, ACT_OS,
    ACT_LIGHTS, ACT_EFFECT_NEXT, ACT_BRIGHT_UP, ACT_BRIGHT_DOWN, ACT_SPEED_DOWN, ACT_SPEED_UP, ACT_COLOR,
    ACT_VARIANT, ACT_REACT_PREV, ACT_REACT_NEXT, ACT_DEPTH, ACT_MAGNET, ACT_SCALES, ACT_SNAKE, ACT_PREDICT,
    ACT_HEAT, ACT_SOFT, ACT_HELLO, ACT_FROW};

const char *action_name(int a) { return a > 0 && a < ACT_COUNT ? word_at(names, a - 1) : ""; }

int action_of_name(const char *n)
{
    int i = word_find(names, n);
    return i < 0 ? -1 : i + 1;
}

int action_default(const char *label)
{
    int i = word_find(default_keys, label);
    return i < 0 ? ACT_NONE : default_acts[i];
}

int action_fn(int k)
{
    if (k < 0 || k >= AKEYS || keyboard_key_is_fn(k))
        return ACT_NONE;
    if (!keyboard_safe) {
        if (settings.act[1][k])
            return settings.act[1][k];
        if (settings.fnmap[k])
            return ACT_NONE; /* the user's code or macro (keyboard.c) */
    }
    int a = action_default(keyboard_label(akey_group(k), akey_pos(k)));
    if (a == ACT_NONE && settings.frow && !keyboard_safe) { /* the media row, as an Apple keyboard's top row */
        static const uint8_t top[12] = {ACT_SCREEN_DOWN, ACT_SCREEN_UP, ACT_MISSION, ACT_SPOTLIGHT, ACT_DICTATION,
                                        ACT_NONE /* F6: Do Not Disturb has no standard code, F6 stays */,
                                        ACT_PREV_TRACK, ACT_PLAY, ACT_NEXT_TRACK, ACT_MUTE, ACT_VOL_DOWN, ACT_VOL_UP};
        uint8_t ec = keymap_code(k);
        int fi = ec >= 0x1E && ec <= 0x27 ? ec - 0x1E : ec == 0x2D ? 10 : ec == 0x2E ? 11 : -1;
        if (fi >= 0)
            a = top[fi];
    }
    return a;
}

int action_main(int k)
{
    return k < 0 || k >= AKEYS || keyboard_safe ? ACT_NONE : settings.act[0][k];
}

int action_key_of(int a)
{
    for (int k = 0; k < AKEYS; k++)
        if (action_fn(k) == a)
            return k;
    for (int k = 0; k < AKEYS; k++)
        if (action_main(k) == a)
            return k;
    return -1;
}

int actions_keep_connections(void)
{
    static const char home[5][2] = {"E", "R", "T", "Y", "U"};
    int mask = 0;
    for (int i = 0; i < 5; i++) {
        int a = ACT_BT1 + i;
        if (action_key_of(a) >= 0)
            continue;
        int k = akey_from_name(home[i]); /* the printed key; if it is Fn now, the first key with a free Fn layer */
        for (int j = 0; (k < 0 || keyboard_key_is_fn(k)) && j < AKEYS; j++)
            if (!keyboard_key_is_fn(j) && action_fn(j) == ACT_NONE && !settings.fnmap[j])
                k = j;
        if (k < 0)
            continue;
        settings.fnmap[k] = 0;
        settings.act[1][k] = (uint8_t)a;
        mask |= 1 << i;
    }
    return mask;
}

/* the note an answer carries when a connection function came back */
void actions_put_kept(int mask)
{
    for (int i = 0; i < 5; i++)
        if (mask & (1 << i)) {
            int k = action_key_of(ACT_BT1 + i);
            cdc_fmt(" note: %s back on Fn+%s (the last one)", action_name(ACT_BT1 + i),
                    k >= 0 ? keyname_fun68(akey_group(k), akey_pos(k)) : "?");
        }
}

void actions_command(const char *a)
{
    char key[16];
    while (*a == ' ')
        a++;
    const char *v = take_word(a, key);
    while (*v == ' ')
        v++;
    int layer = 0;
    if (!strncmp(v, "fn ", 3)) {
        layer = 1;
        v += 3;
    }
    int k = akey_from_name(key);
    int act = !strcmp(v, "default") ? ACT_NONE : action_of_name(v);
    if (k < 0 || act < 0 || !*v) {
        cdc_fmt("error usage: act KEY [fn] NAME|off|default; names:");
        for (int n = 1; n < ACT_COUNT; n++) {
            cdc_fmt(" %s", action_name(n));
        }
        cdc_fmt("\r\n");
        return;
    }
    settings.act[layer][k] = (uint8_t)act;
    if (layer && act == ACT_NONE)
        settings.fnmap[k] = 0; /* `act KEY fn default`: the built-in Fn+ back */
    if (layer == 0 && act != ACT_NONE)
        settings.adv[k].type = ADV_NONE; /* a function or nothing instead of the key: no advanced role */
    int kept = actions_keep_connections();
    adv_reset();
    if (settings_save()) {
        cdc_fmt("error flash write failed\r\n");
        return;
    }
    cdc_fmt("ok");
    actions_put_kept(kept);
    cdc_fmt("\r\n");
}

static void put_code(const char *kind, uint32_t v, int hex) /* "key:3A" (hex) or "macro:3" */
{
    if (hex)
        cdc_fmt("\"%s%02X\"", kind, v);
    else
        cdc_fmt("\"%s%u\"", kind, v);
}

static void put_str(const char *a, const char *b) /* "sys:effect_next", "off", "axis" */
{
    cdc_fmt("\"%s%s\"", a, b);
}

/* layout json: {"safe":S,"keys":[[name, remap, act0, fnmap, act1, main, fn], ...],"actions":[names from id 1]} */
static void put_layout(void)
{
    cdc_fmt("{\"safe\":%u,\"keys\":[", keyboard_safe);
    for (int k = 0; k < AKEYS; k++) {
        int g = akey_group(k), c = akey_pos(k);
        cdc_fmt("%s\"%-s\",%u,%u,%u,%u,", k ? ",[" : "[", keyname_fun68(g, c), settings.remap[k], settings.act[0][k],
                settings.fnmap[k], settings.act[1][k]);
        int am = action_main(k), role = keyboard_safe ? 0 : settings.keycfg[k].role;
        const struct adv_key *adv = &settings.adv[k];
        if (keyboard_key_is_fn(k))
            cdc_fmt("\"fn\"");
        else if (am)
            put_str(am == ACT_OFF ? "off" : "sys:", am == ACT_OFF ? "" : action_name(am));
        else if (role)
            put_str(word_at("axis\0midi\0off\0mouse\0", role - 1), "");
        else if (!keyboard_safe && adv->type == ADV_MACRO)
            put_code("macro:", adv->a, 0);
        else if (!keyboard_safe && adv->type && adv->type < 4)
            put_str(word_at("modtap\0toggle\0dks\0", adv->type - 1), "");
        else
            put_code("key:", keymap_code(k), 1);
        cdc_fmt(",");
        int af = action_fn(k);
        uint8_t f = keyboard_safe ? 0 : settings.fnmap[k], ec = keymap_code(k);
        int fi = ec >= 0x1E && ec <= 0x27 ? ec - 0x1E : ec == 0x2D ? 10 : ec == 0x2E ? 11 : -1;
        if (keyboard_key_is_fn(k))
            cdc_fmt("\"\"");
        else if (af == ACT_OFF)
            cdc_fmt("\"off\"");
        else if (af)
            put_str("sys:", action_name(af < ACT_COUNT ? af : 0));
        else if (f >= MACRO_FN)
            put_code("macro:", f - MACRO_FN, 0);
        else if (f)
            put_code("key:", f, 1);
        else if (fi >= 0)
            put_code("key:", 0x3Au + (uint32_t)fi, 1);
        else
            cdc_fmt("\"\"");
        cdc_fmt("]");
    }
    cdc_fmt("],\"actions\":[");
    for (int n = 1; n < ACT_COUNT; n++) {
        cdc_fmt("%s\"%s\"", n > 1 ? "," : "", action_name(n));
    }
    cdc_fmt("]}\r\n");
}

/* swap A B: two keys trade everything a keycap carries - what they type (Fn included), their Fn layer, the functions
 * on them and their advanced role - in one step, so the connection check sees only the end (a swap of E and R in two
 * remaps would pass a moment with no E and pin Bluetooth 1 to a key). The point and the rapid trigger stay: they
 * belong to the switch underneath */
static uint8_t typed_raw(int k) /* the remap value that makes a key type what it types now */
{
    uint8_t printed = keymap_fun68[akey_group(k)][akey_pos(k)];
    return settings.remap[k] ? settings.remap[k] : printed ? printed : (uint8_t)REMAP_FN;
}

static uint8_t remap_for(int k, uint8_t raw) /* as printed is 0 */
{
    uint8_t printed = keymap_fun68[akey_group(k)][akey_pos(k)];
    return raw == printed || (raw == REMAP_FN && !printed) ? 0 : raw;
}

void swap_command(const char *a)
{
    char x[16], y[16];
    while (*a == ' ')
        a++;
    a = take_word(a, x);
    while (*a == ' ')
        a++;
    take_word(a, y);
    int ka = akey_from_name(x), kb = akey_from_name(y);
    if (ka < 0 || kb < 0 || ka == kb) {
        cdc_fmt("error usage: swap KEY KEY (two different keys)\r\n");
        return;
    }
    uint8_t ra = typed_raw(ka), rb = typed_raw(kb), t;
    settings.remap[ka] = remap_for(ka, rb);
    settings.remap[kb] = remap_for(kb, ra);
    t = settings.fnmap[ka], settings.fnmap[ka] = settings.fnmap[kb], settings.fnmap[kb] = t;
    for (int l = 0; l < 2; l++)
        t = settings.act[l][ka], settings.act[l][ka] = settings.act[l][kb], settings.act[l][kb] = t;
    struct adv_key v = settings.adv[ka];
    settings.adv[ka] = settings.adv[kb];
    settings.adv[kb] = v;
    int kept = actions_keep_connections();
    adv_reset();
    if (settings_save()) {
        cdc_fmt("error flash write failed\r\n");
        return;
    }
    cdc_fmt("ok swapped");
    actions_put_kept(kept);
    cdc_fmt("\r\n");
}

void layout_command(const char *a)
{
    while (*a == ' ')
        a++;
    if (!strcmp(a, "json")) {
        put_layout();
        cdc_fmt("ok\r\n");
    } else if (!strcmp(a, "reset")) { /* the current profile's layout as printed: remap, Fn layer, functions */
        memset(settings.remap, 0, sizeof settings.remap);
        memset(settings.fnmap, 0, sizeof settings.fnmap);
        memset(settings.act, 0, sizeof settings.act);
        adv_reset();
        if (settings_save())
            cdc_fmt("error flash write failed\r\n");
        else
            cdc_fmt("ok layout as printed\r\n");
    } else {
        cdc_fmt("error usage: layout json | layout reset\r\n");
    }
}
