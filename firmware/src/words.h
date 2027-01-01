/* Lists of names as one string, "up\0down\0": word i costs its letters and the zero. As an array of strings every
 * word took 4 bytes more for its pointer, ~200 of them in the image (31.12). */
#pragma once
#include <stdint.h>

const char *word_at(const char *list, int i);       /* word i; "" past the end */
int word_find(const char *list, const char *word);  /* its number, -1 if it is not there */

/* What a console command reads (31.12: these were written out at each place, ~30 of them) */
const char *take_num(const char *s, uint32_t *v);      /* the digits at s (0 when there are none); returns what follows */
const char *take_word(const char *s, char word[16]);   /* up to a space, at most 15 letters; returns what follows */
const char *args_of(const char *line, const char *cmd); /* "game log", "game" -> "log"; "game" -> ""; another command: 0 */
