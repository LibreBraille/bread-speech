/* Normalize one typed braille cell using the reader's active grade-1 table.
 * Runs in the speech worker's synthesis child, never in the editor UI thread. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/wait.h>

static int command(const char *method, const char *id, const char *input, char *out, size_t cap) {
    int pipefd[2]; if (pipe(pipefd)) return 0;
    pid_t pid=fork();
    if (pid<0) {close(pipefd[0]);close(pipefd[1]);return 0;}
    if (!pid) {
        close(pipefd[0]); if (dup2(pipefd[1],1)<0) _exit(127); close(pipefd[1]);
        int quiet=open("/dev/null",O_WRONLY); if(quiet>=0){dup2(quiet,2);close(quiet);}
        unsetenv("LD_PRELOAD");unsetenv("LD_LIBRARY_PATH");
        const char *bus=getenv("NLS_SPEECH_GDBUS"); if(!bus||!*bus)bus="/usr/bin/gdbus";
        const char *args[]={bus,"call","--system","--timeout","1","--dest","com.humanware.service.brailletranslator",
            "--object-path","/translator","--method",method,id,input,"0",NULL};
        if (!id) args[12]=NULL;
        execv(bus,(char *const *)args);_exit(127);
    }
    close(pipefd[1]); size_t n=0;ssize_t got;
    while(n+1<cap && (got=read(pipefd[0],out+n,cap-n-1))>0)n+=(size_t)got;
    close(pipefd[0]);int status=0;pid_t waited;
    do {waited=waitpid(pid,&status,0);} while(waited<0&&errno==EINTR);
    if(waited<0)return 0;
    out[n]=0;return WIFEXITED(status)&&WEXITSTATUS(status)==0&&n+1<cap;
}

static int last_string(const char *text,char *out,size_t cap) {
    int found=0;
    while(*text) {
        if(*text!='\''&&*text!='"'){++text;continue;}
        char quote=*text++;size_t n=0;
        while(*text&&*text!=quote) {
            char c=*text++;
            if(c=='\\') {
                c=*text++; if(!c)return 0;
                if(c=='n')c='\n';else if(c=='r')c='\r';else if(c=='t')c='\t';
                else if(c!='\\'&&c!='\''&&c!='"')return 0;
            }
            if(n+1>=cap)return 0;
            out[n++]=c;
        }
        if(*text++!=quote)return 0;
        out[n]=0;found=n!=0;
    }
    return found;
}

static size_t utf8(char *out,uint32_t c) {
    if(c<0x80){out[0]=(char)c;return 1;}
    if(c<0x800){out[0]=(char)(0xc0|(c>>6));out[1]=(char)(0x80|(c&63));return 2;}
    if(c<0x10000){out[0]=(char)(0xe0|(c>>12));out[1]=(char)(0x80|((c>>6)&63));out[2]=(char)(0x80|(c&63));return 3;}
    out[0]=(char)(0xf0|(c>>18));out[1]=(char)(0x80|((c>>12)&63));out[2]=(char)(0x80|((c>>6)&63));out[3]=(char)(0x80|(c&63));return 4;
}

/* backW tuple: direction, cursor, position-map, type-form, translated,
 * original, translator-ID. Parse field 4, including an explicitly empty @au. */
static int translated(const char *text,char *out,size_t cap) {
    int parentheses=0,brackets=0,field=0;char quote=0;
    for(const char *p=text;*p;++p) {
        if(quote){if(*p=='\\'&&p[1])++p;else if(*p==quote)quote=0;continue;}
        if(*p=='\''||*p=='"'){quote=*p;continue;}
        if(*p=='('){++parentheses;continue;}
        if(*p==')'){--parentheses;continue;}
        if(*p==','&&parentheses==2&&!brackets){++field;continue;}
        if(*p=='[') {
            if(parentheses==2&&!brackets&&field==4) {
                size_t n=0;++p;
                while(*p&&*p!=']') {
                    if(isspace((unsigned char)*p)||*p==','){++p;continue;}
                    if(!strncmp(p,"uint32",6)){p+=6;continue;}
                    if(!isdigit((unsigned char)*p))return 0;
                    char *end;unsigned long c=strtoul(p,&end,10);p=end;
                    if(c<32||c>0x10ffff||(c>=0xd800&&c<=0xdfff)||(c>=0x2800&&c<=0x28ff)||n+5>cap)return 0;
                    n+=utf8(out+n,(uint32_t)c);
                }
                if(*p!=']')return 0;
                out[n]=0;return n!=0;
            }
            ++brackets;
        } else if(*p==']')--brackets;
    }
    return 0;
}

int main(void) {
    unsigned char input[4097];size_t n=fread(input,1,sizeof input,stdin);
    if(n!=3||input[0]!=0xe2||input[1]<0xa0||input[1]>0xa3||(input[2]&0xc0)!=0x80) {
        fwrite(input,1,n,stdout);
        while((n=fread(input,1,sizeof input,stdin)))fwrite(input,1,n,stdout);
        return ferror(stdout)?1:0;
    }
    unsigned cell=((unsigned)(input[1]&3)<<6)|(input[2]&63);
    if(!cell){fputs("space",stdout);return 0;}
    char reply[8192],id[512],array[64],output[4096];
    snprintf(array,sizeof array,"[uint32 %u]",0x2800+cell);
    if(command("braille.translator.getGrade1TranslatorForPreferredEntry",NULL,NULL,reply,sizeof reply)&&
       last_string(reply,id,sizeof id)&&command("braille.translator.backW",id,array,reply,sizeof reply)&&
       translated(reply,output,sizeof output)) {
        fputs(output,stdout);return ferror(stdout)?1:0;
    }
    unsigned count=0;for(unsigned i=0;i<8;++i)if(cell&(1u<<i))++count;
    fputs(count==1?"dot":"dots",stdout);
    for(unsigned i=0;i<8;++i)if(cell&(1u<<i))printf(" %u",i+1);
    return ferror(stdout)?1:0;
}
