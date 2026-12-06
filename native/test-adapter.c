#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#define BREAD_SPEECH_TEST
#include "adapter.c"

static unsigned next_id, stock_add, stock_exec, stock_exit, starts, dones, bytes;
static int cancel_callback, pause_callback;
static int close_callback,cancel_fallback,silence_mode;
static int event_action;static unsigned action_event;
static unsigned word_count,word_position[8],word_bytes[8],zero_bytes;
static void *current;
static uint32_t current_id;
static int native_pause_once;
static int cancel_native_start;
static atomic_int native_wait,native_running;
static int first(H s,const char *n,int f,int l,int g,void *d,H *h) {
    (void)s; (void)n; (void)f; (void)l; (void)g;
    memset(d,0,0x618); strcpy((char *)d+0x216,"stock.internal");
    strcpy((char *)d+0x117,"Stock"); strcpy((char *)d+0x315,"en-US");
    ((int32_t *)d)[1]=0x409; ((int32_t *)d)[2]=22050; ((int32_t *)d)[4]=22050;
    *h=(H)1; return l && l!=0x409 ? 1 : 0;
}
static int next(H h,void *d) {(void)h;(void)d;return 1;}
static int one(H h) {(void)h;return 0;}
static int init(H s,const char *v,int f,int c,H dp,uint32_t *id,const char *x) {
    (void)s;(void)c;(void)dp;(void)x;assert(!strcmp(v,"stock.internal"));assert(f==22050);*id=++next_id;return 0;
}
static int lock_channel(H s,uint32_t id,H dp,H *h) {(void)s;(void)dp;*h=(H)(uintptr_t)(id+100);return 0;}
static int add(H h,const char *e,const void *p,size_t n,void *u) {(void)h;(void)e;(void)p;(void)n;(void)u;++stock_add;if(cancel_fallback){cancel_fallback=0;assert(!nscExitChannel(current));}return 0;}
static int execute(H h,Exec *e) {(void)h;++stock_exec;if(cancel_native_start){cancel_native_start=0;nscExitChannel(current);assert(e->speech((const unsigned char *)"PCM!",4,&e->sound,e->user)<0);}if(native_pause_once){native_pause_once=0;nscPauseChannel(current);}if(atomic_load(&native_wait)){atomic_store(&native_running,1);while(atomic_load(&native_wait))usleep(1000);}return 0;}
static int stop(H h) {(void)h;++stock_exit;atomic_store(&native_wait,0);return 0;}
static int close_channel(H s,uint32_t id) {(void)s;(void)id;return 0;}
static int parameter(H h,int p,int v) {(void)h;(void)p;(void)v;return 0;}
void *bread_test_resolve(const char *name) {
#define MAP(n,f) if(!strcmp(name,n))return (void *)f
    MAP("nscFindFirstVoice",first);MAP("nscFindNextVoice",next);MAP("nscCloseFindVoice",one);
    MAP("nscInitChannel",init);MAP("nscLockChannel",lock_channel);MAP("nscAddTextEx",add);
    MAP("nscExecChannel",execute);MAP("nscPauseChannel",one);MAP("nscExitChannel",stop);
    MAP("nscUnlockChannel",one);MAP("nscCloseChannel",close_channel);MAP("nscSetParamChannel",parameter);
    abort();
}
static int speech(const unsigned char *p,unsigned n,Sound *s,void *u) {
    (void)s;assert(u==(void *)7);assert(n);
    if(silence_mode&&!*p){++zero_bytes;return 1;}
    assert(*p=="PCM!"[bytes%4]);++bytes;
    if(pause_callback){pause_callback=0;assert(!nscPauseChannel(current));}
    if(cancel_callback){cancel_callback=0;assert(!nscExitChannel(current));assert(!nscAddTextEx(current,"UTF-8","new",3,(void *)123));return -1;}
    if(close_callback){close_callback=0;assert(!nscCloseChannel((H)9,current_id));}
    return 1;
}
static int event(unsigned id,unsigned n,const void *data,void *u) {
    (void)u;const TextEvent *d=data;assert(d->user==(void *)123);
    if(event_action&&id==action_event){int action=event_action;event_action=0;if(action==1)assert(!nscExitChannel(current));else assert(!nscPauseChannel(current));}
    if(id==2){const struct {uint32_t size;void *user;uint32_t position,bytes;} *word=data;assert(n==sizeof *word);assert(word_count<8);word_bytes[word_count]=word->bytes;word_position[word_count++]=word->position;return 0;}
    assert(n==sizeof *d);
    if(id==0)++starts;else if(id==1)++dones;else assert(0);return 0;
}
static Exec execution={speech,event,0x20,1,{0,NULL},(void *)7};
static void *execute_thread(void *unused){(void)unused;assert(!nscExecChannel(current,&execution));return NULL;}
static void wait_child(void){
    const char *path=getenv("CHILD_PID");
    for(int i=0;i<3000;++i){if(!access(path,F_OK))return;usleep(1000);}assert(!"renderer did not start");
}
static void queue(const char *text){assert(!nscAddTextEx(current,"UTF-8",text,strlen(text),(void *)123));}
static int real_peak;
static int real_cancel;
static pid_t cancelled_renderer;
static int audible_pcm(const unsigned char *p,unsigned n,Sound *s,void *u) {
    (void)s;(void)u;assert(n%2==0);
    for(unsigned i=0;i<n;i+=2){int16_t sample;memcpy(&sample,p+i,2);int peak=sample<0?-(int)sample:sample;if(peak>real_peak)real_peak=peak;}
    bytes+=n;
    if(real_cancel){real_cancel=0;cancelled_renderer=channels->child;assert(cancelled_renderer>0);assert(!nscExitChannel(current));}
    return (int)n;
}
int main(void) {
    unsigned char d[0x618];H e,h;uint32_t id;
    if(getenv("BREAD_NATIVE_FAILURE")) {
        assert(!nscInitChannel((H)9,"bread-5-first-alpha",22050,0,NULL,&id,""));
        assert(!nscLockChannel((H)9,id,NULL,&current));
        queue("Missing provider uses the stock backing voice.");
        Exec actual={audible_pcm,event,0x20,1,{0,NULL},(void *)7};
        assert(!nscExecChannel(current,&actual));
        assert(bytes==0&&stock_add==1&&stock_exec==1);
        assert(!nscUnlockChannel(current));assert(!nscCloseChannel((H)9,id));
        puts("PASS native fallback before PCM");return 0;
    }
    if(getenv("BREAD_REAL_ENGINE")) {
        assert(!nscInitChannel((H)9,"bread-5-first-alpha",22050,0,NULL,&id,""));
        assert(!nscLockChannel((H)9,id,NULL,&current));
        Exec actual={audible_pcm,event,0x20,1,{0,NULL},(void *)7};
        queue("Hello. This is a shared speech engine test.");
        assert(!nscExecChannel(current,&actual));assert(bytes>2000&&real_peak>100);
        assert(starts==1&&dones==1&&stock_add==0&&stock_exec==0);
        if(getenv("BREAD_NATIVE_MANAGED")) {
            /* Real callbacks force one provider request per word, then cancel a
             * streaming request and immediately reuse the same managed engine. */
            actual.mask=0x22;word_count=0;bytes=starts=dones=0;
            queue("warm engine reuse");assert(!nscExecChannel(current,&actual));
            assert(word_count==3&&starts==1&&dones==1&&bytes>2000);
            actual.mask=0x20;bytes=starts=dones=0;real_cancel=1;
            queue("The voice keeps reading this long sentence while native playback cancels its renderer and provider client. The following request must remain usable.");
            assert(!nscExecChannel(current,&actual));
            assert(bytes>0&&starts==1&&dones==0);
            assert(kill(cancelled_renderer,0)<0&&errno==ESRCH);
            bytes=starts=dones=0;queue("Speech after cancellation.");
            assert(!nscExecChannel(current,&actual));assert(bytes>2000&&starts==1&&dones==1);
            assert(stock_add==0&&stock_exec==0);
        }
        assert(!nscUnlockChannel(current));assert(!nscCloseChannel((H)9,id));assert(!channels);
        printf("PASS real ARM engine, %u native PCM bytes, peak %d\n",bytes,real_peak);return 0;
    }
    assert(!nscFindFirstVoice((H)9,NULL,0,0,0,d,&e));assert(!strcmp((char *)d+0x117,"Stock"));
    assert(!nscFindNextVoice(e,d));assert(!strcmp((char *)d+0x216,"bread-5-first-alpha"));
    assert(!nscFindNextVoice(e,d));assert(!strcmp((char *)d+0x315,"de-DE"));assert(((int32_t *)d)[1]==0x407);
    assert(!nscFindNextVoice(e,d));assert(!strcmp((char *)d+0x216,"bread-6-second-alpha"));
    assert(nscFindNextVoice(e,d)==1);assert(!nscCloseFindVoice(e));
    assert(nscFindFirstVoice((H)9,NULL,0,0x999,0,d,&e)==1);assert(!e&&!enumerations);
    assert(!nscFindFirstVoice((H)9,NULL,0,0x407,0,d,&e));assert(!strcmp((char *)d+0x315,"de-DE"));
    assert(nscFindNextVoice(e,d)==1);assert(!nscCloseFindVoice(e));
    assert(!nscInitChannel((H)9,"bread-5-first-alpha",22050,0,NULL,&id,""));
    assert(!nscLockChannel((H)9,id,NULL,&h));current=h;current_id=id;
    Exec x=execution;
    assert(!nscAddTextEx(h,"UTF-8","hello",5,(void *)123));assert(!nscExecChannel(h,&x));
    assert(bytes==4&&starts==1&&dones==1&&stock_add==0);
    for(unsigned kind=0;kind<=2;kind+=2) {
        x.mask=kind?0x22:0x20;action_event=kind;
        bytes=starts=dones=word_count=0;event_action=1;queue(kind?"two words":"start cancel");
        assert(!nscExecChannel(h,&x));assert(bytes==0&&starts==1&&dones==0);
        if(kind)assert(word_count==1);
        bytes=starts=dones=word_count=0;event_action=2;queue(kind?"two words":"start pause");
        assert(!nscExecChannel(h,&x));assert(bytes==0&&starts==1&&dones==0);
        assert(!nscExecChannel(h,&x));assert(bytes==4&&starts==1&&dones==1);
        if(kind)assert(word_count==2);
    }
    x.mask=0x20;
    bytes=starts=dones=0;pause_callback=1;
    assert(!nscAddTextEx(h,"UTF-8","pause",5,(void *)123));assert(!nscExecChannel(h,&x));
    assert(bytes==1&&starts==1&&!dones);assert(!nscExecChannel(h,&x));assert(bytes==4&&starts==1&&dones==1);
    bytes=starts=dones=0;cancel_callback=1;
    assert(!nscAddTextEx(h,"UTF-8","old",3,(void *)123));assert(!nscExecChannel(h,&x));
    bytes=starts=dones=0;assert(!nscExecChannel(h,&x));assert(bytes==4&&dones==1);
    assert(!nscAddTextEx(h,"UTF-8","fail",4,(void *)123));assert(!nscExecChannel(h,&x));
    assert(stock_add==1&&stock_exec==1);
    unsigned partial_done=dones;
    bytes=0;queue("partial");assert(nscExecChannel(h,&x)==-4);
    assert(bytes==4&&dones==partial_done&&stock_add==1&&stock_exec==1);
    cancel_fallback=1;queue("fail");assert(!nscExecChannel(h,&x));assert(stock_add==2&&stock_exec==1);
    assert(!nscSetParamChannel(h,2,150));bytes=0;queue("rate");assert(!nscExecChannel(h,&x));assert(bytes==4);
    for(int speed=20;speed<=500;speed+=480){assert(!nscSetParamChannel(h,2,speed));bytes=0;assert(!nscAddTextEx(h,"UTF-8","rate",4,(void *)123));assert(!nscExecChannel(h,&x));assert(bytes==4);}
    assert(!nscAddTextEx((H)999,"UTF-8","stock",5,NULL));assert(!nscExecChannel((H)999,&x));
    assert(stock_add==3&&stock_exec==2);
    bytes=0;queue("\\rms=1\\hi\\rms=0\\");assert(!nscExecChannel(h,&x));assert(bytes==4);
    bytes=0;queue("C:\\a\\b");assert(!nscExecChannel(h,&x));assert(bytes==4);
    bytes=0;word_count=0;x.mask=0x22;queue("two words");assert(!nscExecChannel(h,&x));assert(bytes==4&&word_count==2&&word_position[0]==0&&word_position[1]==4);
    /* One request per phrase. The first can only place its words by a guess,
     * so words past the guess come at its end; it teaches the voice's pace
     * (100 bytes a character here), and the next phrase places each word at it. */
    for(int pass=0;pass<2;++pass){
        static const unsigned starts_at[]={0,6,12,19,24,28};
        bytes=0;word_count=0;queue("paced words spread over one phrase");assert(!nscExecChannel(h,&x));
        assert(bytes==3400&&word_count==6);
        for(unsigned i=0;i<6;++i){assert(word_position[i]==starts_at[i]);assert(word_bytes[i]==(pass||!i?starts_at[i]*100:3400));}
    }
    x.mask=0x20;bytes=0;silence_mode=1;queue("\\pau=1\\after");assert(!nscExecChannel(h,&x));assert(bytes==4&&zero_bytes==44);silence_mode=0;
    unsigned done_before=dones;queue("");assert(!nscExecChannel(h,&x));assert(dones==done_before+1);
    pthread_t thread;bytes=starts=dones=0;unlink(getenv("CHILD_PID"));queue("eof");assert(!pthread_create(&thread,NULL,execute_thread,NULL));wait_child();assert(!nscPauseChannel(h));assert(!pthread_join(thread,NULL));assert(starts==1&&!dones);assert(!nscExecChannel(h,&x));assert(dones==1&&bytes==4);
    bytes=0;unlink(getenv("CHILD_PID"));queue("hang");assert(!pthread_create(&thread,NULL,execute_thread,NULL));wait_child();assert(!nscExitChannel(h));queue("replacement");assert(!pthread_join(thread,NULL));assert(!nscExecChannel(h,&x));assert(bytes==4);
    assert(!nscUnlockChannel(h));assert(!nscAddTextEx(h,"UTF-8","stock",5,NULL));assert(stock_add==4);
    assert(!nscLockChannel((H)9,id,NULL,&h));current=h;bytes=0;
    native_pause_once=1;unsigned before_exec=stock_exec;queue("fail");assert(!nscExecChannel(h,&x));assert(channels->active&&channels->active->native);assert(!nscExecChannel(h,&x));assert(!channels->active&&stock_exec==before_exec+2);
    cancel_native_start=1;queue("fail");bytes=0;assert(!nscExecChannel(h,&x));assert(bytes==0);
    close_callback=1;queue("close");assert(!nscExecChannel(h,&x));assert(!channels);
    assert(!nscInitChannel((H)9,"bread-5-first-alpha",22050,0,NULL,&id,""));assert(!nscLockChannel((H)9,id,NULL,&current));
    unlink(getenv("CHILD_PID"));queue("hang");assert(!pthread_create(&thread,NULL,execute_thread,NULL));wait_child();assert(!nscCloseChannel((H)9,id));assert(!pthread_join(thread,NULL));assert(!channels);
    assert(!nscInitChannel((H)9,"bread-5-first-alpha",22050,0,NULL,&id,""));assert(!nscLockChannel((H)9,id,NULL,&current));
    atomic_store(&native_wait,1);queue("fail");assert(!pthread_create(&thread,NULL,execute_thread,NULL));
    for(int i=0;i<3000&&!atomic_load(&native_running);++i)usleep(1000);
    assert(atomic_load(&native_running));assert(!nscCloseChannel((H)9,id));assert(!pthread_join(thread,NULL));assert(!channels);
    assert(!nscInitChannel((H)9,"bread-5-first-alpha",22050,0,NULL,&id,""));
    unsigned before_add=stock_add;assert(!nscAddTextEx(NULL,"UTF-8","stock",5,NULL));assert(stock_add==before_add+1);
    assert(!nscCloseChannel((H)9,id));assert(!channels);
    assert(!nscInitChannel((H)9,"bread-7-removed-person",22050,0,NULL,&id,""));assert(!channels);
    assert(!strcmp(getenv("BREAD_SPEECH_RUN"),"/untrusted"));
    assert(!strcmp(getenv("NLS_SPEECH_RUN"),"/wrong-backend"));
    puts("PASS native enumeration, language filters, PCM callbacks, pause, replacement, rates, fallback, stock forwarding, channel cleanup");
    return 0;
}
