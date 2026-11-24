// Extend the native server's installed-voice scan inside this process only.
// This avoids a mount over Acapela's voice directories or any vendor file edits.
#include <dlfcn.h>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <dirent.h>

using Folders = std::vector<std::string>;
#if defined(__arm__) && defined(__GLIBC__)
extern "C" { __attribute__((visibility("hidden"))) char __libc_single_threaded = 0; }
#endif
extern "C" Folders speech_voice_folders(const std::string &)
    asm("_ZN8hwcommon8fileUtil12browseFolderERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");
extern "C" Folders speech_voice_folders(const std::string &path) {
    using Function = Folders (*)(const std::string &);
    auto original = reinterpret_cast<Function>(dlsym(RTLD_NEXT,
        "_ZN8hwcommon8fileUtil12browseFolderERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE"));
    Folders result = original ? original(path) : Folders{};
    if (path != "/usr/share/acapela/default-voices") return result;
    const char *directory = std::getenv("BREAD_SPEECH_METADATA");
    if (!directory || !*directory) directory = "/run/nls-speech/voices";
    if (auto folder = opendir(directory)) { closedir(folder); result.emplace_back(directory); }
    return result;
}
