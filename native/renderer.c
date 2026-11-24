/* Convert provider WAV to the native server's mono signed 16-bit 22050 Hz PCM.
 * The adapter controls this process group, including the provider and its children.
 */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

static uint16_t u16(const unsigned char *p) { return p[0] | (uint16_t)p[1] << 8; }
static uint32_t u32(const unsigned char *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }
static int exact(FILE *f, void *p, size_t n) { return fread(p, 1, n, f) == n ? 0 : -1; }

typedef struct { FILE *file; uint32_t remaining, rate; unsigned channels; int streaming; } Wave;

static int header(Wave *w) {
    unsigned char bytes[40];
    if (exact(w->file, bytes, 12) || memcmp(bytes, "RIFF", 4) || memcmp(bytes + 8, "WAVE", 4)) return -1;
    unsigned scanned = 12; int format = 0;
    while (scanned < 65536) {
        if (exact(w->file, bytes, 8)) return -1;
        uint32_t length = u32(bytes + 4); scanned += 8;
        if (!memcmp(bytes, "data", 4)) {
            if (!format) return -1;
            w->remaining = length;
            w->streaming = length >= 0x7fff0000U;
            return 0;
        }
        if (length > 65536 - scanned) return -1;
        if (!memcmp(bytes, "fmt ", 4)) {
            if (format || length < 16 || exact(w->file, bytes, 16)) return -1;
            w->channels = u16(bytes + 2); w->rate = u32(bytes + 4);
            if (u16(bytes) != 1 || (w->channels != 1 && w->channels != 2) ||
                w->rate < 8000 || w->rate > 192000 || u16(bytes + 14) != 16 ||
                u16(bytes + 12) != w->channels * 2 || u32(bytes + 8) != w->rate * w->channels * 2) return -1;
            format = 1; length -= 16; scanned += 16;
        }
        unsigned padding = length & 1;
        for (uint32_t i = 0; i < length + padding; ++i) if (fgetc(w->file) == EOF) return -1;
        scanned += length + padding;
    }
    return -1;
}

/* 1=frame, 0=end, -1=malformed/truncated. Placeholder lengths end at EOF. */
static int frame(Wave *w, int *sample) {
    unsigned char bytes[4]; size_t n = w->channels * 2;
    if (!w->streaming && !w->remaining) return 0;
    if (!w->streaming && w->remaining < n) return -1;
    size_t got = fread(bytes, 1, n, w->file);
    if (!got && w->streaming && !ferror(w->file)) return 0;
    if (got != n) return -1;
    w->remaining -= (uint32_t)n;
    *sample = (int16_t)u16(bytes);
    if (w->channels == 2) *sample = (*sample + (int16_t)u16(bytes + 2)) / 2;
    return 1;
}

static int convert(FILE *input) {
    Wave w = {.file = input};
    if (header(&w)) return -1;
    int left, right, have;
    int initial=frame(&w,&left);if(initial<0)return -1;if(!initial)return 0;
    have = frame(&w, &right); if (have < 0) return -1;
    if (!have) right = left;
    uint64_t source = 0, position = 0, count = 0;
    unsigned char output[1024]; size_t used = 0;
    for (;;) {
        while (position / 22050 > source) {
            if (!have) goto done;
            left = right; ++source;
            have = frame(&w, &right); if (have < 0) return -1;
            if (!have) right = left;
        }
        /* Limit a faulty provider to ten minutes of PCM per submitted segment. */
        if (++count > 22050U * 600U) return -1;
        int sample = left + (int)(((int64_t)right - left) * (position % 22050) / 22050);
        output[used++] = (unsigned char)sample;
        output[used++] = (unsigned char)((uint16_t)sample >> 8);
        if (used == sizeof output) {
            if (fwrite(output, 1, used, stdout) != used || fflush(stdout)) return -1;
            used = 0;
        }
        position += w.rate;
    }
done:
    return fwrite(output, 1, used, stdout) == used && !fflush(stdout) ? 0 : -1;
}

int main(int argc, char **argv) {
    if (argc != 4) return 2;
    /* Do not retain the native daemon's sockets/devices in engine children.
     * /proc also works on the reader's older kernel. */
    DIR *directory=opendir("/proc/self/fd");
    if(!directory)return 1;
    struct dirent *entry;
    while((entry=readdir(directory))) {
        char *end;long fd=strtol(entry->d_name,&end,10);
        if(!*end&&fd>=3&&fd!=dirfd(directory))close((int)fd);
    }
    closedir(directory);
    const char *helper = getenv("BREAD_SPEECH_PROVIDERS");
    if (!helper || !*helper) helper = "/opt/lib/bread-speech-common/providers";
    int pipefd[2]; if (pipe(pipefd)) return 1;
    pid_t child = fork();
    if (child < 0) { close(pipefd[0]); close(pipefd[1]); return 1; }
    if (!child) {
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) _exit(126);
        close(pipefd[1]);
        unsetenv("LD_PRELOAD"); unsetenv("LD_LIBRARY_PATH"); unsetenv("LD_AUDIT");
        execl(helper, helper, "synthesize", argv[1], argv[2], argv[3], (char *)NULL);
        _exit(127);
    }
    close(pipefd[1]);
    FILE *input = fdopen(pipefd[0], "rb");
    int result = input ? convert(input) : -1;
    if(!result) {
        /* RIFF permits chunks after data. Drain a bounded trailer so closing
         * our pipe cannot turn otherwise valid speech into provider SIGPIPE. */
        unsigned char extra[4096];size_t total=0,got;
        while((got=fread(extra,1,sizeof extra,input)))if((total+=got)>1048576){result=-1;break;}
        if(ferror(input))result=-1;
    }
    if (input) fclose(input); else close(pipefd[0]);
    if (result) kill(child, SIGKILL);
    int status; pid_t waited;
    do { waited = waitpid(child, &status, 0); } while (waited < 0 && errno == EINTR);
    return !result && waited == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : 1;
}
