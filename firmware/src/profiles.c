#include "profiles.h"
#include <stddef.h>
#include <string.h>
#include "adv.h"
#include "game.h"
#include "guard.h"
#include "settings.h"

#define PROFILE_BASE  0x0803A000u
#define PROFILE_PAGE(n) (PROFILE_BASE + (uint32_t)(n) * 0x800u)
#define PROFILE_MAGIC 0x50383646u /* "F68P" */



static struct profile_page buf; /* one page in RAM while copying */

static const struct profile_page *page(int n)
{
    const struct profile_page *p = (const struct profile_page *)PROFILE_PAGE(n);
    if (p->magic != PROFILE_MAGIC || p->size < 64u || p->size > sizeof(struct profile_page) || (p->size & 3u))
        return 0;
    uint32_t stored = *(const uint32_t *)(PROFILE_PAGE(n) + p->size);
    return crc32((const uint8_t *)p, p->size) == stored ? p : 0;
}

const struct profile_page *profile_peek(int n)
{
    return n >= 0 && n < PROFILES ? page(n) : 0;
}

bool profile_used(int n)
{
    return n >= 0 && n < PROFILES && page(n);
}

static int write_page(int n, const struct profile_page *src)
{
    _Static_assert(sizeof(struct profile_page) % 4 == 0 && sizeof(struct profile_page) + 4 <= 2048, "one page");
    uint32_t a = PROFILE_PAGE(n), crc = crc32((const uint8_t *)src, sizeof *src);
    const uint32_t *w = (const uint32_t *)src;
    if (guard_flash_erase_page(a))
        return -1;
    for (uint32_t i = 0; i < sizeof *src / 4u; i++)
        if (guard_flash_program_word(a + 4u * i, w[i]))
            return -2;
    if (guard_flash_program_word(a + sizeof *src, crc) || !page(n))
        return -3;
    return 0;
}

static void from_settings(struct profile_page *p, const char *name)
{
    memset(p, 0, sizeof *p);
    p->magic = PROFILE_MAGIC;
    p->version = 1;
    p->size = sizeof *p;
    if (name)
        memcpy(p->name, name, PROFILE_NAME_BYTES);
    memcpy(p->keycfg, settings.keycfg, sizeof p->keycfg);
    memcpy(p->dks, settings.dks, sizeof p->dks);
    memcpy(p->adv, settings.adv, sizeof p->adv);
    memcpy(p->remap, settings.remap, sizeof p->remap);
    memcpy(p->fnmap, settings.fnmap, sizeof p->fnmap);
    p->game = settings.game;
    p->light = settings.light;
    memcpy(p->act, settings.act, sizeof p->act);
    p->os = (settings.locks & LOCK_MAC) ? 2 : 1;
    p->frow = settings.frow ? 2 : 1;
    p->game_first = settings.game_first;
    p->game_rt = settings.game_rt;
    p->rt_dz = settings.rt_dz;
}

static void to_settings(const struct profile_page *p)
{
    memcpy(settings.keycfg, p->keycfg, sizeof settings.keycfg);
    memcpy(settings.dks, p->dks, sizeof settings.dks);
    memcpy(settings.adv, p->adv, sizeof settings.adv);
    memcpy(settings.remap, p->remap, sizeof settings.remap);
    memcpy(settings.fnmap, p->fnmap, sizeof settings.fnmap);
    settings.game = p->game;
    settings.game_first = p->game_first;
    settings.game_rt = p->game_rt;
    settings.rt_dz = p->rt_dz;
    if (p->size >= offsetof(struct profile_page, light) + sizeof p->light && p->light.speed)
        settings.light = p->light;
    else
        fx_defaults(&settings.light);
    if (p->size >= offsetof(struct profile_page, act) + sizeof p->act)
        memcpy(settings.act, p->act, sizeof settings.act);
    else
        memset(settings.act, 0, sizeof settings.act);
    if (p->size >= offsetof(struct profile_page, os) + 1u && p->os) /* Windows / Mac belongs to the profile (31.12) */
        settings.locks = (uint8_t)(p->os == 2 ? settings.locks | LOCK_MAC : settings.locks & ~LOCK_MAC);
    if (p->size >= offsetof(struct profile_page, frow) + 1u && p->frow)
        settings.frow = p->frow == 2;
    else
        settings.frow = (settings.locks & LOCK_MAC) != 0; /* not chosen yet: the media row on a Mac, as Apple's */
}

static void defaults_to_settings(void)
{
    memset(&buf, 0, sizeof buf);
    to_settings(&buf);
}

const char *profile_name(int n, char out[PROFILE_NAME_BYTES + 1])
{
    const struct profile_page *p = page(n);
    out[0] = 0;
    if (p) {
        memcpy(out, p->name, PROFILE_NAME_BYTES);
        out[PROFILE_NAME_BYTES] = 0;
    }
    return out;
}

void profiles_sync(void)
{
    char name[PROFILE_NAME_BYTES + 1];
    int n = settings.profile < PROFILES ? settings.profile : 0;
    profile_name(n, name);
    from_settings(&buf, name);
    const struct profile_page *p = page(n);
    if (p && !memcmp(p, &buf, sizeof buf))
        return; /* the same already: no erase */
    write_page(n, &buf);
}

void profiles_init(void)
{
    if (settings.profile >= PROFILES)
        settings.profile = 0;
    const struct profile_page *p = page(settings.profile);
    if (!p)
        profiles_sync(); /* first start with profiles: the current settings become profile 1 */
    else if (p->size < offsetof(struct profile_page, frow) + 1u || !p->frow)
        settings.frow = (settings.locks & LOCK_MAC) != 0; /* the top row not chosen yet: media on a Mac, as Apple's */
}

static void applied(void)
{
    game_refresh();
    adv_reset();
}

int profile_switch(int n)
{
    if (n < 0 || n >= PROFILES)
        return -1;
    profiles_sync(); /* the current one, as it is */
    const struct profile_page *p = page(n);
    if (p)
        to_settings(p);
    else
        defaults_to_settings();
    settings.profile = (uint8_t)n;
    applied();
    return settings_save(); /* also writes the new profile's page */
}

int profile_drop(int n)
{
    if (n < 0 || n >= PROFILES || n == settings.profile)
        return -1;
    return page(n) ? guard_flash_erase_page(PROFILE_PAGE(n)) : 0;
}

int profile_reset(int n)
{
    if (n < 0 || n >= PROFILES)
        return -1;
    char name[PROFILE_NAME_BYTES + 1];
    profile_name(n, name);
    if (n == settings.profile) {
        defaults_to_settings();
        applied();
        from_settings(&buf, name);
        write_page(n, &buf);
        return settings_save();
    }
    memset(&buf, 0, sizeof buf);
    buf.magic = PROFILE_MAGIC;
    buf.version = 1;
    buf.size = sizeof buf;
    memcpy(buf.name, name, PROFILE_NAME_BYTES);
    return write_page(n, &buf);
}

int profile_copy(int from, int to)
{
    if (from < 0 || from >= PROFILES || to < 0 || to >= PROFILES || from == to)
        return -1;
    if (from == settings.profile)
        profiles_sync();
    const struct profile_page *p = page(from);
    char name[PROFILE_NAME_BYTES + 1];
    profile_name(to, name);
    if (p) {
        memcpy(&buf, p, sizeof buf);
    } else { /* an empty slot: the defaults, not the active profile */
        memset(&buf, 0, sizeof buf);
        buf.magic = PROFILE_MAGIC;
        buf.version = 1;
        buf.size = sizeof buf;
    }
    memcpy(buf.name, name, PROFILE_NAME_BYTES); /* the target keeps its own name */
    int r = write_page(to, &buf);
    if (!r && to == settings.profile) {
        to_settings(&buf);
        applied();
        r = settings_save();
    }
    return r;
}

int profile_set_name(int n, const char *s)
{
    if (n < 0 || n >= PROFILES || strlen(s) > PROFILE_NAME_BYTES)
        return -1;
    if (n == settings.profile)
        profiles_sync();
    const struct profile_page *p = page(n);
    if (p) {
        memcpy(&buf, p, sizeof buf);
    } else { /* naming an empty slot creates it with the defaults */
        memset(&buf, 0, sizeof buf);
        buf.magic = PROFILE_MAGIC;
        buf.version = 1;
        buf.size = sizeof buf;
    }
    memset(buf.name, 0, sizeof buf.name);
    memcpy(buf.name, s, strlen(s));
    return write_page(n, &buf);
}
