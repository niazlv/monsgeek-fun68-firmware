#include "settings.h"
#include "fw.h"
#include <string.h>
#include "guard.h"
#include "profiles.h"

struct settings settings;

uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
    }
    return ~c;
}

#define JOURNAL_TAG 0x6D6Fu /* "mo" */
#define PAGE_END    (SETTINGS_PAGE + 2048u)

static uint32_t journal_at; /* first erased journal word, PAGE_END = full */

static void defaults(void)
{
    memset(&settings, 0, sizeof settings);
    settings.magic = SETTINGS_MAGIC;
    settings.version = SETTINGS_VERSION;
    settings.size = sizeof settings;
    settings.radio_mode = 0; /* stock: BT1 when nothing valid is saved (FUN_08016670) */
    fx_defaults(&settings.light);
    static const uint8_t start[FX_USERS] = {37, 40, 47, 45}; /* the user's effects start as copies to change */
    for (int i = 0; i < FX_USERS; i++)
        settings.user_fx[i] = *fx_program(start[i], 0);
}

static bool wireless(uint8_t m)
{
    return m <= 2 || m == 5;
}

static uint32_t journal_word(uint8_t m)
{
    return (JOURNAL_TAG << 16) | ((uint32_t)(uint8_t)~m << 8) | m;
}

/* the last valid entry wins; a word cut by a power loss reads as garbage and is skipped */
static void journal_scan(uint32_t from)
{
    journal_at = PAGE_END;
    for (uint32_t a = from; a < PAGE_END; a += 4) {
        uint32_t w = *(volatile uint32_t *)a;
        if (w == 0xFFFFFFFFu) {
            journal_at = a;
            break;
        }
        uint8_t m = (uint8_t)w;
        if ((w >> 16) == JOURNAL_TAG && (uint8_t)(w >> 8) == (uint8_t)~m && wireless(m))
            settings.radio_mode = m;
    }
}

void settings_load(void)
{
    const uint8_t *page = (const uint8_t *)SETTINGS_PAGE;
    const struct settings *f = (const struct settings *)page;
    defaults();
    journal_at = PAGE_END; /* nothing usable: the next save rewrites the page */
    if (f->magic != SETTINGS_MAGIC || f->size < 8u || f->size > 2048u - 4u || (f->size & 3u))
        return;
    uint32_t stored;
    memcpy(&stored, page + f->size, 4);
    if (crc32(page, f->size) != stored)
        return;
    uint32_t journal = SETTINGS_PAGE + f->size + 4u;
    uint16_t n = f->size < sizeof settings ? f->size : sizeof settings; /* older: keep default tail */
    memcpy(&settings, page, n);
    settings.version = SETTINGS_VERSION;
    settings.size = sizeof settings;
    for (int i = 0; i < BT_CHANNELS; i++) { /* never trust flash with a string */
        settings.bt_name[i][BT_NAME_BYTES] = 0;
        if (settings.bt_name[i][0] && !settings_name_valid(settings.bt_name[i]))
            settings.bt_name[i][0] = 0;
    }
    if (!wireless(settings.radio_mode))
        settings.radio_mode = 0;
    journal_scan(journal);
}

int settings_save(void)
{
    _Static_assert(sizeof(struct settings) % 4 == 0, "settings must be whole words");
    fw_settings_changed();
    uint32_t words[sizeof(struct settings) / 4 + 1];
    settings.magic = SETTINGS_MAGIC;
    settings.version = SETTINGS_VERSION;
    settings.size = sizeof settings;
    memcpy(words, &settings, sizeof settings);
    words[sizeof settings / 4] = crc32((const uint8_t *)&settings, sizeof settings);

    if (guard_flash_erase_page(SETTINGS_PAGE))
        return -1;
    for (uint32_t i = 0; i < sizeof words / 4; i++)
        if (guard_flash_program_word(SETTINGS_PAGE + 4u * i, words[i]))
            return -2;
    if (memcmp((const void *)SETTINGS_PAGE, words, sizeof words))
        return -3;
    journal_at = SETTINGS_PAGE + sizeof words;
    profiles_sync(); /* the active profile's own page follows */
    return 0;
}

int settings_save_radio_mode(uint8_t mode)
{
    if (!wireless(mode))
        return -4;
    if (mode == settings.radio_mode && journal_at != PAGE_END)
        return 0; /* already the last entry (or the base value of a fresh page) */
    settings.radio_mode = mode;
    if (journal_at >= PAGE_END)
        return settings_save(); /* full or unreadable: rewrite, the base value now carries the mode */
    uint32_t w = journal_word(mode);
    if (guard_flash_program_word(journal_at, w) || *(volatile uint32_t *)journal_at != w) {
        journal_at = PAGE_END;   /* a bad word: start over on a fresh page */
        return settings_save();
    }
    journal_at += 4;
    return 0;
}

bool settings_name_valid(const char *s)
{
    size_t n = strlen(s);
    if (n == 0 || n > BT_NAME_BYTES)
        return false;
    const uint8_t *p = (const uint8_t *)s;
    for (size_t i = 0; i < n;) {
        uint8_t c = p[i];
        int more;
        if (c < 0x20 || c == 0x7F)
            return false;
        if (c < 0x80)
            more = 0;
        else if ((c & 0xE0) == 0xC0 && c >= 0xC2)
            more = 1;
        else if ((c & 0xF0) == 0xE0)
            more = 2;
        else if ((c & 0xF8) == 0xF0 && c <= 0xF4)
            more = 3;
        else
            return false;
        if (i + 1 + (size_t)more > n)
            return false;
        for (int k = 1; k <= more; k++)
            if ((p[i + k] & 0xC0) != 0x80)
                return false;
        i += 1 + (size_t)more;
    }
    return true;
}

const char *settings_bt_name(int ch, char buf[BT_NAME_BYTES + 4])
{
    if (ch >= 0 && ch < BT_CHANNELS && settings.bt_name[ch][0])
        return settings.bt_name[ch];
    memcpy(buf, "FUN68 BT1", 10); /* the stock name: table @0x08017AFC, last digit = 1 + channel */
    buf[8] = (char)('1' + (ch >= 0 && ch < BT_CHANNELS ? ch : 0));
    return buf;
}
