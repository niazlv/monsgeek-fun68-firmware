#include "actuation.h"
#include "actions.h"
#include "analog.h"
#include "settings.h"
#include "game.h"
#include "fw.h"
#include "text.h"

#define DWT_CYC (*(volatile uint32_t *)0xE0001004u)

/* rapid trigger memory per key: highest point since the last release / deepest since the last press, and when the
 * key last changed state (DWT) */
static uint32_t rt_top[AKEYS], rt_bottom[AKEYS], rt_at[AKEYS];

/* every rapid trigger change for `game log`: why a key let go or pressed again */
struct rt_event rt_log[RT_LOG];
uint32_t rt_log_n;
static void rt_note(int k, bool down, uint32_t um, uint32_t from)
{
    struct rt_event *e = &rt_log[rt_log_n++ % RT_LOG];
    e->ms = fw_millis();
    e->k = (uint8_t)k;
    e->down = down;
    e->um = (uint16_t)um;
    e->from = (uint16_t)from;
}

const struct key_cfg *actuation_cfg(int k)
{
    static const struct key_cfg factory; /* all zero: the default point, no rapid trigger, an ordinary key */
    if (keyboard_safe)
        return &factory; /* safe mode: the stored points stay in flash, the keys work as from the factory */
    return game_cfg(k); /* the key's own config, or rapid trigger while the game mode covers it */
}

#define CONT_TOP_UM 150u /* continuous rapid trigger: the key counts as back at the top above 0.15 mm */
static bool rt_live[AKEYS];   /* pressed since it last was at the top */

static uint32_t act_um(const struct key_cfg *c)
{
    return (c->act ? c->act : ACT_DEFAULT) * KEY_UNIT_UM;
}

/* rapid trigger: the first press at `first` (the key's own act, else RT_FIRST_UM), rapid only below it */
static uint32_t first_um(const struct key_cfg *c)
{
    return c->act ? c->act * KEY_UNIT_UM : RT_FIRST_UM;
}

uint32_t actuation_point_um(int k)
{
    const struct key_cfg *c = actuation_cfg(k);
    if (c->mode >= KEY_MODE_RAPID) {
        uint32_t down = (c->rt_down ? c->rt_down : RT_DEFAULT) * KEY_UNIT_UM;
        uint32_t p = rt_top[k] + down, f = first_um(c);
        return p > f || (c->mode == KEY_MODE_RAPID_CONT && rt_live[k]) ? p : f;
    }
    return act_um(c);
}

bool actuation_decide(int k, bool held)
{
    const struct key_cfg *c = actuation_cfg(k);
    uint32_t um = akey_um(k);
    if (c->mode < KEY_MODE_RAPID) {
        uint32_t a = act_um(c);
        if (text_deep) { /* IDCLIP, IDDQD: the next likely keys sooner, a brushed neighbour later */
            int r = text_decide(k, held, um, a);
            if (r >= 0)
                return r;
        }
        uint32_t rel = a > ACT_HYST_UM + KEY_UNIT_UM ? a - ACT_HYST_UM : a / 2;
        return held ? um >= rel : um >= a;
    }
    uint32_t down = (c->rt_down ? c->rt_down : RT_DEFAULT) * KEY_UNIT_UM;
    uint32_t up = (c->rt_up ? c->rt_up : RT_DEFAULT) * KEY_UNIT_UM;
    /* No change of state within RT_LOCK_US of the last one: a key that hits the bottom bounces back up by more than a
     * rapid trigger step and settles within a few ms (user test 30.12: typing on the game keys gave "дввойное"),
     * and no finger re-presses that fast. */
    bool locked = (DWT_CYC - rt_at[k]) < RT_LOCK_US * fw_cpu_mhz;
    uint32_t first = first_um(c);
    if (held) {
        if (um > rt_bottom[k])
            rt_bottom[k] = um;
        /* released when it came up by `up` from its deepest point (never in the bottom dead zone, where the bounce
         * off the bottom lives), or when it is back above the first point: then it starts over */
        uint32_t dz = settings.rt_dz ? settings.rt_dz * KEY_UNIT_UM : RT_BOTTOM_DZ_UM;
        bool over_first = c->mode == KEY_MODE_RAPID && um + up <= first;
        if (!locked && ((um + up <= rt_bottom[k] && um + dz < AKEY_TRAVEL_UM) || over_first)) {
            rt_note(k, false, um, rt_bottom[k]);
            rt_top[k] = um;
            rt_at[k] = DWT_CYC;
            return false;
        }
        return true;
    }
    if (um < rt_top[k])
        rt_top[k] = um;
    if (um < CONT_TOP_UM)
        rt_live[k] = false; /* continuous rapid trigger ends at the top */
    bool anywhere = c->mode == KEY_MODE_RAPID_CONT && rt_live[k];
    /* pressed when it went down by `down` from its highest point, and never above the first point. The first
     * version pressed from 0.3 mm: a key coming back up hits the top stop and bounces 0.3..0.6 mm down, which
     * typed every space twice (game log, 30.12) */
    if (!locked && um >= rt_top[k] + down && (um >= first || anywhere)) {
        rt_note(k, true, um, rt_top[k]);
        rt_bottom[k] = um;
        rt_at[k] = DWT_CYC;
        rt_live[k] = true;
        return true;
    }
    return false;
}
