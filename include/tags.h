/* The firmware's inline speech tags, shared by every speech backend:
 * \pau=N\ is a pause of N ms (at most 10000) and \rms=1\ ... \rms=0\ spells.
 */
#ifndef BREAD_SPEECH_TAGS_H
#define BREAD_SPEECH_TAGS_H
#include <stddef.h>
#include <string.h>

enum { BREAD_TAG_NONE, BREAD_TAG_PAUSE, BREAD_TAG_SPELL };

/* Recognises a tag at text[0]; returns its kind and length, and its value
 * (pause milliseconds, or 1/0 to start or end spelling). */
static int bread_tag(const char *text, size_t length, size_t *size, unsigned *value) {
    if (length >= 7 && (!strncmp(text, "\\rms=0\\", 7) || !strncmp(text, "\\rms=1\\", 7))) {
        *size = 7; *value = text[5] == '1'; return BREAD_TAG_SPELL;
    }
    if (length >= 7 && !strncmp(text, "\\pau=", 5)) {
        size_t end = 5; unsigned ms = 0;
        while (end < length && text[end] >= '0' && text[end] <= '9' && ms <= 10000)
            ms = ms * 10 + (unsigned)(text[end++] - '0');
        if (end < length && text[end] == '\\' && end > 5 && ms <= 10000) {
            *size = end + 1; *value = ms; return BREAD_TAG_PAUSE;
        }
    }
    return BREAD_TAG_NONE;
}
#endif
