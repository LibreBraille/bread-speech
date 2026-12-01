// Test stand-in for the Settings host in bread-menuext: interposes the toolkit
// calls the host interposes and forwards them to the plugin named by
// BREAD_SETTINGS_TEST_PLUGIN, with the host's ordering (bread-settings.h):
// created and added after the native call, cleared and destroyed before it,
// show before it and instead of it when the plugin handles it.
// The real host, with its firmware pins and registry, is tested in bread-sdk.
#include <cstdlib>
#include <dlfcn.h>
#include <memory>
#include <string>
#include "bread-settings.h"
using Shared = std::shared_ptr<void>;
namespace {
void *lookup(const char *name) {
    static void *base = dlopen("libBaseApp.so", RTLD_LAZY | RTLD_NOLOAD);
    return base ? dlsym(base, name) : nullptr;
}
template <class T> T native(const char *name) { return reinterpret_cast<T>(lookup(name)); }
const bread_settings_plugin *plugin() {
    static const bread_settings_plugin *p = [] () -> const bread_settings_plugin * {
        const char *path = std::getenv("BREAD_SETTINGS_TEST_PLUGIN");
        void *handle = path ? dlopen(path, RTLD_NOW | RTLD_LOCAL) : nullptr;
        auto init = handle ? reinterpret_cast<const bread_settings_plugin *(*)(unsigned, int)>(dlsym(handle, "bread_settings_init")) : nullptr;
        const char *profile = std::getenv("BREAD_SETTINGS_TEST_PROFILE");
        return init ? init(BREAD_SETTINGS_ABI, profile ? std::atoi(profile) : BREAD_SETTINGS_NLS) : nullptr;
    }();
    return p;
}
void created(void *p, const std::string &title, void *app, void *parent) { if (plugin()) plugin()->container_created(p, title.c_str(), app, parent); }
void added(void *p) { if (plugin()) plugin()->prompt_added(p); }
using Ctor = void *(*)(void *, const std::string &, void *, void *, Shared);
using Ctor31 = void *(*)(void *, const void *, void *, void *, void *);
const char *c1 = "_ZN9ContainerC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE";
const char *c2 = "_ZN9ContainerC2ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE";
const char *c31_1 = "_ZN9ContainerC1ERK7HWLabelP7BaseAppPS_S0_";
const char *c31_2 = "_ZN9ContainerC2ERK7HWLabelP7BaseAppPS_S0_";
std::string text31(const void *title) {
    static void *hw = dlopen("libhwcommon.so", RTLD_LAZY | RTLD_NOLOAD);
    auto f = reinterpret_cast<std::string (*)(const void *)>(hw ? dlsym(hw, "_ZNK7HWLabel12getTTSStringB5cxx11Ev") : nullptr);
    return f ? f(title) : std::string();
}
}
extern "C" void *h_c1(void *, const std::string &, void *, void *, Shared) asm("_ZN9ContainerC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE");
extern "C" void *h_c1(void *p, const std::string &n, void *a, void *parent, Shared c) { auto r = native<Ctor>(c1)(p, n, a, parent, std::move(c)); created(p, n, a, parent); return r; }
extern "C" void *h_c2(void *, const std::string &, void *, void *, Shared) asm("_ZN9ContainerC2ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE");
extern "C" void *h_c2(void *p, const std::string &n, void *a, void *parent, Shared c) { auto r = native<Ctor>(c2)(p, n, a, parent, std::move(c)); created(p, n, a, parent); return r; }
extern "C" void *h_c31_1(void *, const void *, void *, void *, void *) asm("_ZN9ContainerC1ERK7HWLabelP7BaseAppPS_S0_");
extern "C" void *h_c31_1(void *p, const void *n, void *a, void *parent, void *c) { auto r = native<Ctor31>(c31_1)(p, n, a, parent, c); created(p, text31(n), a, parent); return r; }
extern "C" void *h_c31_2(void *, const void *, void *, void *, void *) asm("_ZN9ContainerC2ERK7HWLabelP7BaseAppPS_S0_");
extern "C" void *h_c31_2(void *p, const void *n, void *a, void *parent, void *c) { auto r = native<Ctor31>(c31_2)(p, n, a, parent, c); created(p, text31(n), a, parent); return r; }
extern "C" void *h_add(void *, void *) asm("_ZN9Container9addPromptEP6Prompt");
extern "C" void *h_add(void *p, void *row) { auto r = native<void *(*)(void *, void *)>("_ZN9Container9addPromptEP6Prompt")(p, row); added(p); return r; }
extern "C" Shared h_add_shared(void *, Shared) asm("_ZN9Container9addPromptESt10shared_ptrI6PromptE");
extern "C" Shared h_add_shared(void *p, Shared row) { auto r = native<Shared (*)(void *, Shared)>("_ZN9Container9addPromptESt10shared_ptrI6PromptE")(p, std::move(row)); added(p); return r; }
extern "C" Shared h_add_index(void *, Shared, int) asm("_ZN9Container9addPromptESt10shared_ptrI6PromptEi");
extern "C" Shared h_add_index(void *p, Shared row, int i) { auto r = native<Shared (*)(void *, Shared, int)>("_ZN9Container9addPromptESt10shared_ptrI6PromptEi")(p, std::move(row), i); added(p); return r; }
extern "C" void h_clear(void *) asm("_ZN9Container5clearEv");
extern "C" void h_clear(void *p) { if (plugin()) plugin()->container_cleared(p); native<void (*)(void *)>("_ZN9Container5clearEv")(p); }
extern "C" void *h_d1(void *) asm("_ZN9ContainerD1Ev");
extern "C" void *h_d1(void *p) { if (plugin()) plugin()->container_destroyed(p); return native<void *(*)(void *)>("_ZN9ContainerD1Ev")(p); }
extern "C" void *h_d2(void *) asm("_ZN9ContainerD2Ev");
extern "C" void *h_d2(void *p) { if (plugin()) plugin()->container_destroyed(p); return native<void *(*)(void *)>("_ZN9ContainerD2Ev")(p); }
extern "C" void h_show(void *, void *, bool, bool) asm("_ZN7BaseApp19setCurrentContainerEP9Containerbb");
extern "C" void h_show(void *a, void *p, bool r, bool f) {
    if (plugin() && plugin()->show(a, p)) return;
    native<void (*)(void *, void *, bool, bool)>("_ZN7BaseApp19setCurrentContainerEP9Containerbb")(a, p, r, f);
}
extern "C" void h_show_shared(void *, Shared, bool) asm("_ZN7BaseApp19setCurrentContainerESt10shared_ptrI9ContainerEb");
extern "C" void h_show_shared(void *a, Shared p, bool r) {
    if (plugin() && plugin()->show(a, p.get())) return;
    native<void (*)(void *, Shared, bool)>("_ZN7BaseApp19setCurrentContainerESt10shared_ptrI9ContainerEb")(a, std::move(p), r);
}
