/* Per-process native Settings loader. No vendor or global linker files change. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef NLS_SETTINGS_VERSION
#define NLS_SETTINGS_VERSION "@VERSION@"
#endif
#ifndef LAUNCHER_PACKAGE
#define LAUNCHER_PACKAGE "enhanced-speech-settings"
#define LAUNCHER_EXECUTABLE "SystemSettings"
#define LAUNCHER_ADAPTER "adapter-"
#endif
#ifndef LAUNCHER_LIBRARY
#define LAUNCHER_LIBRARY LAUNCHER_PACKAGE
#endif

static int adapter_token(const char *token, const char *prefix) {
    size_t length = strlen(token), head = strlen(prefix);
    return length > head + 3 && !strncmp(token, prefix, head) &&
        !strchr(token + head, '/') && !strcmp(token + length - 3, ".so");
}

static int nls_profile(const char *root) {
    char path[PATH_MAX], product[64], version[64], extra[2];
    if (snprintf(path, sizeof path, "%s/etc/sw-versions", root) >= (int)sizeof path) return 0;
    FILE *file = fopen(path, "r");
    if (!file) return 0;
    int count = fscanf(file, "%63s%63s%1s", product, version, extra);
    int failed = ferror(file);
    fclose(file);
    return !failed && count == 2 && !strcmp(product, "NLS_eReader") && (!strcmp(version, "3.0.1_build3486") || !strcmp(version, "3.1.0_build4432"));
}

int main(int argc, char **argv) {
    const char *root = getenv("NLS_AUDIO_ROOT");
    if (!root) root = "";
    char stock[PATH_MAX], prefix[PATH_MAX], adapter[PATH_MAX];
    if (snprintf(stock, sizeof stock, "%s/run/%s/stock/%s", root, LAUNCHER_PACKAGE, LAUNCHER_EXECUTABLE) >= (int)sizeof stock ||
        snprintf(prefix, sizeof prefix, "%s/opt/lib/%s/%s", root, LAUNCHER_LIBRARY, LAUNCHER_ADAPTER) >= (int)sizeof prefix ||
        snprintf(adapter, sizeof adapter, "%s%s.so", prefix, NLS_SETTINGS_VERSION) >= (int)sizeof adapter) {
        fputs("enhanced-speech-settings: path too long\n", stderr); return 126;
    }
    const char *family[] = {"nls-speech", "nls-audio"};
    const char *canonical[] = {"/opt/lib/nls-speech/adapter-", "/opt/lib/nls-audio/adapter-"};
    char optional_prefix[2][PATH_MAX], current[2][PATH_MAX];
    int eligible[2] = {0, 0}, allow_nls = nls_profile(root);
    for (unsigned i = 0; i < 2; ++i) {
        if (snprintf(optional_prefix[i], sizeof optional_prefix[i], "%s/opt/lib/%s/adapter-", root, family[i]) >= (int)sizeof optional_prefix[i] ||
            snprintf(current[i], sizeof current[i], "%s%s.so", optional_prefix[i], NLS_SETTINGS_VERSION) >= (int)sizeof current[i]) {
            fputs("enhanced-speech-settings: path too long\n", stderr); return 126;
        }
        struct stat installed;
        eligible[i] = allow_nls && !stat(current[i], &installed) &&
            S_ISREG(installed.st_mode) && !access(current[i], R_OK);
    }
    struct stat original, self;
    if (lstat(stock, &original) || !S_ISREG(original.st_mode) ||
        stat("/proc/self/exe", &self) ||
        (original.st_dev == self.st_dev && original.st_ino == self.st_ino)) {
        fputs("enhanced-speech-settings: preserved stock executable unavailable\n", stderr); return 126;
    }
    const char *inherited = getenv("LD_PRELOAD");
    char *tokens = strdup(inherited ? inherited : "");
    /* A current optional path may be longer than the inherited version it replaces. */
    size_t capacity = strlen(adapter) + (inherited ? strlen(inherited) : 0) + sizeof current + 4;
    char *preload = malloc(capacity);
    if (!tokens || !preload) { free(tokens); free(preload); return 126; }
    strcpy(preload, adapter);
    char *save = NULL;
    for (char *token = strtok_r(tokens, ": \t\r\n", &save); token; token = strtok_r(NULL, ": \t\r\n", &save)) {
        /* Strip managed adapter versions; the installed optional adapters are added below
         * even when Baker or Monit supplied no preload environment at all. */
        if (adapter_token(token, prefix) ||
            adapter_token(token, "/opt/lib/" LAUNCHER_LIBRARY "/" LAUNCHER_ADAPTER) ||
            adapter_token(token, "/opt/lib/" LAUNCHER_PACKAGE "/" LAUNCHER_ADAPTER)) continue;
        if (!strcmp(LAUNCHER_EXECUTABLE,"audioserver") &&
            (!strcmp(token,"/opt/openevv/libopenevv-nsc.so") || !strcmp(token,"/opt/openevv/libopenevv-nsc-trace.so"))) continue;
        const char *keep = token;
        for (unsigned i = 0; i < 2; ++i) {
            if (!adapter_token(token, optional_prefix[i]) && !adapter_token(token, canonical[i])) continue;
            keep = NULL;
            break;
        }
        if (keep) { strcat(preload, ":"); strcat(preload, keep); }
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (eligible[i]) { strcat(preload, ":"); strcat(preload, current[i]); }
    }
    if (setenv("LD_PRELOAD", preload, 1) || unsetenv("LD_LIBRARY_PATH")) {
        perror("enhanced-speech-settings: environment"); free(tokens); free(preload); return 126;
    }
    if (eligible[0]) {
        char socket[PATH_MAX];
        if (snprintf(socket, sizeof socket, "%s/run/nls-audio/capture.sock", root) >= (int)sizeof socket) {
            fputs("enhanced-speech-settings: socket path too long\n", stderr); free(tokens); free(preload); return 126;
        }
        if (setenv("NLS_AUDIO_CAPTURE_PROMPTS", "1", 1) || setenv("NLS_AUDIO_CAPTURE_SOCKET", socket, 1)) {
            perror("enhanced-speech-settings: capture environment"); free(tokens); free(preload); return 126;
        }
    }
    free(tokens); free(preload);
    argv[0] = (char *)LAUNCHER_EXECUTABLE;
    (void)argc;
    execv(stock, argv);
    perror("enhanced-speech-settings: exec stock SystemSettings");
    return errno == ENOENT ? 127 : 126;
}
