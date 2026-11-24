#ifndef BREAD_ENGINE_OPTIONS_H
#define BREAD_ENGINE_OPTIONS_H

#include <inttypes.h>

#define OPTION_LIMIT 64
#define OPTION_CHOICE_LIMIT 512
#define OPTION_VALUE_LIMIT 4096

enum option_kind { OPTION_BOOL, OPTION_INT, OPTION_CHOICE, OPTION_TEXT, OPTION_FILE };
typedef struct {
    char *key, *label, *fallback;
    enum option_kind kind;
    int64_t minimum, maximum, step;
    size_t max_length;
} engine_option;
typedef struct { char *key, *value, *label; } option_choice;
typedef struct {
    engine_option options[OPTION_LIMIT];
    option_choice choices[OPTION_CHOICE_LIMIT];
    size_t count, choice_count;
} option_schema;

static int option_text(const char *text, size_t limit) {
    const unsigned char *p = (const unsigned char *)text;
    if (strlen(text) > limit) return 0;
    while (*p) {
        uint32_t point; unsigned count, total;
        if (*p < 0x80) { point = *p++; count = 0; }
        else if (*p >= 0xc2 && *p <= 0xdf) { point = *p++ & 31U; count = 1; }
        else if (*p >= 0xe0 && *p <= 0xef) { point = *p++ & 15U; count = 2; }
        else if (*p >= 0xf0 && *p <= 0xf4) { point = *p++ & 7U; count = 3; }
        else return 0;
        total = count;
        while (count--) {
            if ((*p & 0xc0) != 0x80) return 0;
            point = (point << 6) | (*p++ & 63U);
        }
        if ((total == 1 && point < 0x80) || (total == 2 && point < 0x800) ||
            (total == 3 && point < 0x10000) || point > 0x10ffff ||
            (point >= 0xd800 && point <= 0xdfff) || point < 32 ||
            (point >= 127 && point <= 159)) return 0;
    }
    return 1;
}

static int option_integer(const char *text, int64_t *number) {
    const char *p = text;
    if (*p == '-') ++p;
    if (!*p) return 0;
    for (; *p; ++p) if (*p < '0' || *p > '9') return 0;
    errno = 0;
    intmax_t value = strtoimax(text, NULL, 10);
    if (errno == ERANGE || value < INT64_MIN || value > INT64_MAX) return 0;
    *number = (int64_t)value;
    return 1;
}

static engine_option *option_find(option_schema *schema, const char *key) {
    for (size_t i = 0; i < schema->count; ++i)
        if (!strcmp(schema->options[i].key, key)) return schema->options + i;
    return NULL;
}

static int option_value_valid(const option_schema *schema, const engine_option *option,
                              const char *value) {
    if (!option_text(value, OPTION_VALUE_LIMIT)) return 0;
    if (option->kind == OPTION_TEXT || option->kind == OPTION_FILE)
        return strlen(value) <= option->max_length;
    if (option->kind == OPTION_BOOL) return !strcmp(value, "0") || !strcmp(value, "1");
    if (option->kind == OPTION_INT) {
        if (!*value) return !*option->fallback;
        int64_t number;
        if (!option_integer(value, &number) ||
            number < option->minimum || number > option->maximum) return 0;
        return ((uint64_t)number - (uint64_t)option->minimum) % (uint64_t)option->step == 0;
    }
    for (size_t i = 0; i < schema->choice_count; ++i)
        if (!strcmp(schema->choices[i].key, option->key) &&
            !strcmp(schema->choices[i].value, value)) return 1;
    return 0;
}

/* Split in place without dropping empty metadata or empty string values. */
static size_t option_fields(char *line, char **fields, size_t limit) {
    size_t count = 0;
    for (;;) {
        if (count == limit) return limit + 1;
        fields[count++] = line;
        char *tab = strchr(line, '\t');
        if (!tab) return count;
        *tab = 0;
        line = tab + 1;
    }
}

static int option_schema_read(char *data, size_t size, option_schema *schema) {
    memset(schema, 0, sizeof *schema);
    if (!size || memchr(data, 0, size) || data[size - 1] != '\n') return 0;
    char *line = data, *end = strchr(line, '\n');
    if (!end) return 0;
    *end = 0;
    if (strcmp(line, "settings\t1")) return 0;
    line = end + 1;
    while (*line) {
        end = strchr(line, '\n');
        if (!end) return 0;
        *end = 0;
        char *field[9];
        size_t count = option_fields(line, field, 9);
        if (count == 9 && !strcmp(field[0], "setting")) {
            if (schema->count == OPTION_LIMIT || !identifier(field[1]) ||
                option_find(schema, field[1]) || !label_valid(field[3]) ||
                !option_text(field[4], OPTION_VALUE_LIMIT)) return 0;
            engine_option *option = schema->options + schema->count++;
            option->key = field[1]; option->label = field[3]; option->fallback = field[4];
            if (!strcmp(field[2], "bool")) option->kind = OPTION_BOOL;
            else if (!strcmp(field[2], "int")) option->kind = OPTION_INT;
            else if (!strcmp(field[2], "choice")) option->kind = OPTION_CHOICE;
            else if (!strcmp(field[2], "text")) option->kind = OPTION_TEXT;
            else if (!strcmp(field[2], "file")) option->kind = OPTION_FILE;
            else return 0;
            if (option->kind == OPTION_INT) {
                if (!option_integer(field[5], &option->minimum) ||
                    !option_integer(field[6], &option->maximum) ||
                    !option_integer(field[7], &option->step) ||
                    option->minimum > option->maximum || option->step <= 0 || *field[8]) return 0;
            } else if (option->kind == OPTION_TEXT || option->kind == OPTION_FILE) {
                int64_t length;
                if (*field[5] || *field[6] || *field[7] ||
                    !option_integer(field[8], &length) || length < 1 ||
                    length > OPTION_VALUE_LIMIT) return 0;
                option->max_length = (size_t)length;
            } else if (*field[5] || *field[6] || *field[7] || *field[8]) return 0;
        } else if (count == 4 && !strcmp(field[0], "choice")) {
            if (schema->choice_count == OPTION_CHOICE_LIMIT || !identifier(field[1]) ||
                !option_text(field[2], OPTION_VALUE_LIMIT) || !label_valid(field[3])) return 0;
            for (size_t i = 0; i < schema->choice_count; ++i)
                if (!strcmp(schema->choices[i].key, field[1]) &&
                    !strcmp(schema->choices[i].value, field[2])) return 0;
            schema->choices[schema->choice_count++] = (option_choice){field[1], field[2], field[3]};
        } else return 0;
        line = end + 1;
    }
    for (size_t i = 0; i < schema->choice_count; ++i) {
        engine_option *option = option_find(schema, schema->choices[i].key);
        if (!option || option->kind != OPTION_CHOICE) return 0;
    }
    for (size_t i = 0; i < schema->count; ++i)
        if (!option_value_valid(schema, schema->options + i, schema->options[i].fallback)) return 0;
    return 1;
}

static int option_values_read(char *data, size_t size, option_schema *schema) {
    if (!size || memchr(data, 0, size) || data[size - 1] != '\n') return 0;
    char *line = data, *end = strchr(line, '\n');
    if (!end) return 0;
    *end = 0;
    if (strcmp(line, "values\t1")) return 0;
    unsigned char seen[OPTION_LIMIT] = {0};
    size_t count = 0;
    line = end + 1;
    while (*line) {
        end = strchr(line, '\n');
        if (!end) return 0;
        *end = 0;
        char *field[3];
        if (option_fields(line, field, 3) != 3 || strcmp(field[0], "value")) return 0;
        engine_option *option = option_find(schema, field[1]);
        if (!option || seen[option - schema->options] ||
            !option_value_valid(schema, option, field[2])) return 0;
        seen[option - schema->options] = 1;
        ++count;
        line = end + 1;
    }
    return count == schema->count;
}

#endif
