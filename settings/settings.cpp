// Native NLS Settings extension. Toolkit layouts are pinned by firmware SHA-256.
// This library manages only the objects it creates; firmware objects are not patched.
#define _GNU_SOURCE 1
#include <any>
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <functional>
#include <memory>
#include <map>
#include <mutex>
#include <poll.h>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#include "catalog.h"

#if defined(__arm__) && defined(__GLIBC__)
extern "C" { __attribute__((visibility("hidden"))) char __libc_single_threaded = 0; }
// GCC 14 emits this EH helper; the reader's GCC 7 runtime predates its export.
// Match the compiler helper's semantics without exposing a global ABI shim.
extern "C" __attribute__((noreturn))
void __cxa_call_terminate(void *exception) noexcept {
    __cxxabiv1::__cxa_begin_catch(exception);
    std::terminate();
}
asm(".hidden __cxa_call_terminate");
// New allocator headers call a helper added after the reader's runtime.
// Its existing ABI exception helper throws exactly the same exception type.
namespace std {
__attribute__((noreturn)) void __throw_bad_array_new_length() {
    __cxxabiv1::__cxa_throw_bad_array_new_length();
}
}
asm(".hidden _ZSt28__throw_bad_array_new_lengthv");
#endif
#ifndef NLS_SETTINGS_EXECUTABLE_SHA256
#define NLS_SETTINGS_EXECUTABLE_SHA256 "c7301b9d81b2998a09199b25e184c7fb87c009701805e2311634b0c75e2cd675"
#endif
#ifndef NLS_SETTINGS_BASEAPP_SHA256
#define NLS_SETTINGS_BASEAPP_SHA256 "f1737d8912db4367c478fbb0eda4045f41b524323eade9c18f21dc1f83853bc0"
#endif
#ifndef NLS_SETTINGS_HWCOMMON_SHA256
#define NLS_SETTINGS_HWCOMMON_SHA256 "857d8bd56524b69944961d2e1722bc288fd7caf56a3c0b7c7986150dce570a1f"
#endif
#ifndef NLS_SETTINGS_BASEAPP_MENUS_SHA256
#define NLS_SETTINGS_BASEAPP_MENUS_SHA256 "e4ed258f7be7d2753ed50a99827f7042c1f5e8bbcc1566c24a7c153c9fdd7a8e"
#endif
#ifndef NLS_SETTINGS_CONTROL
#define NLS_SETTINGS_CONTROL "/opt/lib/enhanced-speech-settings/control"
#endif
#ifndef NLS_SETTINGS_PROVIDERS
#define NLS_SETTINGS_PROVIDERS "/opt/lib/bread-speech-common/providers"
#endif
#ifndef BRAILLE_SETTINGS_EXECUTABLE_SHA256
#define BRAILLE_SETTINGS_EXECUTABLE_SHA256 "5e438bda7d1cf709e6d74d4a398a9b059bb9312bd5b30c47e82acc4a6cc3a21d"
#endif
#ifndef BRAILLE_SETTINGS_BASEAPP_SHA256
#define BRAILLE_SETTINGS_BASEAPP_SHA256 "6a4549e1891f451394d54c4c10383b311b6e253d77d7074f49e3443510b07f87"
#endif
#ifndef BRAILLE_SETTINGS_HWCOMMON_SHA256
#define BRAILLE_SETTINGS_HWCOMMON_SHA256 "ed2af3491191ae88fe818d0387c5c8f8a8072b7a66d751e971e889b8c83f20f7"
#endif
#ifndef BRAILLE_SETTINGS_BASEAPP_MENUS_SHA256
#define BRAILLE_SETTINGS_BASEAPP_MENUS_SHA256 "f745bbb0760ea39a58e0e33a187be1b7a6a25189d4a402500f3a7834fe30c517"
#endif
#ifndef BRAILLE_SETTINGS_AUDIOCLIENT_SHA256
#define BRAILLE_SETTINGS_AUDIOCLIENT_SHA256 "776ed3bd7d49defdddda3ff834c3496ef77254676617510be4bb11542b318441"
#endif

#ifndef NLS31_SETTINGS_EXECUTABLE_SHA256
#define NLS31_SETTINGS_EXECUTABLE_SHA256 "7287b6d576609d171dc0bd334e4df6b49bac9a4c83ac7879db3f8b0937e26a0e"
#endif
#ifndef NLS31_SETTINGS_BASEAPP_SHA256
#define NLS31_SETTINGS_BASEAPP_SHA256 "fd34a7ccc11acac71ecfca48266ca39b1f6a008c7a9c575bd12986c743740e22"
#endif
#ifndef NLS31_SETTINGS_HWCOMMON_SHA256
#define NLS31_SETTINGS_HWCOMMON_SHA256 "367863df1b7c3a241006cbca92e0c2748d766a701891d1d7eb9c23ff2d176efb"
#endif
#ifndef NLS31_SETTINGS_BASEAPP_MENUS_SHA256
#define NLS31_SETTINGS_BASEAPP_MENUS_SHA256 "2bf9889b13c798bdab92a2107a6789d7383eb990a83580820e8d8e7c93b14b2e"
#endif
using Shared = std::shared_ptr<void>;
#include "native-settings.h"
#include "bounded-command.h"
#include "hwlabel.h"
#include "engine_options.h"
namespace {
constexpr const char *ctor1 = "_ZN9ContainerC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE";
constexpr const char *ctor2 = "_ZN9ContainerC2ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE";
constexpr const char *label_ctor = "_ZN5LabelC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE";
constexpr const char *raw_add = "_ZN9Container9addPromptEP6Prompt";
constexpr const char *shared_add = "_ZN9Container9addPromptESt10shared_ptrI6PromptE";
constexpr const char *index_add = "_ZN9Container9addPromptESt10shared_ptrI6PromptEi";
constexpr const char *toggle_ctor = "_ZN17ToggleValuePromptC1ESt10shared_ptrI5LabelEP9ContainerRKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESC_bRKSt8functionIFvbEERKSD_IFbbEESC_";
constexpr const char *choice_ctor = "_ZN19MultipleValuePromptC1ESt10shared_ptrI5LabelEP9ContainerSt8functionIFvSt3anyEE";
constexpr const char *ctor31_1="_ZN9ContainerC1ERK7HWLabelP7BaseAppPS_S0_";
constexpr const char *ctor31_2="_ZN9ContainerC2ERK7HWLabelP7BaseAppPS_S0_";
constexpr const char *toggle31="_ZN17ToggleValuePromptC1ERK7HWLabelP9ContainerS0_S0_bRKSt8functionIFvbEERKS5_IFbbEES0_";
constexpr const char *choice31="_ZN19MultipleValuePromptC1E7HWLabelP9ContainerSt8functionIFvSt3anyEE";
using Ctor31=void*(*)(void*,const void*,void*,void*,void*);
using Ctor = void *(*)(void *, const std::string &, void *, void *, Shared);

// Explicit handle lookup remains correct regardless of relative preload order.
void *lookup(const char *name, bool common = false) {
    static void *base = dlopen("libBaseApp.so", RTLD_LAZY | RTLD_NOLOAD);
    static void *hw = dlopen("libhwcommon.so", RTLD_LAZY | RTLD_NOLOAD);
    void *handle=common ? hw : base;
    return handle ? dlsym(handle,name) : nullptr;
}
void *resolve(const char *name,int lane) {
    if(lane<2)return lookup(name,lane==1);
    // Resolve lazily: an ordinary NLS process does not load audioclient.
    auto handle=dlopen("libaudioclient.so",RTLD_LAZY|RTLD_NOLOAD);
    if(!handle)return nullptr;
    auto symbol=dlsym(handle,name);dlclose(handle);return symbol;
}
template<class T> T native(const char *name, bool common = false) {
    auto result = reinterpret_cast<T>(lookup(name, common));
    if (!result) throw std::runtime_error("Missing native Settings interface");
    return result;
}

// File fingerprints are computed in process; there is no shell or mutable
// environment opt-in that can make this extension run in another executable.
struct Sha256 {
    std::uint32_t h[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    unsigned char block[64]{}; std::uint64_t bytes{}; unsigned used{};
    static std::uint32_t rotate(std::uint32_t v,unsigned n) { return (v>>n)|(v<<(32-n)); }
    void transform() {
        static constexpr std::uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        std::uint32_t w[64];
        for(unsigned i=0;i<16;++i) w[i]=(std::uint32_t(block[4*i])<<24)|(std::uint32_t(block[4*i+1])<<16)|(std::uint32_t(block[4*i+2])<<8)|block[4*i+3];
        for(unsigned i=16;i<64;++i) w[i]=w[i-16]+(rotate(w[i-15],7)^rotate(w[i-15],18)^(w[i-15]>>3))+w[i-7]+(rotate(w[i-2],17)^rotate(w[i-2],19)^(w[i-2]>>10));
        auto a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],v=h[7];
        for(unsigned i=0;i<64;++i) {
            auto t=v+(rotate(e,6)^rotate(e,11)^rotate(e,25))+((e&f)^(~e&g))+k[i]+w[i];
            auto u=(rotate(a,2)^rotate(a,13)^rotate(a,22))+((a&b)^(a&c)^(b&c));
            v=g;g=f;f=e;e=d+t;d=c;c=b;b=a;a=t+u;
        }
        h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;h[4]+=e;h[5]+=f;h[6]+=g;h[7]+=v;
    }
    void put(unsigned char c) { block[used++]=c;++bytes;if(used==64){transform();used=0;} }
    std::string finish() {
        auto bits=bytes*8;put(0x80);while(used!=56)put(0);
        for(int i=7;i>=0;--i)put(static_cast<unsigned char>(bits>>(8*i)));
        char out[65];for(unsigned i=0;i<8;++i)std::snprintf(out+8*i,9,"%08x",h[i]);return out;
    }
};
bool fingerprint(const char *path,const char *expected) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);if(fd<0)return false;
    Sha256 hash;unsigned char bytes[4096];ssize_t n;
    do {n=read(fd,bytes,sizeof bytes);if(n>0)for(ssize_t i=0;i<n;++i)hash.put(bytes[i]);}while(n>0||(n<0&&errno==EINTR));
    close(fd);return n==0&&hash.finish()==expected;
}
bool library_fingerprint(const char *symbol,const char *hash,bool common=false) {
    Dl_info info{};void *address=lookup(symbol,common);
    return address&&dladdr(address,&info)&&info.dli_fname&&fingerprint(info.dli_fname,hash);
}
extern "C" char *program_invocation_short_name;
enum class Profile {unsupported,nls,nls31,braille};
Profile profile() {
    static const Profile checked=[] {
        const char *name=program_invocation_short_name;
        if(!name||std::strcmp(name,"SystemSettings"))return Profile::unsupported;
        if(
            fingerprint("/proc/self/exe",NLS_SETTINGS_EXECUTABLE_SHA256)&&
            (library_fingerprint(ctor1,NLS_SETTINGS_BASEAPP_SHA256)||
             library_fingerprint(ctor1,NLS_SETTINGS_BASEAPP_MENUS_SHA256))&&
            library_fingerprint(label_ctor,NLS_SETTINGS_HWCOMMON_SHA256,true))return Profile::nls;
        if(fingerprint("/proc/self/exe",NLS31_SETTINGS_EXECUTABLE_SHA256)&&
           (library_fingerprint(ctor31_1,NLS31_SETTINGS_BASEAPP_SHA256)||
            library_fingerprint(ctor31_1,NLS31_SETTINGS_BASEAPP_MENUS_SHA256))&&
           library_fingerprint(settings_hwlabel::constructor,NLS31_SETTINGS_HWCOMMON_SHA256,true))return Profile::nls31;
        Dl_info info{};auto audio=resolve("_ZN14libaudioclient20DBusAudioServerProxy15getAudioControlENS_12AudioControlE",2);
        if(fingerprint("/proc/self/exe",BRAILLE_SETTINGS_EXECUTABLE_SHA256)&&
           (library_fingerprint(ctor1,BRAILLE_SETTINGS_BASEAPP_SHA256)||
            library_fingerprint(ctor1,BRAILLE_SETTINGS_BASEAPP_MENUS_SHA256))&&
           library_fingerprint(label_ctor,BRAILLE_SETTINGS_HWCOMMON_SHA256,true)&&
           audio&&dladdr(audio,&info)&&info.dli_fname&&fingerprint(info.dli_fname,BRAILLE_SETTINGS_AUDIOCLIENT_SHA256))return Profile::braille;
        return Profile::unsupported;
    }();return checked;
}

bool command(const char *verb,const char *key,const char *value,std::string &out) {
    const char *args[]={NLS_SETTINGS_CONTROL,verb,key,value,nullptr};
    return run_command(args,64,out);
}
bool provider_command(const char *verb,const char *key,const char *value,std::string &out) {
    const char *args[]={NLS_SETTINGS_PROVIDERS,verb,key,value,nullptr};
    return run_command(args,65536,out);
}
struct ProviderChoice {
    const char *key,*title;std::vector<std::pair<std::string,std::string>> values;
    std::string current;void *prompt{};
};
struct Control {const char *key,*title;int low,high,current;bool toggle;void *prompt{};};
struct EngineUI {
    Shared page,editor;
    std::string engine;std::vector<engine_options::Row> rows;
    std::map<void*,std::function<void()>> actions;
    std::vector<void*> editor_actions;
    std::array<void*,44> editor_table{};
    void *entry{},*edit_prompt{};std::size_t edit_index{};
    unsigned generation{};
};
struct Context {EngineUI engine;void *root{},*app{},*action{},*original{};Profile profile{Profile::unsupported};Shared submenu;std::vector<Control> controls{
    {"enabled","Speech",0,1,1,true,nullptr},{"rate","Rate",1,100,18,false,nullptr},
    {"keyboard_echo","Keyboard echo",0,1,1,true,nullptr}};
    std::array<ProviderChoice,2> providers{{{"synthesizer","Synthesizer",{},"",nullptr},{"voice","Voice",{},"",nullptr}}};};
std::shared_ptr<Context> &context() {static auto *p=new std::shared_ptr<Context>;return *p;}
std::recursive_mutex &mutex() {static auto *p=new std::recursive_mutex;return *p;}
bool adding;
bool plain(const std::string &s) {
    if(s.empty())return false;
    for(unsigned char c:s)if(c<32||c==127)return false;
    return true;
}
int selection(const ProviderChoice &row,const std::string &id) {
    for(std::size_t i=0;i<row.values.size();++i)if(row.values[i].first==id)return static_cast<int>(i);
    return -1;
}
bool query_provider(const std::shared_ptr<Context> &c,ProviderChoice &row,bool catalogue) {
    if(c->profile==Profile::braille) {
        native_settings::Backend backend(c->app,resolve);
        auto native=backend.voices();auto current=backend.voice();
        native_settings::ProviderCatalog registered;
        native.erase(std::remove_if(native.begin(),native.end(),[&](const native_settings::Voice &voice){
            return voice.name.rfind("bread-",0)==0&&!registered.find(voice);
        }),native.end());
        if(native.empty())return false;
        // Removed engines use the native backing voice until the requested
        // reboot. Keep Settings usable without changing preferences on open.
        bool selected=false;for(const auto &voice:native)if(voice.id==current)selected=true;
        if(!selected)current=native.front().id;
        std::string engine="native:acapela";
        for(const auto &v:native)if(v.id==current)engine=registered.engine(v);
        if(catalogue) {
            row.values.clear();
            if(row.key[0]=='s') {
                row.values.emplace_back("native:acapela","Acapela");
                for(const auto &v:native)if(auto item=registered.find(v))if(selection(row,item->engine)<0)row.values.emplace_back(item->engine,item->engine_label);
            }else for(const auto &v:native) {
                const auto item=registered.find(v);
                if((item?item->engine:std::string("native:acapela"))==engine)
                    row.values.emplace_back(v.id,(item?item->label:v.name)+std::string(" (")+v.locale+")");
            }
        }
        row.current=row.key[0]=='s'?engine:current;return selection(row,row.current)>=0;
    }
    std::string out;
    if(catalogue) {
        if(!provider_command(row.key[0]=='s'?"list":"voices",nullptr,nullptr,out))return false;
        row.values.clear();std::size_t offset=0;
        while(offset<out.size()) {
            auto end=out.find('\n',offset);if(end==std::string::npos)end=out.size();
            auto line=out.substr(offset,end-offset);auto tab=line.find('\t');
            if(tab==std::string::npos||line.find('\t',tab+1)!=std::string::npos)return false;
            auto id=line.substr(0,tab),title=line.substr(tab+1);
            if(!plain(id)||id.size()>1024||!plain(title)||selection(row,id)>=0||row.values.size()>=512)return false;
            row.values.emplace_back(std::move(id),std::move(title));offset=end+1;
        }
    }
    if(!provider_command("get",row.key,nullptr,out))return false;
    if(!out.empty()&&out.back()=='\n')out.pop_back();
    if(!plain(out)||selection(row,out)<0)return false;
    row.current=std::move(out);return true;
}
Shared label(const std::string &text);
settings_hwlabel::Value hwlabel(const std::string &text) {
    return settings_hwlabel::Value(text,reinterpret_cast<void*>(native<void*(*)(void*,const void*)>(settings_hwlabel::constructor,true)));
}
void add_value(void *prompt,const std::string &text,const std::any &value) {
    if(profile()==Profile::nls31) {
        auto title=hwlabel(text);
        native<void(*)(void*,const void*,const std::any&)>("_ZN19MultipleValuePrompt8addValueERK7HWLabelRKSt3any")(prompt,title.get(),value);
    }else native<void(*)(void*,const std::string&,const std::any&)>("_ZN19MultipleValuePrompt8addValueERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEERKSt3any")(prompt,text,value);
}
void *construct_choice(void *self,const std::string &text,void *page,std::function<void(std::any)> changed) {
    if(profile()==Profile::nls31) {
        auto title=hwlabel(text);
        return native<void*(*)(void*,void*,void*,std::function<void(std::any)>)>(choice31)(self,title.get(),page,std::move(changed));
    }
    return native<void*(*)(void*,Shared,void*,std::function<void(std::any)>)>(choice_ctor)(self,label(text),page,std::move(changed));
}
void synchronize(ProviderChoice &row,bool catalogue) {
    if(!row.prompt)return;
    if(catalogue) {
        native<void(*)(void*)>("_ZN19MultipleValuePrompt11clearValuesEv")(row.prompt);
        for(const auto &value:row.values)
            add_value(row.prompt,value.second,std::any(value.first));
    }
    native<void(*)(void*,int)>("_ZN19MultipleValuePrompt12setSelectionEi")(row.prompt,selection(row,row.current));
}
bool query(const std::shared_ptr<Context> &context,Control &c,int &value) {
    const bool stock=context->profile==Profile::braille;
    native_settings::Backend backend(context->app,resolve);
    std::string result;
    if(stock) {
        if(!std::strcmp(c.key,"rate")){int n=backend.rate();if(n<0||n>14)return false;value=1+(n*99+7)/14;return true;}
        result=backend.get(c.key);if(result=="true")result="1";else if(result=="false")result="0";
    }else if(!command("get",c.key,nullptr,result))return false;
    if(!result.empty()&&result.back()=='\n')result.pop_back();
    if(result.empty()||result.size()>3)return false;
    int n=0;for(char ch:result){if(ch<'0'||ch>'9')return false;n=n*10+ch-'0';}
    // Keep the stored/provider rate stable; only the user-facing scale changes.
    if(!stock&&!std::strcmp(c.key,"rate")) {
        if(n<80||n>450)return false;
        n=1+((n-80)*99+185)/370;
    }
    if(n<c.low||n>c.high)return false;
    value=n;return true;
}
Shared label(const std::string &text) {
    void *p=::operator new(28);
    try{native<void *(*)(void *,const std::string &)>(label_ctor,true)(p,text);}
    catch(...){::operator delete(p);throw;}
    return Shared(p,[](void *v){auto table=*static_cast<void ***>(v);reinterpret_cast<void(*)(void*)>(table[1])(v);});
}
void error(const std::shared_ptr<Context> &c) noexcept {
    try {if(c->profile==Profile::nls31) {
        auto text=hwlabel("Could not save speech setting");
        native<void(*)(void*,const void*,int,int)>("_ZN7BaseApp9showErrorERK7HWLabel12FeedbackType14MessageRefresh")(c->app,text.get(),0,0);
        return;
    }
    native<void(*)(void*,Shared,int,int)>("_ZN7BaseApp9showErrorESt10shared_ptrI5LabelE12FeedbackType14MessageRefresh")
        (c->app,label("Could not save speech setting"),0,0);}catch(...){}
}
void synchronize(Control &c) {
    if(!c.prompt)return;
    if(c.toggle)native<void(*)(void*,bool)>("_ZN17ToggleValuePrompt21setFirstElementActiveEb")(c.prompt,c.current!=0);
    else native<void(*)(void*,int)>("_ZN19MultipleValuePrompt12setSelectionEi")(c.prompt,c.current-c.low);
}
void commit(std::weak_ptr<Context> weak,unsigned index,int value) noexcept {
    std::lock_guard<std::recursive_mutex> lock(mutex());auto c=weak.lock();if(!c||context()!=c)return;
    try {
        auto &row=c->controls[index];if(value<row.low||value>row.high){synchronize(row);error(c);return;}
        const bool stock=c->profile==Profile::braille;
        int stored=!std::strcmp(row.key,"rate")?(stock?((value-1)*14+49)/99:80+((value-1)*370+49)/99):value;
        std::string ignored,number=std::to_string(stored);
        bool saved;
        if(stock){
            native_settings::Backend backend(c->app,resolve);
            // Stock SpeechSettingsContainer blocks enabling MenuSpeak when
            // PrimaryTtsLocale and SystemLanguage disagree (native prefix2).
            if(value==1&&!std::strcmp(row.key,"MenuSpeak")&&!backend.menu_speech_available())saved=false;
            else saved=!std::strcmp(row.key,"rate")?backend.rate(stored):backend.set({{row.key,number}});
        }
        else saved=command("set",row.key,number.c_str(),ignored);
        // Native services may reject, clamp or asynchronously apply a request.
        // Read the effective native value before presenting a successful save.
        int actual;
        if(saved) {
            if(!stock){row.current=value;return;}
            const int expected=!std::strcmp(row.key,"rate")?1+(stored*99+7)/14:value;
            if(query(c,row,actual)&&actual==expected){row.current=actual;synchronize(row);return;}
        }
        if(query(c,row,actual))row.current=actual;
        synchronize(row);
        native<bool(*)(void*,bool)>("_ZN6Prompt14refreshDisplayEb")(row.prompt,true);
        error(c);
    }catch(...){
        auto &row=c->controls[index];
        try{int actual;if(query(c,row,actual))row.current=actual;}catch(...){}
        try{synchronize(row);native<bool(*)(void*,bool)>("_ZN6Prompt14refreshDisplayEb")(row.prompt,true);}catch(...){}
        error(c);
    }
}
void commit_provider(std::weak_ptr<Context> weak,unsigned index,const std::string &value) noexcept {
    std::lock_guard<std::recursive_mutex> lock(mutex());auto c=weak.lock();if(!c||context()!=c)return;
    try {
        auto &row=c->providers[index];std::string ignored;
        bool saved=false;
        if(plain(value)&&selection(row,value)>=0) {
            if(c->profile==Profile::braille){
                native_settings::Backend backend(c->app,resolve);
                if(index==1)saved=backend.voice(value);
                else if(value==row.current)saved=true;
                else {
                    native_settings::ProviderCatalog registered;
                    for(const auto &voice:backend.voices()) {
                        if(voice.name.rfind("bread-",0)==0&&!registered.find(voice))continue;
                        if(registered.engine(voice)==value){saved=backend.voice(voice.id);break;}
                    }
                }
            }
            else saved=provider_command("set",row.key,value.c_str(),ignored);
        }
        auto actual=row;
        bool read=query_provider(c,actual,false);
        if(read){row.current=actual.current;synchronize(row,false);}
        // Native onChangeValue closes its selection child after this callback.
        // Only the separate inactive Voice widget may have its values replaced.
        bool voice_ok=true;
        if(index==0) {
            auto voices=c->providers[1];voice_ok=query_provider(c,voices,true);
            auto &voice=c->providers[1];
            if(voice_ok){voice.values=std::move(voices.values);voice.current=std::move(voices.current);}
            else {voice.values={{"","Unavailable"}};voice.current.clear();}
            synchronize(voice,true);
        }
        if(!saved||!read||!voice_ok){synchronize(row,false);error(c);}
    }catch(...){
        auto &row=c->providers[index];
        try{auto actual=row;if(query_provider(c,actual,false))row.current=actual.current;}catch(...){}
        try{synchronize(row,false);}catch(...){}
        error(c);
    }
}
#include "engine_options_ui.h"
void build(const std::shared_ptr<Context> &c) {
    auto add=native<void *(*)(void*,void*)>(raw_add);
    auto destroy=native<void *(*)(void*)>("_ZN9ContainerD0Ev");
    auto allocate=[&](std::size_t size,auto initialize) {
        void *p=::operator new(size);try{initialize(p);}catch(...){::operator delete(p);throw;}
        return p;
    };
    const bool modern=c->profile==Profile::nls31;
    void *page=allocate(modern?248:240,[&](void *p){
        if(modern){auto title=hwlabel("Speech settings"),back=hwlabel("Back");native<Ctor31>(ctor31_1)(p,title.get(),c->app,c->root,back.get());}
        else native<Ctor>(ctor1)(p,"Speech settings",c->app,c->root,label("Back"));
    });
    c->submenu=Shared(page,[destroy](void *p){destroy(p);});
    auto add_provider=[&](unsigned index) {
        auto &row=c->providers[index];auto weak=std::weak_ptr<Context>(c);
        std::function<void(std::any)> changed=[weak,index](std::any value){
            if(auto id=std::any_cast<std::string>(&value))commit_provider(weak,index,*id);
        };
        void *p=allocate(modern?224:192,[&](void *v){construct_choice(v,row.title,page,std::move(changed));});
        add(page,p);row.prompt=p;synchronize(row,true);
    };
    for(unsigned i=0;i<c->controls.size();++i) {
        auto &row=c->controls[i];auto weak=std::weak_ptr<Context>(c);
        void *p;
        if(row.toggle) {
            std::function<void(bool)> changed=[weak,i](bool v){commit(weak,i,v?1:0);};
            std::function<bool(bool)> blocked;
            using Toggle=void *(*)(void*,Shared,void*,const std::string&,const std::string&,bool,
                const std::function<void(bool)>&,const std::function<bool(bool)>&,const std::string&);
            p=allocate(modern?208:192,[&](void *v){
                if(modern) {
                    auto title=hwlabel(row.title),on=hwlabel("On"),off=hwlabel("Off"),suffix=hwlabel("");
                    using Toggle31=void*(*)(void*,const void*,void*,void*,void*,bool,const std::function<void(bool)>&,const std::function<bool(bool)>&,void*);
                    native<Toggle31>(toggle31)(v,title.get(),page,on.get(),off.get(),row.current!=0,changed,blocked,suffix.get());
                }else native<Toggle>(toggle_ctor)(v,label(row.title),page,"On","Off",row.current!=0,changed,blocked,"");
            });
        } else {
            std::function<void(std::any)> changed=[weak,i](std::any value){
                if(auto number=std::any_cast<int>(&value))commit(weak,i,*number);
            };
            p=allocate(modern?224:192,[&](void *v){construct_choice(v,row.title,page,std::move(changed));});
            // Transfer the object to native Container before operations that may throw.
        }
        add(page,p);row.prompt=p;
        if(!row.toggle)for(int value=row.low;value<=row.high;++value) {
            const char *echo[]={"Off","Words","Characters","Characters and words"};
            auto title=std::string(!std::strcmp(row.key,"KeyboardEcho")?echo[value]:"");
            if(title.empty())title=std::to_string(value)+(!std::strcmp(row.key,"rate")?"%":"");
            add_value(p,title,std::any(value));
        }
        synchronize(row);
        if(i==0){add_provider(0);add_provider(1);}
    }
    c->engine.entry=engine_action(c,page,"Synthesizer settings",{});
}
bool activate(void *action) noexcept {
    std::lock_guard<std::recursive_mutex> lock(mutex());auto c=context();if(!c||(c->profile==Profile::braille?c->original!=action:c->action!=action))return false;
    try {
        for(auto &row:c->controls){int value;if(!query(c,row,value)){error(c);return true;}row.current=value;}
        auto providers=c->providers;
        for(auto &row:providers)if(!query_provider(c,row,true)){error(c);return true;}
        c->providers=std::move(providers);
        if(!c->submenu)build(c);else {
            for(auto &row:c->controls)synchronize(row);
            for(auto &row:c->providers)synchronize(row,true);
        }
        native<void(*)(void*,void*,bool,bool)>("_ZN7BaseApp19setCurrentContainerEP9Containerbb")(c->app,c->submenu.get(),true,true);
    }catch(...){c->submenu.reset();for(auto &row:c->controls)row.prompt=nullptr;for(auto &row:c->providers)row.prompt=nullptr;error(c);}
    return true;
}
void append(void *root) noexcept {
    auto c=context();if(!c||(c->profile!=Profile::nls&&c->profile!=Profile::nls31)||root!=c->root||c->action||adding)return;
    adding=true;
    try {
        const bool modern=c->profile==Profile::nls31;
        static std::array<void*,29> table;
        auto original=native<void**>("_ZTV11BasicAction");std::memcpy(table.data(),original,(modern?29:28)*sizeof(void*));
        table[3]=lookup("_ZN6PromptD1Ev");table[4]=lookup("_ZN6PromptD0Ev");table[modern?27:26]=reinterpret_cast<void*>(activate);
        if(!table[3]||!table[4])throw std::runtime_error("Missing native destructors");
        auto add=native<void *(*)(void*,void*)>(raw_add);
        void *p=::operator new(modern?120:112);
        try{
            if(modern){auto title=hwlabel("Speech");native<void*(*)(void*,const void*,void*)>("_ZN11BasicActionC1ERK7HWLabelP9Container")(p,title.get(),root);}
            else native<void *(*)(void*,Shared,void*)>("_ZN11BasicActionC1ESt10shared_ptrI5LabelEP9Container")(p,label("Speech"),root);
        }
        catch(...){::operator delete(p);throw;}
        *static_cast<void ***>(p)=table.data()+2;
        c->action=p;add(root,p);
    }catch(...){c->action=nullptr;}
    adding=false;
}
void invalidate(void *p,bool destroyed) noexcept {
    auto c=context();if(!c)return;
    if(c->original==p&&destroyed)c->original=nullptr;
    if(c->root!=p)return;
    if(!destroyed&&c->submenu) {
        try{native<void(*)(void*,void*,bool,bool)>("_ZN7BaseApp19setCurrentContainerEP9Containerbb")(c->app,c->root,false,false);}catch(...){}
    }
    c->action=nullptr;++c->engine.generation;c->engine.actions.clear();c->engine.editor.reset();c->engine.page.reset();c->engine.entry=nullptr;
    c->submenu.reset();for(auto &row:c->controls)row.prompt=nullptr;
    for(auto &row:c->providers)row.prompt=nullptr;
    if(destroyed)context().reset();
}
void *construct(const char *name,void *self,const std::string &title,void *app,void *parent,Shared close) {
    auto result=native<Ctor>(name)(self,title,app,parent,std::move(close));const int saved=errno;
    try {
        std::lock_guard<std::recursive_mutex> lock(mutex());
        auto supported=profile();
        if(supported!=Profile::unsupported&&!parent&&title=="Setting container"){
            auto c=std::shared_ptr<Context>(new Context);c->root=self;c->app=app;c->profile=supported;
            if(supported==Profile::braille)c->controls={
                {"TTSStatus","Speech",0,1,1,true,nullptr},{"rate","Rate",1,100,1,false,nullptr},
                {"MenuSpeak","Menu speech",0,1,1,true,nullptr},{"RoutingWordSpeak","Routing word",0,1,0,true,nullptr},
                {"PanningSpeak","Panning speech",0,1,0,true,nullptr},{"EchoDelete","Echo delete",0,1,1,true,nullptr},
                {"KeyboardEcho","Keyboard echo",0,3,1,false,nullptr}};
            context()=std::move(c);
        }
        auto c=context();if(c&&c->profile==Profile::braille&&c->app==app&&parent==c->root&&title=="Speech setting container")c->original=self;
    }catch(...){}
    errno=saved;return result;
}
void *construct31(const char *symbol,void *self,const void *title,void *app,void *parent,void *close) {
    auto result=native<Ctor31>(symbol)(self,title,app,parent,close);const int saved=errno;
    try {
        std::lock_guard<std::recursive_mutex> lock(mutex());
        if(profile()==Profile::nls31&&!parent&&
           native<std::string(*)(const void*)>("_ZNK7HWLabel12getTTSStringB5cxx11Ev",true)(title)=="Setting container") {
            auto c=std::shared_ptr<Context>(new Context);c->root=self;c->app=app;c->profile=Profile::nls31;context()=std::move(c);
        }
    }catch(...){}
    errno=saved;return result;
}
} // namespace
extern "C" void *settings_ctor31_1(void*,const void*,void*,void*,void*) asm("_ZN9ContainerC1ERK7HWLabelP7BaseAppPS_S0_");
extern "C" void *settings_ctor31_1(void *p,const void *n,void *a,void *parent,void *close){return construct31(ctor31_1,p,n,a,parent,close);}
extern "C" void *settings_ctor31_2(void*,const void*,void*,void*,void*) asm("_ZN9ContainerC2ERK7HWLabelP7BaseAppPS_S0_");
extern "C" void *settings_ctor31_2(void *p,const void *n,void *a,void *parent,void *close){return construct31(ctor31_2,p,n,a,parent,close);}

extern "C" void *settings_ctor1(void*,const std::string&,void*,void*,Shared) asm("_ZN9ContainerC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE");
extern "C" void *settings_ctor1(void *p,const std::string &n,void *a,void *parent,Shared close){return construct(ctor1,p,n,a,parent,std::move(close));}
extern "C" void *settings_ctor2(void*,const std::string&,void*,void*,Shared) asm("_ZN9ContainerC2ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE");
extern "C" void *settings_ctor2(void *p,const std::string &n,void *a,void *parent,Shared close){return construct(ctor2,p,n,a,parent,std::move(close));}
extern "C" void *settings_add_raw(void*,void*) asm("_ZN9Container9addPromptEP6Prompt");
extern "C" void *settings_add_raw(void *p,void *row){auto result=native<void *(*)(void*,void*)>(raw_add)(p,row);int saved=errno;{std::lock_guard<std::recursive_mutex> lock(mutex());append(p);}errno=saved;return result;}
extern "C" Shared settings_add_shared(void*,Shared) asm("_ZN9Container9addPromptESt10shared_ptrI6PromptE");
extern "C" Shared settings_add_shared(void *p,Shared row){auto result=native<Shared(*)(void*,Shared)>(shared_add)(p,std::move(row));int saved=errno;{std::lock_guard<std::recursive_mutex> lock(mutex());append(p);}errno=saved;return result;}
extern "C" Shared settings_add_index(void*,Shared,int) asm("_ZN9Container9addPromptESt10shared_ptrI6PromptEi");
extern "C" Shared settings_add_index(void *p,Shared row,int i){auto result=native<Shared(*)(void*,Shared,int)>(index_add)(p,std::move(row),i);int saved=errno;{std::lock_guard<std::recursive_mutex> lock(mutex());append(p);}errno=saved;return result;}
extern "C" void settings_clear(void*) asm("_ZN9Container5clearEv");
extern "C" void settings_clear(void *p){std::lock_guard<std::recursive_mutex> lock(mutex());invalidate(p,false);native<void(*)(void*)>("_ZN9Container5clearEv")(p);}
extern "C" void *settings_dtor1(void*) asm("_ZN9ContainerD1Ev");
extern "C" void *settings_dtor1(void *p){std::lock_guard<std::recursive_mutex> lock(mutex());invalidate(p,true);return native<void *(*)(void*)>("_ZN9ContainerD1Ev")(p);}
extern "C" void *settings_dtor2(void*) asm("_ZN9ContainerD2Ev");
extern "C" void *settings_dtor2(void *p){std::lock_guard<std::recursive_mutex> lock(mutex());invalidate(p,true);return native<void *(*)(void*)>("_ZN9ContainerD2Ev")(p);}

extern "C" void settings_current(void*,void*,bool,bool) asm("_ZN7BaseApp19setCurrentContainerEP9Containerbb");
extern "C" void settings_current(void *app,void *page,bool refresh,bool focus) {
    int saved=errno;
    {std::lock_guard<std::recursive_mutex> lock(mutex());auto c=context();
     if(c&&c->profile==Profile::braille&&c->app==app&&c->original&&page==c->original){(void)activate(page);errno=saved;return;}}
    native<void(*)(void*,void*,bool,bool)>("_ZN7BaseApp19setCurrentContainerEP9Containerbb")(app,page,refresh,focus);
}
extern "C" void settings_current_shared(void*,Shared,bool) asm("_ZN7BaseApp19setCurrentContainerESt10shared_ptrI9ContainerEb");
extern "C" void settings_current_shared(void *app,Shared page,bool refresh) {
    int saved=errno;
    {std::lock_guard<std::recursive_mutex> lock(mutex());auto c=context();
     if(c&&c->profile==Profile::braille&&c->app==app&&c->original&&page.get()==c->original){(void)activate(page.get());errno=saved;return;}}
    native<void(*)(void*,Shared,bool)>("_ZN7BaseApp19setCurrentContainerESt10shared_ptrI9ContainerEb")(app,std::move(page),refresh);
}
