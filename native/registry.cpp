/* Generate native installation metadata from the one provider catalogue. */
#define _POSIX_C_SOURCE 200809L
#include "catalog.h"
#include <algorithm>
#include "restore.h"
#include <sys/stat.h>

int main(int argc, char **argv) {
    if(argc==2&&!strcmp(argv[1],"restore-native"))return restore_native();
    if(argc==3&&!strcmp(argv[1],"restore-engine")&&bread_id(argv[2]))return restore_native(argv[2]);
    if (argc != 3) return 2;
    FILE *file = fopen(argv[1], "r"); if (!file) return 1;
    auto *voices = static_cast<BreadVoice *>(calloc(BREAD_MAX_VOICES, sizeof(BreadVoice)));
    size_t count = 0;
    int result = !voices || bread_catalog(file,voices,&count);
    fclose(file);
    if (result || mkdir(argv[2],0700)) { free(voices); return 1; }
    char path[4096];
    for (size_t i = 0; i <= count; ++i) {
        if (snprintf(path,sizeof path,"%s/%s%s",argv[2],i == count ? "build.txt" : voices[i].name,
                     i == count ? "" : ".ini") >= (int)sizeof path) { result = 1; break; }
        file = fopen(path,"wx"); if (!file) { result = 1; break; }
        /* 12.100 matches the pinned native backend, not an engine version. */
        if (i == count && fputs("12.100\n1\n",file) == EOF) result = 1;
        if (fclose(file)) result = 1;
        if (result) break;
    }
    free(voices); return result ? 1 : 0;
}
