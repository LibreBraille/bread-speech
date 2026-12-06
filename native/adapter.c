/* Provider-neutral NSC 12.100 interposition for Braille Reader 2.6 build5120.
 * The native server keeps its queues, tagged buffers, callbacks and audio output.
 * NLS uses its existing capture/worker backend with the same provider registry.
 */
#define _GNU_SOURCE
#include "catalog.h"
#include "tags.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef void *H;
typedef struct { uint32_t size; unsigned char *data; } Sound;
typedef struct {
    int (*speech)(const unsigned char *, unsigned, Sound *, void *);
    int (*event)(unsigned, unsigned, const void *, void *);
    unsigned long mask; int sync; Sound sound; void *user;
} Exec;
typedef struct { uint32_t size; void *user; } TextEvent;
_Static_assert(sizeof(void *) != 4 || sizeof(Exec) == 28, "NSC execution ABI");
_Static_assert(sizeof(void *) != 4 || sizeof(TextEvent) == 8, "NSC event ABI");

#ifdef BREAD_SPEECH_TEST
extern void *bread_test_resolve(const char *);
#define LOOKUP(name) bread_test_resolve(name)
#else
#define LOOKUP(name) dlsym(RTLD_NEXT, name)
#endif
#define REAL(ret, name, args) ret (*real)args = (ret (*)args)LOOKUP(#name); if (!real) return -2

static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t catalogue_once = PTHREAD_ONCE_INIT;
static BreadVoice *voices;
static size_t voice_count;

static void load_catalogue(void) {
    const char *path = getenv("BREAD_SPEECH_CATALOG");
    if (!path || !*path) path = "/run/nls-speech/catalog";
    FILE *file = fopen(path, "r"); if (!file) return;
    BreadVoice *items = calloc(BREAD_MAX_VOICES, sizeof *items);
    size_t count = 0;
    if (items && !bread_catalog(file, items, &count)) { voices = items; voice_count = count; }
    else free(items);
    fclose(file);
}

static const BreadVoice *find_voice(const char *name) {
    pthread_once(&catalogue_once, load_catalogue);
    if (name) for (size_t i = 0; i < voice_count; ++i) if (!strcmp(name, voices[i].name)) return voices + i;
    return NULL;
}

/* NSC uses Windows language IDs. The string at +0x315 is the native ISO locale.
 * Unknown languages retain their ISO locale and use neutral numeric language 0.
 */
static int language(const char *locale) {
    static const struct { const char *locale; int id; } map[] = {
        {"en-US",0x409},{"en-GB",0x809},{"de-DE",0x407},{"fr-FR",0x40c},
        {"es-ES",0x40a},{"it-IT",0x410},{"pt-BR",0x416},{"pt-PT",0x816},
        {"ru-RU",0x419},{"nl-NL",0x413},{"nl-BE",0x813},{"pl-PL",0x415},
        {"cs-CZ",0x405},{"da-DK",0x406},{"fi-FI",0x40b},{"sv-SE",0x41d},
        {"tr-TR",0x41f},{"nb-NO",0x414},{"is-IS",0x40f},
        {"es-MX",0x80a},{"fr-CA",0xc0c},{"zh-CN",0x804},{"zh-TW",0x404},
        {"ja-JP",0x411},{"ko-KR",0x412},{"ar-SA",0x401},{"he-IL",0x40d},
        {"hu-HU",0x40e},{"el-GR",0x408},{"uk-UA",0x422}
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; ++i) if (!strcmp(locale, map[i].locale)) return map[i].id;
    if(strlen(locale)==2)for(size_t i=0;i<sizeof map/sizeof *map;++i)if(!strncmp(locale,map[i].locale,2))return map[i].id;
    return 0;
}

typedef struct Enumeration {
    H native; unsigned char model[0x618]; size_t position;
    int frequency, language, gender, exhausted; char name[256];
    struct Enumeration *next;
} Enumeration;
static Enumeration *enumerations;

static int append_voice(Enumeration *e, void *data) {
    while (e->position < voice_count) {
        const BreadVoice *v = voices + e->position++;
        if ((*e->name && strcmp(e->name, v->name)) ||
            (e->frequency && e->frequency != 22050) ||
            (e->language && e->language != language(v->locale)) ||
            (e->gender && e->gender != ((int32_t *)e->model)[0])) continue;
        memcpy(data, e->model, sizeof e->model);
        const unsigned offsets[] = {0x18, 0x117, 0x216, 0x315};
        for (unsigned i = 0; i < 4; ++i) {
            char *p = (char *)data + offsets[i]; memset(p, 0, 255);
            strcpy(p, i == 3 ? v->locale : v->name);
        }
        int32_t *fields = data; fields[1] = language(v->locale); fields[2] = fields[4] = 22050;
        return 0;
    }
    return 1;
}

int nscFindFirstVoice(H srv, const char *name, int freq, int lang, int gender, void *data, H *out) {
    REAL(int, nscFindFirstVoice, (H,const char *,int,int,int,void *,H *));
    pthread_once(&catalogue_once, load_catalogue);
    if (!voice_count || !data || !out) return real(srv,name,freq,lang,gender,data,out);
    Enumeration *e = calloc(1, sizeof *e); if (!e) return -4;
    e->frequency = freq; e->language = lang; e->gender = gender;
    if (name && strlen(name) >= sizeof e->name) { free(e); return -24; }
    if (name) strcpy(e->name, name);
    int result = real(srv,name,freq,lang,gender,data,&e->native);
    if (result != 0 && result != 1) { free(e); return result; }
    /* A filtered native enumeration can be empty while an external voice matches. */
    H model_handle = NULL;
    int template_result = real(srv,NULL,0,0,0,e->model,&model_handle);
    if (model_handle) {
        int (*close_find)(H) = (int (*)(H))LOOKUP("nscCloseFindVoice");
        if (close_find) close_find(model_handle);
    }
    if (template_result) { H native = e->native; free(e); *out = native; return result; }
    e->exhausted = result == 1;
    if (result) result = append_voice(e, data);
    if(result) {
        int(*close_find)(H)=(int(*)(H))LOOKUP("nscCloseFindVoice");
        if(e->native&&close_find)close_find(e->native);
        free(e);*out=NULL;return result;
    }
    pthread_mutex_lock(&mutex); e->next = enumerations; enumerations = e; pthread_mutex_unlock(&mutex);
    *out = e; return result;
}

int nscFindNextVoice(H handle, void *data) {
    REAL(int, nscFindNextVoice, (H,void *));
    if (!data) return -24;
    pthread_mutex_lock(&mutex);
    Enumeration *e; for (e = enumerations; e && e != handle; e = e->next) {}
    if (!e) { pthread_mutex_unlock(&mutex); return real(handle, data); }
    int result = e->exhausted ? 1 : real(e->native, data);
    if (result == 1) { e->exhausted = 1; result = append_voice(e, data); }
    pthread_mutex_unlock(&mutex); return result;
}

int nscCloseFindVoice(H handle) {
    REAL(int, nscCloseFindVoice, (H));
    pthread_mutex_lock(&mutex);
    Enumeration **p = &enumerations;
    while (*p && *p != handle) p = &(*p)->next;
    Enumeration *e = *p;
    H native = e ? e->native : handle;
    if (e) { *p = e->next; free(e); }
    pthread_mutex_unlock(&mutex); return native ? real(native) : 0;
}

typedef struct Text {
    char *value; size_t length, cursor; void *user; unsigned long generation;
    size_t segment_start; uint32_t pcm_bytes; unsigned silence; int started, spelling, native;
    /* Word starts in the current segment, as offsets into value, and the
     * segment's PCM so far: word events are placed within it by estimate. */
    size_t words[260]; unsigned word_total, word_next; uint32_t segment_pcm;
    struct Text *next;
} Text;
typedef struct Channel {
    H server, handle; uint32_t id; const BreadVoice *voice;
    unsigned refs; int closed, stopped, paused, executing, speed, output;
    unsigned pcm_per_char, pcm_rate; /* last segment's PCM bytes per text byte, at that rate */
    pid_t child; unsigned long generation;
    pthread_t executor; int deferred_close, deferred_unlock;
    size_t queued, pending, have, offset; unsigned char pcm[4096];
    Text *head, *tail, *active; struct Channel *next;
} Channel;
static Channel *channels;
static pthread_cond_t idle = PTHREAD_COND_INITIALIZER;

static Channel *acquire(H handle) {
    if (!handle) return NULL;
    Channel *c;
    for (c = channels; c; c = c->next) if (!c->closed && c->handle == handle) { ++c->refs; break; }
    return c;
}
static void release(Channel *c) {
    if (!c || --c->refs || !c->closed) return;
    Channel **p = &channels; while (*p && *p != c) p = &(*p)->next;
    if (*p) *p = c->next;
    free(c);
}
static void free_text(Text *t) { free(t->value); free(t); }
static void clear_text(Channel *c) {
    Text *t;
    while ((t = c->head)) { c->head = t->next; free_text(t); }
    c->tail = NULL; c->queued = c->pending = 0;
}
static void reap(pid_t pid) {
    int status; if (pid > 0) while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
}
typedef struct { pid_t child; int output; } Retired;
static Retired detach_stream(Channel *c) {
    Retired retired = {c->child,c->output};
    if (c->child > 0) kill(-c->child,SIGKILL);
    c->child = 0; c->output = -1; c->have = c->offset = 0;
    return retired;
}
static void retire(Retired retired) {
    if (retired.output >= 0) close(retired.output);
    reap(retired.child);
}
static Retired stop_channel(Channel *c) {
    Retired retired = {0,-1};
    c->stopped = 1; c->paused = 0; ++c->generation;
    if (c->child > 0) kill(-c->child, SIGKILL);
    clear_text(c);
    if (!c->executing && c->active) {
        retired = detach_stream(c);
        free_text(c->active); c->active = NULL; c->have = c->offset = 0;
    }
    return retired;
}

int nscInitChannel(H srv, const char *voice, int freq, int coding, H dispatcher, uint32_t *out, const char *extra) {
    REAL(int,nscInitChannel,(H,const char *,int,int,H,uint32_t *,const char *));
    const BreadVoice *v = find_voice(voice);
    int missing=voice&&!strncmp(voice,"bread-",6)&&!v;
    if (!v&&!missing) return real(srv,voice,freq,coding,dispatcher,out,extra);
    if (!out || (freq && freq != 22050) || coding) return -24;
    int (*first)(H,const char *,int,int,int,void *,H *) = (int (*)(H,const char *,int,int,int,void *,H *))LOOKUP("nscFindFirstVoice");
    int (*close_find)(H) = (int (*)(H))LOOKUP("nscCloseFindVoice");
    if (!first || !close_find) return -2;
    unsigned char model[0x618]; H enumeration = NULL;
    int result = first(srv,NULL,0,v?language(v->locale):0,0,model,&enumeration);
    if (enumeration) close_find(enumeration);
    if (result) {
        enumeration = NULL; result = first(srv,NULL,0,0,0,model,&enumeration);
        if (enumeration) close_find(enumeration);
    }
    if (result || !memchr(model + 0x216, 0, 255)) return -2;
    if(missing)return real(srv,(char *)model+0x216,22050,coding,dispatcher,out,extra);
    Channel *c = calloc(1, sizeof *c); if (!c) return -4;
    result = real(srv,(char *)model+0x216,22050,coding,dispatcher,out,extra);
    if (result) { free(c); return result; }
    c->server = srv; c->id = *out; c->voice = v; c->speed = 100; c->output = -1;
    pthread_mutex_lock(&mutex); c->next = channels; channels = c; pthread_mutex_unlock(&mutex);
    return 0;
}

int nscLockChannel(H srv, uint32_t id, H dispatcher, H *out) {
    REAL(int,nscLockChannel,(H,uint32_t,H,H *));
    int result = real(srv,id,dispatcher,out);
    if (!result && out) {
        pthread_mutex_lock(&mutex);
        for (Channel *c = channels; c; c = c->next) if (c->handle == *out) c->handle = NULL;
        for (Channel *c = channels; c; c = c->next) if (!c->closed && c->server == srv && c->id == id) {
            c->handle = *out; c->stopped = 0; break;
        }
        pthread_mutex_unlock(&mutex);
    }
    return result;
}

int nscAddTextEx(H handle, const char *encoding, const void *text, size_t size, void *user) {
    REAL(int,nscAddTextEx,(H,const char *,const void *,size_t,void *));
    pthread_mutex_lock(&mutex); Channel *c = acquire(handle);
    if (!c) { pthread_mutex_unlock(&mutex); return real(handle,encoding,text,size,user); }
    int result = -24;
    if (text && encoding && !strcmp(encoding,"UTF-8") && size <= 1048576 &&
        c->queued <= 1048576 - size && c->pending < 256 && !memchr(text,0,size)) {
        Text *t = calloc(1, sizeof *t);
        if (t) t->value = strndup(text,size);
        if (t && t->value) {
            t->length = strlen(t->value); t->user = user; t->generation = c->generation;
            c->stopped = 0; c->queued += t->length; ++c->pending;
            if (c->tail) c->tail->next = t; else c->head = t;
            c->tail = t; result = 0;
        } else { free(t); result = -4; }
    }
    release(c); pthread_mutex_unlock(&mutex); return result;
}

static int event_for(Exec *e, unsigned id, void *user) {
    TextEvent data = {sizeof data,user};
    return e->event && (e->mask&0x20) ? e->event(id,sizeof data,&data,e->user) : 0;
}
static long long now_ms(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

extern char **environ;
/* Native spelling and pause tags are parsed here, once for every provider.
 * Segments are phrases even when the server tracks words: a request per word
 * makes the engine speak each word as its own utterance, with a pause and a
 * falling tone after every one. The word starts are kept so that render can
 * report them as the phrase's audio reaches them.
 */
static size_t prepare_segment(Text *t, char *output, int word_tracking) {
    size_t used = 0; int after_space = 1; t->segment_start = t->cursor;
    t->word_total = t->word_next = 0; t->segment_pcm = 0;
    while (t->cursor < t->length && used < 512) {
        size_t at = t->cursor, size; unsigned value;
        int tag = t->value[at] == '\\' ? bread_tag(t->value+at, t->length-at, &size, &value) : BREAD_TAG_NONE;
        if (tag == BREAD_TAG_SPELL) {
            if (used) break;
            t->spelling = (int)value; t->cursor += size; t->segment_start = t->cursor; continue;
        }
        if (tag == BREAD_TAG_PAUSE) {
            if (used) break;
            t->cursor = at+size; t->silence = value*22050U/1000U*2U; break;
        }
        unsigned char c = (unsigned char)t->value[at];
        size_t width = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        if (!width || width > t->length-at) break;
        int valid = 1; for (size_t i = 1; i < width; ++i) if (((unsigned char)t->value[at+i]&0xc0) != 0x80) valid = 0;
        if (!valid) break;
        int space = c==' ' || c=='\t' || c=='\r' || c=='\n';
        if (!used && space) { ++t->cursor; t->segment_start=t->cursor; continue; }
        if (word_tracking && !space && after_space && t->word_total < sizeof t->words / sizeof *t->words) t->words[t->word_total++] = at;
        after_space = space;
        memcpy(output+used,t->value+at,width); used += width; t->cursor += width;
        if (t->spelling) { if (word_tracking) break; output[used++]=' '; }
        if (used >= 384 && c==' ') break;
        if (used >= 128 && (c=='.' || c=='!' || c=='?' || c=='\n')) break;
    }
    output[used] = 0;
    return used;
}

static int rate_of(Channel *c) {
    pthread_mutex_lock(&mutex); int speed = 180*c->speed/100; pthread_mutex_unlock(&mutex);
    return speed < 80 ? 80 : speed > 450 ? 450 : speed;
}
static int spawn_renderer(Channel *c, Text *t, const char *text, size_t length) {
    const char *renderer = getenv("BREAD_SPEECH_RENDERER");
    if (!renderer || !*renderer) renderer = "/opt/lib/bread-native-speech/renderer";
    char temporary[]="/tmp/bread-speech.XXXXXX";
    int input_fd=mkostemp(temporary,O_CLOEXEC); if(input_fd<0)return -4;
    unlink(temporary); FILE *input=fdopen(input_fd,"w+b");
    if(!input){close(input_fd);return -4;}
    if (fwrite(text,1,length,input) != length || fflush(input) || fseek(input,0,SEEK_SET)) { fclose(input); return -4; }
    int pipefd[2]; if (pipe2(pipefd,O_CLOEXEC)) { fclose(input); return -4; }
    int speed = rate_of(c);
    char rate[16]; snprintf(rate,sizeof rate,"%d",speed);
    char *argv[] = {(char *)renderer,(char *)c->voice->engine,(char *)c->voice->voice,rate,NULL};
    /* Audioserver is multithreaded: provide native runtime context only in the
     * child's explicit environment, replacing any inherited backend context. */
    const char *root=getenv("NLS_AUDIO_ROOT");if(!root)root="";
    char *runtime=NULL;
    if(asprintf(&runtime,"BREAD_SPEECH_RUN=%s/run/nls-speech",root)<0){close(pipefd[0]);close(pipefd[1]);fclose(input);return -4;}
    size_t count = 0; while (environ[count]) ++count;
    char **env = calloc(count+2,sizeof *env); if (!env) { free(runtime);close(pipefd[0]);close(pipefd[1]);fclose(input);return -4; }
    size_t used = 0;
    for (size_t i = 0; i < count; ++i) if (strncmp(environ[i],"LD_",3) && strncmp(environ[i],"GLIBC_TUNABLES=",15) &&
        strncmp(environ[i],"BREAD_SPEECH_RUN=",17) && strncmp(environ[i],"NLS_SPEECH_RUN=",15)) env[used++] = environ[i];
    env[used++]=runtime;
    posix_spawn_file_actions_t actions; posix_spawnattr_t attributes;
    int error = posix_spawn_file_actions_init(&actions);
    int attrs_ready = 0, actions_ready = !error;
    if (!error) { error = posix_spawnattr_init(&attributes); attrs_ready = !error; }
    if (!error) error = posix_spawn_file_actions_adddup2(&actions,fileno(input),STDIN_FILENO);
    if (!error) error = posix_spawn_file_actions_adddup2(&actions,pipefd[1],STDOUT_FILENO);
    if (!error) error = posix_spawn_file_actions_addclose(&actions,pipefd[0]);
    if (!error) error = posix_spawn_file_actions_addclose(&actions,pipefd[1]);
    sigset_t defaults, mask; sigemptyset(&defaults); sigemptyset(&mask);
    sigaddset(&defaults,SIGCHLD);sigaddset(&defaults,SIGPIPE);sigaddset(&defaults,SIGTERM);sigaddset(&defaults,SIGHUP);sigaddset(&defaults,SIGINT);
    if (!error) error = posix_spawnattr_setsigdefault(&attributes,&defaults);
    if (!error) error = posix_spawnattr_setsigmask(&attributes,&mask);
    if (!error) error = posix_spawnattr_setflags(&attributes,POSIX_SPAWN_SETPGROUP|POSIX_SPAWN_SETSIGDEF|POSIX_SPAWN_SETSIGMASK);
    if (!error) error = posix_spawnattr_setpgroup(&attributes,0);
    pid_t pid = 0;
    if (!error) error = posix_spawn(&pid,renderer,&actions,&attributes,argv,env);
    if (actions_ready) posix_spawn_file_actions_destroy(&actions);
    if (attrs_ready) posix_spawnattr_destroy(&attributes);
    free(env); free(runtime);close(pipefd[1]); fclose(input);
    if (error) { close(pipefd[0]); return -4; }
    pthread_mutex_lock(&mutex);
    c->child = pid; c->output = pipefd[0]; c->have = c->offset = 0;
    if (c->stopped || c->generation != t->generation) kill(-pid,SIGKILL);
    pthread_mutex_unlock(&mutex); return 0;
}

typedef struct {Channel *channel;Text *text;Exec *original;} NativeExecution;
static int native_speech(const unsigned char *data,unsigned size,Sound *sound,void *user) {
    NativeExecution *context=user;Channel *c=context->channel;
    pthread_mutex_lock(&mutex);int stopped=c->closed||c->stopped||c->generation!=context->text->generation;int paused=c->paused;pthread_mutex_unlock(&mutex);
    if(stopped)return -1;
    if(paused){int(*pause)(H)=(int(*)(H))LOOKUP("nscPauseChannel");if(pause)pause(c->handle);return 0;}
    Exec *e=context->original;return e->speech?e->speech(data,size,sound,e->user):-1;
}
static int native_event(unsigned id,unsigned size,const void *data,void *user) {
    NativeExecution *context=user;Channel *c=context->channel;
    pthread_mutex_lock(&mutex);int stopped=c->closed||c->stopped||c->generation!=context->text->generation;pthread_mutex_unlock(&mutex);
    Exec *e=context->original;return !stopped&&e->event?e->event(id,size,data,e->user):0;
}
static int native_fallback(Channel *c,Text *t,Exec *e) {
    int (*add)(H,const char *,const void *,size_t,void *)=(int (*)(H,const char *,const void *,size_t,void *))LOOKUP("nscAddTextEx");
    int (*exec)(H,Exec *)=(int (*)(H,Exec *))LOOKUP("nscExecChannel");
    int (*exit_channel)(H)=(int (*)(H))LOOKUP("nscExitChannel");
    if(!add||!exec||!exit_channel)return -2;
    pthread_mutex_lock(&mutex);
    int stopped=c->closed||c->stopped||c->generation!=t->generation;H handle=c->handle;
    pthread_mutex_unlock(&mutex);
    if(stopped)return 1;
    if(!t->native) {
        size_t start=t->started?t->segment_start:0;
        int result=add(handle,"UTF-8",t->value+start,t->length-start,t->user);if(result)return result;
        t->native=1;
    }
    pthread_mutex_lock(&mutex);stopped=c->closed||c->stopped||c->generation!=t->generation;pthread_mutex_unlock(&mutex);
    if(stopped){exit_channel(handle);return 1;}
    // The native engine may start after an Exit raced its startup. Gate its
    // callbacks too, so an obsolete generation can never deliver speech.
    NativeExecution context={c,t,e};Exec routed=*e;
    routed.speech=native_speech;routed.event=native_event;routed.user=&context;
    int result=exec(handle,&routed);
    pthread_mutex_lock(&mutex);int paused=c->paused;stopped=c->closed||c->stopped||c->generation!=t->generation;pthread_mutex_unlock(&mutex);
    if(stopped)return 1;
    if(paused)return 2;
    t->native=0;return result;
}

/* Returns 0=complete, 1=cancelled, 2=paused, negative=renderer failure. */
static int callback_state(Channel *c,Text *t) {
    pthread_mutex_lock(&mutex);
    int state=c->closed||c->stopped||c->generation!=t->generation?1:c->paused?2:0;
    pthread_mutex_unlock(&mutex);return state;
}
/* PCM bytes from the segment's start to where its next word should start.
 * The estimate is the last segment's bytes per text byte, scaled to the
 * current rate; before any, about 15 characters a second at rate 180. */
static uint32_t next_word_at(Channel *c, Text *t) {
    uint64_t chars = t->words[t->word_next] - t->segment_start;
    unsigned rate = (unsigned)rate_of(c);
    uint64_t per = c->pcm_per_char ? (uint64_t)c->pcm_per_char*c->pcm_rate/rate : 3000ULL*180/rate;
    uint64_t at = chars*per; return at > UINT32_MAX ? UINT32_MAX : (uint32_t)(at & ~1ULL);
}
/* Reports the next word; returns render's state afterwards. */
static int word_event(Channel *c, Text *t, Exec *e) {
    size_t position = t->words[t->word_next++];
    if (!e->event) return 0;
    struct { uint32_t size; void *user; uint32_t position,bytes; } word;
    word.size=sizeof word;word.user=t->user;word.position=(uint32_t)position;word.bytes=t->pcm_bytes;
    e->event(2,sizeof word,&word,e->user);
    return callback_state(c,t);
}
/* At a segment's end: report any words the estimate had not reached, and
 * learn this voice's pace from a segment long enough to measure. */
static int finish_segment(Channel *c, Text *t, Exec *e) {
    while (t->word_next < t->word_total) { int state = word_event(c,t,e); if (state) return state; }
    if (t->word_total && t->cursor - t->segment_start >= 24 && t->segment_pcm) {
        c->pcm_per_char = (unsigned)(t->segment_pcm / (t->cursor - t->segment_start));
        c->pcm_rate = (unsigned)rate_of(c);
    }
    t->word_total = 0; return 0;
}

static int render(Channel *c, Text *t, Exec *e) {
    if(t->native)return native_fallback(c,t,e);
    int result = 0; long long progress = now_ms();
    for (;;) {
        pthread_mutex_lock(&mutex);
        int stopped = c->stopped || c->generation != t->generation;
        int paused = c->paused;
        pthread_mutex_unlock(&mutex);
        if (stopped) { result = 1; break; }
        if (paused) return 2;
        if (c->offset != c->have) {
            if (!t->started) {
                t->started = 1; event_for(e,0,t->user);
                result=callback_state(c,t);if(result==2)return 2;if(result)break;
            }
            size_t offer = c->have-c->offset;
            if (t->word_next < t->word_total) {
                uint32_t at = next_word_at(c,t);
                if (t->segment_pcm >= at) {
                    result=word_event(c,t,e);if(result==2)return 2;if(result)break;
                    continue;
                }
                /* Hold back audio past the next word, so its event is on time. */
                if (offer > at - t->segment_pcm) offer = at - t->segment_pcm;
            }
            int used = e->speech ? e->speech(c->pcm+c->offset,(unsigned)offer,&e->sound,e->user) : -1;
            if (used < 0) { result = 1; break; }
            if ((size_t)used > offer) { result = -24; break; }
            if (used) { c->offset += (size_t)used; t->pcm_bytes += (uint32_t)used; t->segment_pcm += (uint32_t)used; progress = now_ms(); }
            else usleep(1000);
        } else if(c->child) {
            struct pollfd fd = {c->output,POLLIN,0}; int ready = poll(&fd,1,50);
            if (ready < 0 && errno == EINTR) continue;
            if (ready < 0) { result = -4; break; }
            if (ready) {
                ssize_t got = read(c->output,c->pcm,sizeof c->pcm);
                if (got < 0 && errno == EINTR) continue;
                if (got < 0) { result = -4; break; }
                if (got) { c->have = (size_t)got; c->offset = 0; progress = now_ms(); }
                else {
                    /* EOF need not mean the child exited. Wait without blocking
                     * cancellation or allowing a stopped child to strand cleanup. */
                    int finished=0;
                    while(!finished) {
                        pthread_mutex_lock(&mutex);
                        siginfo_t info={0};int observed=waitid(P_PID,(id_t)c->child,&info,WEXITED|WNOHANG|WNOWAIT);
                        if(observed<0&&errno!=EINTR){c->child=0;result=-4;finished=1;}
                        else if(info.si_pid) {
                            /* Kill descendants while the zombie still reserves its
                             * PID, then reap and clear it before exposing state. */
                            kill(-c->child,SIGKILL);int status=0;
                            pid_t waited=waitpid(c->child,&status,WNOHANG);
                            c->child=0;finished=1;
                            if(waited<0||!WIFEXITED(status)||WEXITSTATUS(status))result=-4;
                        }
                        stopped=c->stopped||c->generation!=t->generation;paused=c->paused;
                        if(finished){close(c->output);c->output=-1;c->have=c->offset=0;}
                        pthread_mutex_unlock(&mutex);
                        if(!finished&&paused&&!stopped)return 2;
                        if(stopped){result=1;break;}
                        if(now_ms()-progress>60000){result=-4;break;}
                        if(!finished)usleep(1000);
                    }
                    if (result) break;
                }
            }
        } else if(t->silence) {
            size_t amount=t->silence<sizeof c->pcm?t->silence:sizeof c->pcm;
            memset(c->pcm,0,amount);c->have=amount;c->offset=0;t->silence-=(unsigned)amount;
        } else {
            if(t->word_total){result=finish_segment(c,t,e);if(result==2)return 2;if(result)break;continue;}
            if(t->cursor==t->length)break;
            char segment[520];size_t length=prepare_segment(t,segment,(e->mask&2)!=0);
            if(length){result=spawn_renderer(c,t,segment,length);if(result)break;}
            else if(!t->silence&&t->cursor<t->length){result=-24;break;}
            progress=now_ms();
        }
        if (now_ms()-progress > 60000) { result = -4; break; }
    }
    pthread_mutex_lock(&mutex);
    Retired retired=detach_stream(c);
    int stopped = c->stopped || c->generation != t->generation;
    pthread_mutex_unlock(&mutex);
    retire(retired);
    if (stopped) result = 1;
    /* A failed/uninstalled provider must not silently disable speech. Delegate
     * before delivering any provider audio, using the untouched backing engine. */
    if (result < 0) {
        if(!t->started)result=native_fallback(c,t,e);
    } else if (!result && t->started) event_for(e,1,t->user);
    else if(!result){event_for(e,0,t->user);event_for(e,1,t->user);}
    return result;
}

int nscExecChannel(H handle, Exec *e) {
    REAL(int,nscExecChannel,(H,Exec *));
    pthread_mutex_lock(&mutex); Channel *c = acquire(handle);
    if (!c) { pthread_mutex_unlock(&mutex); return real(handle,e); }
    if (!e || c->executing) { release(c); pthread_mutex_unlock(&mutex); return e ? 0 : -24; }
    c->executing = 1; c->paused = 0;
    c->executor=pthread_self();
    pthread_mutex_unlock(&mutex);
    int result = 0;
    for (;;) {
        pthread_mutex_lock(&mutex);
        Text *t = c->active;
        if (!t && (t = c->head)) {
            c->head = t->next; if (!c->head) c->tail = NULL; c->active = t;
            c->queued -= t->length; --c->pending;
        }
        pthread_mutex_unlock(&mutex); if (!t) break;
        unsigned long generation = t->generation;
        result = render(c,t,e);
        if (result == 2) break;
        pthread_mutex_lock(&mutex); c->active = NULL; free_text(t);
        if (result == 1 && c->generation == generation) stop_channel(c);
        pthread_mutex_unlock(&mutex); if (result) break;
    }
    pthread_mutex_lock(&mutex); c->executing = 0;
    Retired retired={0,-1};
    if(c->stopped&&c->active){retired=detach_stream(c);free_text(c->active);c->active=NULL;}
    int close_later=c->deferred_close,unlock_later=c->deferred_unlock;
    H native_handle=c->handle;H server=c->server;uint32_t id=c->id;
    c->deferred_close=c->deferred_unlock=0;
    pthread_cond_broadcast(&idle);pthread_mutex_unlock(&mutex);
    retire(retired);
    if(unlock_later){int(*unlock)(H)=(int(*)(H))LOOKUP("nscUnlockChannel");if(unlock)unlock(native_handle);}
    if(close_later){int(*close_channel)(H,uint32_t)=(int(*)(H,uint32_t))LOOKUP("nscCloseChannel");if(close_channel)close_channel(server,id);}
    pthread_mutex_lock(&mutex);if(unlock_later)c->handle=NULL;release(c);pthread_mutex_unlock(&mutex);
    return result == 1 || result == 2 ? 0 : result;
}

int nscExitChannel(H handle) {
    REAL(int,nscExitChannel,(H));
    pthread_mutex_lock(&mutex); Channel *c = acquire(handle);
    Retired retired={0,-1};if (c) retired=stop_channel(c);
    pthread_mutex_unlock(&mutex);
    retire(retired);
    /* Interrupt a native fallback too; the provider itself never uses the backing channel. */
    int result = real(handle);
    if (c) { pthread_mutex_lock(&mutex); release(c); pthread_mutex_unlock(&mutex); }
    return c ? 0 : result;
}
int nscPauseChannel(H handle) {
    REAL(int,nscPauseChannel,(H));
    pthread_mutex_lock(&mutex); Channel *c = acquire(handle);
    if (c) c->paused = 1;
    pthread_mutex_unlock(&mutex); int result = real(handle);
    if (c) { pthread_mutex_lock(&mutex); release(c); pthread_mutex_unlock(&mutex); }
    return c ? 0 : result;
}
int nscUnlockChannel(H handle) {
    REAL(int,nscUnlockChannel,(H));
    pthread_mutex_lock(&mutex); Channel *c = acquire(handle);
    Retired retired={0,-1};if (c)retired=stop_channel(c);
    int deferred=c&&c->executing&&pthread_equal(c->executor,pthread_self());
    if(deferred)c->deferred_unlock=1;
    pthread_mutex_unlock(&mutex);retire(retired);
    if(c){int(*exit_channel)(H)=(int(*)(H))LOOKUP("nscExitChannel");if(exit_channel)exit_channel(handle);}
    pthread_mutex_lock(&mutex);while(c&&c->executing&&!deferred)pthread_cond_wait(&idle,&mutex);pthread_mutex_unlock(&mutex);
    int result=deferred?0:real(handle);
    if (c) { pthread_mutex_lock(&mutex);if(!deferred&&!result)c->handle=NULL;release(c);pthread_mutex_unlock(&mutex); }
    return result;
}
int nscCloseChannel(H srv, uint32_t id) {
    REAL(int,nscCloseChannel,(H,uint32_t));
    pthread_mutex_lock(&mutex);
    Channel *found=NULL;Retired retired={0,-1};int deferred=0;
    for (Channel *c = channels; c; c = c->next) if (!c->closed && c->server == srv && c->id == id) {
        found=c;++c->refs;retired=stop_channel(c);c->closed=1;
        deferred=c->executing&&pthread_equal(c->executor,pthread_self());
        if(deferred)c->deferred_close=1;
        break;
    }
    H handle=found?found->handle:NULL;
    pthread_mutex_unlock(&mutex);retire(retired);
    if(found){int(*exit_channel)(H)=(int(*)(H))LOOKUP("nscExitChannel");if(exit_channel&&handle)exit_channel(handle);}
    pthread_mutex_lock(&mutex);while(found&&found->executing&&!deferred)pthread_cond_wait(&idle,&mutex);pthread_mutex_unlock(&mutex);
    int result=deferred?0:real(srv,id);
    if(found){pthread_mutex_lock(&mutex);release(found);pthread_mutex_unlock(&mutex);}return result;
}
int nscSetParamChannel(H handle, int parameter, int value) {
    REAL(int,nscSetParamChannel,(H,int,int));
    int result = real(handle,parameter,value);
    if (!result && parameter == 2 && value >= 20 && value <= 500) {
        pthread_mutex_lock(&mutex); Channel *c = acquire(handle);
        if (c) { c->speed = value; release(c); }
        pthread_mutex_unlock(&mutex);
    }
    return result;
}
