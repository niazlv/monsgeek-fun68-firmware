#include "words.h"

const char *word_at(const char *list, int i)
{
    while (i-- > 0 && *list)
        while (*list++)
            ;
    return list;
}

int word_find(const char *list, const char *word) /* one pass, no calls: the Fn layer asks it for every key */
{
    for (int i = 0; *list; i++) {
        const char *w = word;
        while (*list && *list == *w)
            list++, w++;
        if (*list == *w)
            return i;
        while (*list++)
            ;
    }
    return -1;
}

const char *take_num(const char *s, uint32_t *v)
{
    uint32_t n = 0;
    for (; *s >= '0' && *s <= '9'; s++)
        n = n * 10u + (uint32_t)(*s - '0');
    *v = n;
    return s;
}

const char *take_word(const char *s, char word[16])
{
    int i = 0;
    for (; *s && *s != ' ' && i < 15; s++)
        word[i++] = *s;
    word[i] = 0;
    return s;
}

const char *args_of(const char *line, const char *cmd)
{
    while (*cmd)
        if (*line++ != *cmd++)
            return 0;
    return *line == ' ' ? line + 1 : *line ? 0 : line;
}
