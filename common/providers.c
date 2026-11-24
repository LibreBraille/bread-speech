/* Package-extensible speech providers. No catalog or text is a shell command. */
#define _GNU_SOURCE
#include "preferences.h"
#include <glob.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <sys/wait.h>
#include <time.h>

#define ID_SIZE 64
#define LABEL_SIZE 256
#define MAX_PROVIDERS 128
#define MAX_VOICES 512
#define MAX_OUTPUT 65536
#define LIST_TIMEOUT 2000
#define LANGUAGE_SIZE 8
typedef struct { char id[ID_SIZE], label[LABEL_SIZE], language[LANGUAGE_SIZE]; } voice;
typedef struct {
    char id[ID_SIZE], label[LABEL_SIZE], command[PATH_MAX], manifest[PATH_MAX], fallback[ID_SIZE];
    char declared[PATH_MAX], language[LANGUAGE_SIZE];
    voice *voices;
    size_t count;
} provider;
typedef struct { char synthesizer[ID_SIZE], voice[ID_SIZE]; } selection;
static provider *providers;
static size_t provider_count;
static volatile sig_atomic_t interrupted;
static int synthesis;
extern char **environ;

static void interrupt_listing(int number) { interrupted = number; }
static void propagate_interrupt(void) {
    if (!interrupted) return;
    const int number = interrupted;
    signal(number, SIG_DFL);
    kill(getpid(), number);
    _exit(128 + number);
}

static int identifier(const char *text) {
    size_t length = strlen(text);
    if (!length || length >= ID_SIZE) return 0;
    for (size_t i = 0; i < length; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '+')) return 0;
    }
    return 1;
}

/* Language tags are a two or three letter language with an optional two
 * letter region, normalized to the native speech server's form (en-US). */
static int language_tag(const char *text, char *output) {
    size_t length = strlen(text), letters = 0;
    while (letters < length && ((text[letters] >= 'a' && text[letters] <= 'z') ||
                                (text[letters] >= 'A' && text[letters] <= 'Z'))) ++letters;
    if (letters < 2 || letters > 3) return 0;
    if (letters != length && (length != letters + 3 || text[letters] != '-')) return 0;
    for (size_t i = letters + 1; i < length; ++i)
        if (!((text[i] >= 'a' && text[i] <= 'z') || (text[i] >= 'A' && text[i] <= 'Z'))) return 0;
    for (size_t i = 0; i < length; ++i) {
        char c = text[i];
        if (i < letters && c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (i > letters && c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        output[i] = c;
    }
    output[length] = 0;
    return 1;
}

/* Printable UTF-8 labels, excluding control characters and invalid sequences. */
static int label_valid(const char *text) {
    const unsigned char *p = (const unsigned char *)text;
    if (!*p || strlen(text) >= LABEL_SIZE) return 0;
    while (*p) {
        uint32_t point; unsigned following;
        if (*p < 0x80) { point = *p++; following = 0; }
        else if (*p >= 0xc2 && *p <= 0xdf) { point = *p++ & 31U; following = 1; }
        else if (*p >= 0xe0 && *p <= 0xef) { point = *p++ & 15U; following = 2; }
        else if (*p >= 0xf0 && *p <= 0xf4) { point = *p++ & 7U; following = 3; }
        else return 0;
        unsigned count = following;
        while (following--) {
            if ((*p & 0xc0) != 0x80) return 0;
            point = (point << 6) | (*p++ & 63U);
        }
        if ((count == 1 && point < 0x80) || (count == 2 && point < 0x800) ||
            (count == 3 && point < 0x10000) || point > 0x10ffff ||
            (point >= 0xd800 && point <= 0xdfff) || point < 32 || (point >= 127 && point <= 159)) return 0;
    }
    return 1;
}

#include "engine-options.h"

static void clear_loader(void) {
    for (size_t i = 0; environ[i]; ) {
        if (!strncmp(environ[i], "LD_", 3) || !strncmp(environ[i], "GLIBC_TUNABLES=", 15)) {
            char *name = strdup(environ[i]);
            if (!name) _exit(126);
            char *equals = strchr(name, '=');
            if (equals) *equals = 0;
            unsetenv(name); free(name);
        } else ++i;
    }
}

static long long now_ms(void) {
    struct timespec value;
    clock_gettime(CLOCK_MONOTONIC, &value);
    return (long long)value.tv_sec * 1000 + value.tv_nsec / 1000000;
}

static int manifest_read(provider *item, const char *path) {
    FILE *file = fopen(path, "r");
    if (!file) return -1;
    char *line = NULL; size_t capacity = 0, total = 0; unsigned seen = 0;
    int valid = 1;
    ssize_t length;
    while ((length = getline(&line, &capacity, file)) >= 0) {
        if ((size_t)length != strlen(line)) { valid = 0; break; }
        total += (size_t)length;
        if (total > MAX_OUTPUT) { valid = 0; break; }
        if (length && line[length - 1] == '\n') line[--length] = 0;
        if (length && line[length - 1] == '\r') line[--length] = 0;
        if (!*line || *line == '#') continue;
        char *equals = strchr(line, '=');
        if (!equals) { valid = 0; break; }
        *equals++ = 0;
        unsigned bit = 0;
        if (!strcmp(line, "name")) {
            bit = 1;
            if (!label_valid(equals)) { valid = 0; break; }
            strcpy(item->label, equals);
        } else if (!strcmp(line, "command")) {
            bit = 2;
            if (*equals != '/' || strlen(equals) >= PATH_MAX) { valid = 0; break; }
            for (const unsigned char *p = (const unsigned char *)equals; *p; ++p)
                if (*p < 32 || *p == 127) valid = 0;
            if (!valid || np_path(item->command, sizeof item->command, equals) < 0) { valid = 0; break; }
            strcpy(item->declared, equals);
        } else if (!strcmp(line, "default_voice")) {
            bit = 4;
            if (!identifier(equals)) { valid = 0; break; }
            strcpy(item->fallback, equals);
        } else if (!strcmp(line, "language")) {
            bit = 8;
            if (!language_tag(equals, item->language)) { valid = 0; break; }
        } else { valid = 0; break; }
        if (seen & bit) { valid = 0; break; }
        seen |= bit;
    }
    if (ferror(file)) valid = 0;
    free(line); fclose(file);
    struct stat status;
    if (!(seen & 8)) strcpy(item->language, "en-US");
    if (!valid || (seen & 7) != 7 || access(item->command, X_OK) < 0 || stat(item->command, &status) < 0 ||
        !S_ISREG(status.st_mode) || strlen(path) >= sizeof item->manifest) return -1;
    strcpy(item->manifest, path);
    return 0;
}

static int discover(void) {
    static const char *patterns[] = {
        "/opt/share/bread-speech/synthesizers/*.conf",
        "/opt/share/nls-speech/synthesizers/*.conf"
    };
    providers = calloc(MAX_PROVIDERS, sizeof *providers);
    if (!providers) return -1;
    for (size_t directory = 0; directory < sizeof patterns / sizeof *patterns; ++directory) {
        char pattern[PATH_MAX];
        if (np_path(pattern, sizeof pattern, patterns[directory]) < 0) return -1;
        glob_t paths;
        int found = glob(pattern, 0, NULL, &paths);
        if (found != 0 && found != GLOB_NOMATCH) return -1;
        for (size_t i = 0; i < paths.gl_pathc && provider_count < MAX_PROVIDERS; ++i) {
            const char *name = strrchr(paths.gl_pathv[i], '/'); name = name ? name + 1 : paths.gl_pathv[i];
            size_t length = strlen(name);
            if (length <= 5 || length - 5 >= ID_SIZE) continue;
            provider candidate = {0};
            memcpy(candidate.id, name, length - 5);
            if (!identifier(candidate.id)) continue;
            int duplicate = 0;
            for (size_t j = 0; j < provider_count; ++j)
                if (!strcmp(candidate.id, providers[j].id)) duplicate = 1;
            if (duplicate || manifest_read(&candidate, paths.gl_pathv[i]) < 0) continue;
            providers[provider_count++] = candidate;
        }
        globfree(&paths);
    }
    int has_espeak = 0;
    for (size_t i = 0; i < provider_count; ++i)
        if (!strcmp(providers[i].id, "espeak")) has_espeak = 1;
    if (!has_espeak && provider_count < MAX_PROVIDERS) {
        char fallback[PATH_MAX];
        provider candidate = {0};
        strcpy(candidate.id, "espeak");
        if (np_path(fallback, sizeof fallback, "/opt/lib/bread-speech-common/espeak.conf") == 0 &&
            manifest_read(&candidate, fallback) == 0)
            providers[provider_count++] = candidate;
    }
    return 0;
}

static provider *find_provider(const char *id) {
    for (size_t i = 0; i < provider_count; ++i) if (!strcmp(id, providers[i].id)) return providers + i;
    return NULL;
}

static int provider_compare(const void *left, const void *right) {
    return strcmp(((const provider *)left)->id, ((const provider *)right)->id);
}

static int voice_compare(const void *left, const void *right) {
    return strcmp(((const voice *)left)->id, ((const voice *)right)->id);
}

static int parse_catalog(provider *item, char *output, size_t size) {
    if (!size || size > MAX_OUTPUT || memchr(output, 0, size)) return -1;
    voice *voices = calloc(MAX_VOICES, sizeof *voices);
    if (!voices) return -1;
    size_t count = 0;
    char *line = output, *limit = output + size;
    while (line < limit) {
        char *end = memchr(line, '\n', (size_t)(limit - line));
        if (end) *end = 0; else end = limit;
        if (end > line && end[-1] == '\r') end[-1] = 0;
        char *tab = strchr(line, '\t');
        if (!tab || count == MAX_VOICES) goto invalid;
        *tab++ = 0;
        /* Optional third column: the voice's language. Without it, a voice ID
         * that is itself a regional tag (Pico's de-DE) names its language. */
        char *language = strchr(tab, '\t');
        if (language) *language++ = 0;
        if (!identifier(line) || !label_valid(tab)) goto invalid;
        if (language) {
            if (!language_tag(language, voices[count].language)) goto invalid;
        } else if (!strchr(line, '-') || !language_tag(line, voices[count].language)) {
            strcpy(voices[count].language, item->language);
        }
        strcpy(voices[count].id, line); strcpy(voices[count].label, tab); ++count;
        line = end + 1;
    }
    if (!count) goto invalid;
    qsort(voices, count, sizeof *voices, voice_compare);
    for (size_t i = 1; i < count; ++i) if (!strcmp(voices[i - 1].id, voices[i].id)) goto invalid;
    free(item->voices); item->voices = voices; item->count = count;
    return 0;
invalid:
    free(voices); return -1;
}

static int voice_exists(const provider *item, const char *id) {
    for (size_t i = 0; i < item->count; ++i) if (!strcmp(id, item->voices[i].id)) return 1;
    return 0;
}

static int provider_capture(provider *item, const char *const *args, char *output, size_t *size) {
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC | O_NONBLOCK) < 0) return -1;
    pid_t child = fork();
    if (child == 0) {
        if (!synthesis) setpgid(0, 0);
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) _exit(126);
        close(pipefd[1]);
        int flags = fcntl(STDOUT_FILENO, F_GETFL);
        if (flags < 0 || fcntl(STDOUT_FILENO, F_SETFL, flags & ~O_NONBLOCK) < 0) _exit(126);
        int null = open("/dev/null", O_RDWR);
        if (null < 0) _exit(126);
        dup2(null, STDIN_FILENO); dup2(null, STDERR_FILENO);
        if (null > STDERR_FILENO) close(null);
        clear_loader();
        execv(item->command, (char *const *)args);
        _exit(127);
    }
    close(pipefd[1]);
    if (child < 0) { close(pipefd[0]); return -1; }
    if (!synthesis) setpgid(child, child);
    size_t used = 0; int status = 0, reaped = 0, eof = 0, valid = 1;
    long long deadline = now_ms() + LIST_TIMEOUT;
    while (!eof || !reaped) {
        if (interrupted) { valid = 0; break; }
        long long remaining = deadline - now_ms();
        if (remaining <= 0) { valid = 0; break; }
        struct pollfd source = {pipefd[0], POLLIN | POLLHUP, 0};
        int result = poll(&source, 1, remaining > 50 ? 50 : (int)remaining);
        if (interrupted) { valid = 0; break; }
        if (result < 0 && errno != EINTR) { valid = 0; break; }
        if (source.revents & (POLLIN | POLLHUP)) {
            ssize_t got = read(pipefd[0], output + used, MAX_OUTPUT + 1 - used);
            if (got > 0) {
                used += (size_t)got;
                if (used > MAX_OUTPUT) { valid = 0; break; }
            } else if (!got) eof = 1;
            else if (errno != EINTR && errno != EAGAIN) { valid = 0; break; }
        }
        if (!reaped && waitpid(child, &status, WNOHANG) == child) reaped = 1;
    }
    if (!valid) kill(synthesis ? child : -child, SIGKILL);
    if (!reaped) while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    close(pipefd[0]);
    propagate_interrupt();
    if (!valid || !WIFEXITED(status)) return -1;
    output[used] = 0; *size = used;
    return WEXITSTATUS(status);
}

static int catalog_capture(provider *item, char *output, size_t *size) {
    const char *args[] = {item->command, "voices", NULL};
    return provider_capture(item, args, output, size) == 0 ? 0 : -1;
}

static int fingerprint(provider *item, char *output, size_t capacity) {
    struct stat command, manifest;
    if (stat(item->command, &command) < 0 || stat(item->manifest, &manifest) < 0) return -1;
    int result = snprintf(output, capacity, "%llu:%llu:%lld:%ld:%lld %llu:%llu:%lld:%ld:%lld\n",
        (unsigned long long)command.st_dev, (unsigned long long)command.st_ino,
        (long long)command.st_mtim.tv_sec, command.st_mtim.tv_nsec, (long long)command.st_size,
        (unsigned long long)manifest.st_dev, (unsigned long long)manifest.st_ino,
        (long long)manifest.st_mtim.tv_sec, manifest.st_mtim.tv_nsec, (long long)manifest.st_size);
    return result > 0 && (size_t)result < capacity ? 0 : -1;
}

static void cache_store(const char *directory, const char *path, const char *identity,
                        const provider *item, int failed) {
    char temporary[PATH_MAX];
    if (np_mkdirs(directory) < 0 ||
        snprintf(temporary, sizeof temporary, "%s/catalog.tmp.XXXXXX", directory) >= (int)sizeof temporary) return;
    int fd = mkstemp(temporary);
    FILE *cache = fd < 0 ? NULL : fdopen(fd, "w");
    if (!cache) { if (fd >= 0) { close(fd); unlink(temporary); } return; }
    int valid = fputs(identity, cache) >= 0;
    if (failed) {
        if (fprintf(cache, "!failed=%lld\n", now_ms() + 30000) < 0) valid = 0;
    } else {
        for (size_t i = 0; i < item->count; ++i)
            if (fprintf(cache, "%s\t%s\t%s\n", item->voices[i].id, item->voices[i].label,
                        item->voices[i].language) < 0) valid = 0;
    }
    if (fclose(cache) != 0) valid = 0;
    if (valid) (void)rename(temporary, path);
    unlink(temporary);
}

static int catalog(provider *item, int fresh) {
    if (item->voices && !fresh) return 0;
    char *output = malloc(MAX_OUTPUT + 2);
    if (!output) return -1;
    char directory[PATH_MAX], path[PATH_MAX], identity[256];
    int cacheable = np_path(directory, sizeof directory, "/run/nls-speech/providers") == 0 &&
        snprintf(path, sizeof path, "%s/catalog.%s", directory, item->id) < (int)sizeof path &&
        fingerprint(item, identity, sizeof identity) == 0;
    if (cacheable && !fresh) {
        FILE *cache = fopen(path, "r");
        if (cache) {
            char saved[256];
            if (fgets(saved, sizeof saved, cache) && !strcmp(saved, identity)) {
                size_t got = fread(output, 1, MAX_OUTPUT + 1, cache); output[got] = 0;
                if (!ferror(cache) && !strncmp(output, "!failed=", 8)) {
                    char *end;
                    errno = 0;
                    long long until = strtoll(output + 8, &end, 10);
                    if (!errno && end > output + 8 && !strcmp(end, "\n") &&
                        until > now_ms() && until <= now_ms() + 30000) {
                        fclose(cache); free(output); return -1;
                    }
                }
                if (!ferror(cache) && parse_catalog(item, output, got) == 0 && voice_exists(item, item->fallback)) {
                    fclose(cache); free(output); return 0;
                }
            }
            fclose(cache);
        }
    }
    size_t size;
    if (catalog_capture(item, output, &size) < 0 || parse_catalog(item, output, size) < 0 ||
        !voice_exists(item, item->fallback)) {
        if (cacheable) cache_store(directory, path, identity, item, 1);
        free(item->voices); item->voices = NULL; item->count = 0;
        free(output); return -1;
    }
    free(output);
    if (cacheable) cache_store(directory, path, identity, item, 0);
    return 0;
}

static int refresh(const char *id) {
    char path[PATH_MAX], directory[PATH_MAX];
    if (id && !identifier(id)) return -1;
    if (np_path(directory, sizeof directory, "/run/nls-speech/providers") < 0) return -1;
    if (id) {
        if (snprintf(path, sizeof path, "%s/catalog.%s", directory, id) >= (int)sizeof path) return -1;
        return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
    }
    if (snprintf(path, sizeof path, "%s/catalog.*", directory) >= (int)sizeof path) return -1;
    glob_t paths;
    int found = glob(path, 0, NULL, &paths);
    if (found != 0 && found != GLOB_NOMATCH) return -1;
    int valid = 0;
    if (!found) for (size_t i = 0; i < paths.gl_pathc; ++i)
        if (unlink(paths.gl_pathv[i]) < 0 && errno != ENOENT) valid = -1;
    globfree(&paths); return valid;
}

static int selection_read(selection *selected) {
    strcpy(selected->synthesizer, "espeak"); strcpy(selected->voice, "en-us");
    char path[PATH_MAX];
    if (np_path(path, sizeof path, "/opt/etc/nls-audio.conf") < 0) return -1;
    FILE *file = fopen(path, "r");
    if (!file) return errno == ENOENT ? 0 : -1;
    char *line = NULL; size_t size = 0;
    while (getline(&line, &size, file) >= 0) {
        line[strcspn(line, "\r\n")] = 0;
        char *equals = strchr(line, '=');
        if (!equals) continue;
        *equals++ = 0;
        if (!identifier(equals)) continue;
        if (!strcmp(line, "synthesizer")) strcpy(selected->synthesizer, equals);
        if (!strcmp(line, "voice")) strcpy(selected->voice, equals);
    }
    int failed = ferror(file); free(line); fclose(file);
    return failed ? -1 : 0;
}

static provider *effective(selection *selected, int fresh) {
    if (selection_read(selected) < 0) return NULL;
    provider *item = find_provider(selected->synthesizer);
    if (item && catalog(item, fresh) == 0 && voice_exists(item, selected->voice)) return item;
    provider *requested = item;
    item = find_provider("espeak");
    if (!item || (item == requested && !item->voices) ||
        catalog(item, item->voices ? 0 : fresh) < 0 || !voice_exists(item, "en-us")) return NULL;
    strcpy(selected->synthesizer, "espeak"); strcpy(selected->voice, "en-us");
    return item;
}

/* The numeric audio helper uses the same stable lock and preserves these two
 * unknown keys. This writer reciprocally preserves every numeric/unknown line. */
static int selection_set(const char *field, const char *value) {
    if (!identifier(value) || (strcmp(field, "synthesizer") && strcmp(field, "voice"))) return -1;
    char directory[PATH_MAX], path[PATH_MAX], lock_path[PATH_MAX], temporary[PATH_MAX];
    if (np_path(directory, sizeof directory, "/opt/etc") < 0 || np_mkdirs(directory) < 0 ||
        np_path(path, sizeof path, "/opt/etc/nls-audio.conf") < 0 ||
        np_path(lock_path, sizeof lock_path, "/opt/etc/nls-audio.conf.lock") < 0 ||
        np_path(temporary, sizeof temporary, "/opt/etc/nls-audio.conf.tmp.XXXXXX") < 0) return -1;
    int lock = open(lock_path, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock < 0) return -1;
    int valid = -1, fd = -1;
    FILE *out = NULL, *old = NULL;
    selection selected;
    if (flock(lock, LOCK_EX) < 0) goto done;
    provider *item;
    if (!strcmp(field, "synthesizer")) {
        item = find_provider(value);
        if (!item || catalog(item, 1) < 0 || selection_read(&selected) < 0) goto done;
        int preserve_voice = !strcmp(selected.synthesizer, value) && voice_exists(item, selected.voice);
        strcpy(selected.synthesizer, value);
        if (!preserve_voice) strcpy(selected.voice, item->fallback);
    } else {
        item = effective(&selected, 1);
        if (!item || !voice_exists(item, value)) goto done;
        strcpy(selected.voice, value);
    }
    fd = mkstemp(temporary);
    if (fd < 0 || !(out = fdopen(fd, "w"))) goto done;
    old = fopen(path, "r");
    if (old) {
        char *line = NULL; size_t capacity = 0;
        while (getline(&line, &capacity, old) >= 0) {
            if (!strncmp(line, "synthesizer=", 12) || !strncmp(line, "voice=", 6)) continue;
            if (fputs(line, out) < 0) { free(line); goto done; }
            if (*line && line[strlen(line) - 1] != '\n' && fputc('\n', out) == EOF) { free(line); goto done; }
        }
        free(line);
        if (ferror(old)) goto done;
        fclose(old); old = NULL;
    } else if (errno != ENOENT) goto done;
    if (fprintf(out, "synthesizer=%s\nvoice=%s\n", selected.synthesizer, selected.voice) < 0 ||
        fflush(out) < 0 || fsync(fd) < 0) goto done;
    if (fclose(out) < 0) { out = NULL; fd = -1; goto done; }
    out = NULL; fd = -1;
    if (rename(temporary, path) < 0 || np_sync_directory(directory) < 0) goto done;
    valid = 0;
done:
    if (old) fclose(old);
    if (out) fclose(out); else if (fd >= 0) close(fd);
    unlink(temporary); flock(lock, LOCK_UN); close(lock);
    return valid;
}

static int engine_schema(provider *item, char *raw, option_schema *schema, char *parsed, size_t *size) {
    const char *args[] = {item->command, "schema", NULL};
    int result = provider_capture(item, args, raw, size);
    if (result == 2) {
        strcpy(raw, "settings\t1\n"); *size = strlen(raw);
    } else if (result != 0) return -1;
    memcpy(parsed, raw, *size + 1);
    return option_schema_read(parsed, *size, schema) ? 0 : -1;
}

static int engine_option_call(provider *item, const option_schema *schema, engine_option *option,
                         const char *value, char *output, size_t *size) {
    if (value && !option_value_valid(schema, option, value)) return -1;
    const char *args[] = {item->command, value ? "option-set" : "option-get", option->key, value, NULL};
    if (provider_capture(item, args, output, size) != 0) return -1;
    if (!value) {
        if (!*size || output[*size - 1] != '\n' || memchr(output, 0, *size)) return -1;
        output[--*size] = 0;
        if (!option_value_valid(schema, option, output)) return -1;
    }
    return 0;
}

static int engine_options_command(int argc, char **argv) {
    provider *item = find_provider(argv[2]);
    if (!item) return 1;
    char raw[MAX_OUTPUT + 1], parsed[MAX_OUTPUT + 1], output[MAX_OUTPUT + 1];
    option_schema schema; size_t size = 0;
    if (engine_schema(item, raw, &schema, parsed, &size) < 0) return 1;
    if (argc == 3 && !strcmp(argv[1], "schema")) {
        return fwrite(raw, 1, size, stdout) == size && !fflush(stdout) ? 0 : 1;
    }
    if (argc == 3 && !strcmp(argv[1], "option-values")) {
        const char *args[] = {item->command, "option-values", NULL};
        if (!schema.count) {
            return puts("values\t1") >= 0 && !fflush(stdout) ? 0 : 1;
        }
        if (provider_capture(item, args, raw, &size) != 0) return 1;
        memcpy(output, raw, size + 1);
        if (!option_values_read(output, size, &schema)) return 1;
        return fwrite(raw, 1, size, stdout) == size && !fflush(stdout) ? 0 : 1;
    }
    engine_option *option = option_find(&schema, argv[3]);
    if (!option) return 1;
    int setting = !strcmp(argv[1], "option-set");
    if (engine_option_call(item, &schema, option, setting ? argv[4] : NULL, output, &size) < 0) return 1;
    if (setting) {
        if (refresh(item->id) < 0) return 1;
        return 0;
    }
    return puts(output) >= 0 && !fflush(stdout) ? 0 : 1;
}

int main(int argc, char **argv) {
    synthesis = argc > 1 && (!strcmp(argv[1], "synthesize") || !strcmp(argv[1], "render"));
    struct sigaction action = { .sa_handler = interrupt_listing };
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    if (argc < 2 || discover() < 0) return 2;
    qsort(providers, provider_count, sizeof *providers, provider_compare);
    if ((argc == 3 && (!strcmp(argv[1], "schema") || !strcmp(argv[1], "option-values"))) ||
        (argc == 4 && !strcmp(argv[1], "option-get")) ||
        (argc == 5 && !strcmp(argv[1], "option-set"))) return engine_options_command(argc, argv);
    if ((argc == 2 || argc == 3) && !strcmp(argv[1], "refresh"))
        return refresh(argc == 3 ? argv[2] : NULL) == 0 ? 0 : 1;
    if (argc == 2 && !strcmp(argv[1], "list")) {
        for (size_t i = 0; i < provider_count; ++i)
            printf("%s\t%s\n", providers[i].id, providers[i].label);
        return 0;
    }
    selection selected;
    if (argc == 2 && !strcmp(argv[1], "catalog")) {
        /* Every voice that can be synthesized, for native speech servers.
         * A provider whose catalog fails is omitted rather than fatal. */
        for (size_t i = 0; i < provider_count; ++i) {
            provider *item = providers + i;
            if (catalog(item, 0) < 0) continue;
            for (size_t j = 0; j < item->count; ++j)
                printf("%s\t%s\t%s\t%s\t%s\t%s\n", item->id, item->label, item->voices[j].id,
                       item->voices[j].label, item->voices[j].language, item->declared);
        }
        return fflush(stdout) == 0 ? 0 : 1;
    }
    if ((argc == 2 || argc == 3) && !strcmp(argv[1], "voices")) {
        provider *item = argc == 3 ? find_provider(argv[2]) : effective(&selected, 1);
        if (!item || catalog(item, argc == 3 ? 1 : 0) < 0) return 1;
        for (size_t i = 0; i < item->count; ++i) printf("%s\t%s\n", item->voices[i].id, item->voices[i].label);
        return 0;
    }
    if (argc == 3 && !strcmp(argv[1], "get")) {
        if (strcmp(argv[2], "synthesizer") && strcmp(argv[2], "voice")) return 2;
        if (!effective(&selected, 1)) return 1;
        puts(!strcmp(argv[2], "synthesizer") ? selected.synthesizer : selected.voice); return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "set")) return selection_set(argv[2], argv[3]) == 0 ? 0 : 1;
    if ((argc == 3 && !strcmp(argv[1], "render")) ||
        (argc == 5 && !strcmp(argv[1], "synthesize"))) {
        int rate;
        const char *rate_text = argv[argc - 1];
        if (np_integer(rate_text, &rate) < 0 || !np_valid(NP_RATE, rate)) return 2;
        provider *item;
        if (argc == 5) {
            item = find_provider(argv[2]);
            if (!item || catalog(item, 0) < 0 || !voice_exists(item, argv[3])) return 1;
            strcpy(selected.voice, argv[3]);
        } else item = effective(&selected, 0);
        if (!item) return 1;
        /* Catalog children have been reaped. Restore direct cancellation
         * before the exec handoff so a newly arriving signal cannot be
         * recorded by a handler and then lost when exec resets handlers. */
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        signal(SIGHUP, SIG_DFL);
        propagate_interrupt();
        clear_loader();
        /* Preserve the worker's cancellation process group. */
        execl(item->command, item->command, "synthesize", selected.voice, rate_text, (char *)NULL);
        perror("speech provider"); return 1;
    }
    return 2;
}
