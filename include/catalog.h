/* Shared, bounded view of `providers catalog`; manifests remain the helper's job. */
#ifndef BREAD_SPEECH_CATALOG_H
#define BREAD_SPEECH_CATALOG_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BREAD_MAX_VOICES 512
typedef struct {
    char engine[64], engine_label[256], voice[64], label[256], locale[8], name[160];
} BreadVoice;
static inline void bread_voice_name(char *out,size_t size,const char *engine,const char *voice) {
    snprintf(out,size,"bread-%u-%s-%s",(unsigned)strlen(engine),engine,voice);
}

static inline int bread_id(const char *s) {
    size_t n = strlen(s); if (!n || n >= 64) return 0;
    for (size_t i = 0; i < n; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '+')) return 0;
    }
    return 1;
}

static inline int bread_catalog(FILE *file, BreadVoice *voices, size_t *count) {
    char line[8192]; *count = 0;
    while (fgets(line, sizeof line, file)) {
        size_t n = strlen(line);
        if (!n || line[n - 1] != '\n' || *count == BREAD_MAX_VOICES) return -1;
        line[n - 1] = 0;
        char *fields[6], *p = line;
        for (unsigned i = 0; i < 6; ++i) {
            fields[i] = p;
            char *tab = strchr(p, '\t');
            if (i == 5) { if (tab || !*p) return -1; }
            else { if (!tab || tab == p) return -1; *tab = 0; p = tab + 1; }
        }
        if (!bread_id(fields[0]) || !bread_id(fields[2])) return -1;
        BreadVoice *v = voices + *count;
        char *out[] = {v->engine, v->engine_label, v->voice, v->label, v->locale};
        const size_t sizes[] = {sizeof v->engine, sizeof v->engine_label, sizeof v->voice, sizeof v->label, sizeof v->locale};
        for (unsigned i = 0; i < 5; ++i) {
            if (strlen(fields[i]) >= sizes[i]) return -1;
            for (const unsigned char *s = (const unsigned char *)fields[i]; *s; ++s) if (*s < 32 || *s == 127) return -1;
            strcpy(out[i], fields[i]);
        }
        bread_voice_name(v->name,sizeof v->name,v->engine,v->voice);
        for (size_t i = 0; i < *count; ++i) if (!strcmp(voices[i].name, v->name)) return -1;
        ++*count;
    }
    return ferror(file) ? -1 : 0;
}
#endif
