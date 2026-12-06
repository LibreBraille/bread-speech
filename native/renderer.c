/* Convert provider WAV to the native server's mono signed 16-bit 22050 Hz PCM.
 * The adapter controls this process group, including the provider and its children.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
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

/* Band-limited resampling to 22050 Hz. Each output sample is a windowed-sinc
 * (Blackman) sum over the input around its position, with the cutoff just
 * below the lower of the two Nyquist frequencies. Straight-line interpolation
 * left the spectral images of an 11025 Hz voice between 5.5 and 11 kHz, which
 * sounded harsh and scratchy on the reader's speaker. Edges repeat the first and
 * last sample, so a constant signal stays constant. */
#define OUT_RATE 22050U
#define PHASES 256
#define LOBES 8
#define WINDOW 1024
typedef struct { float *taps; int half; } Filter;

static int make_filter(Filter *f, uint32_t rate) {
    double cutoff = 0.45 * (rate > OUT_RATE ? (double)OUT_RATE / rate : 1.0);
    f->half = (int)ceil(LOBES / (2 * cutoff));
    int width = 2 * f->half;
    f->taps = malloc(sizeof *f->taps * (size_t)(PHASES + 1) * (size_t)width);
    if (!f->taps) return -1;
    for (int p = 0; p <= PHASES; ++p) {
        float *row = f->taps + (size_t)p * (size_t)width; double sum = 0;
        for (int j = 0; j < width; ++j) {
            double x = (j - f->half + 1) - (double)p / PHASES, u = x / f->half, y = 2 * cutoff * x;
            double sinc = y == 0 ? 1 : sin(M_PI * y) / (M_PI * y);
            double window = fabs(u) >= 1 ? 0 : 0.42 + 0.5 * cos(M_PI * u) + 0.08 * cos(2 * M_PI * u);
            row[j] = (float)(sinc * window); sum += row[j];
        }
        for (int j = 0; j < width; ++j) row[j] = (float)(row[j] / sum);
    }
    return 0;
}

static int emit(unsigned char *output, size_t *used, int sample) {
    output[(*used)++] = (unsigned char)sample;
    output[(*used)++] = (unsigned char)((uint16_t)sample >> 8);
    if (*used < 1024) return 0;
    if (fwrite(output, 1, *used, stdout) != *used || fflush(stdout)) return -1;
    *used = 0; return 0;
}

static int convert(FILE *input) {
    Wave w = {.file = input};
    if (header(&w)) return -1;
    unsigned char output[1024]; size_t used = 0;
    int sample, have;
    if (w.rate == OUT_RATE) {
        uint64_t count = 0;
        while ((have = frame(&w, &sample)) > 0) {
            if (++count > OUT_RATE * 600U || emit(output, &used, sample)) return -1;
        }
        if (have < 0) return -1;
        return fwrite(output, 1, used, stdout) == used && !fflush(stdout) ? 0 : -1;
    }
    Filter f;
    if (make_filter(&f, w.rate)) return -1;
    int result = -1, width = 2 * f.half;
    /* window[0] holds input sample number base; filled counts those held. */
    static int window[WINDOW]; uint64_t base = 0; size_t filled = 0; int ended = 0, first = 0, last = 0;
    uint64_t total = 0, position = 0, count = 0;
    for (;;) {
        uint64_t source = position / OUT_RATE;
        while (!ended && base + filled <= source + (uint64_t)f.half) {
            if (filled == WINDOW) {
                uint64_t keep = source + 1 - (uint64_t)f.half > base ? source + 1 - (uint64_t)f.half : base;
                size_t drop = (size_t)(keep - base);
                memmove(window, window + drop, (filled - drop) * sizeof *window);
                filled -= drop; base = keep;
            }
            have = frame(&w, &sample);
            if (have < 0) goto done;
            if (!have) { ended = 1; break; }
            if (!total) first = sample;
            last = sample; window[filled++] = sample; ++total;
        }
        if (source >= total) break;
        /* Limit a faulty provider to ten minutes of PCM per submitted segment. */
        if (++count > OUT_RATE * 600U) goto done;
        unsigned phase = (unsigned)((position % OUT_RATE) * PHASES / OUT_RATE);
        const float *row = f.taps + (size_t)phase * (size_t)width;
        float sum = 0;
        for (int j = 0; j < width; ++j) {
            int64_t k = (int64_t)source + j - f.half + 1;
            sum += row[j] * (float)(k < 0 ? first : (uint64_t)k >= total ? last : window[k - (int64_t)base]);
        }
        long rounded = lrintf(sum);
        if (emit(output, &used, rounded > 32767 ? 32767 : rounded < -32768 ? -32768 : (int)rounded)) goto done;
        position += w.rate;
    }
    result = fwrite(output, 1, used, stdout) == used && !fflush(stdout) ? 0 : -1;
done:
    free(f.taps);
    return result;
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
