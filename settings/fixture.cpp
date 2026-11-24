#include <any>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <cstdlib>
#include <dlfcn.h>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <regex>
#include <vector>
using Shared = std::shared_ptr<void>;
struct Item { std::string label, type; void *parent{}; bool active{};
    std::function<void(bool)> changed; std::function<bool(bool)> blocked;
    std::function<void(std::any)> selected; std::vector<std::any> values; std::vector<std::string> value_labels; int index{}; };
struct Page { std::string name; void *app{}, *parent{}; std::vector<Shared> items; };
static std::map<void *, Item> items;
static std::map<void *, Page> pages;
static std::map<void *, std::string> labels;
static void *current;
static unsigned errors, destroyed_pages;
static void *active_choice;
static void *native_speech_page;
static bool shared_activation;
#ifdef FIXTURE_NLS31
constexpr unsigned action_words=29, action_slot=25;
#else
constexpr unsigned action_words=28, action_slot=24;
#endif
extern "C" void *action_table[action_words] asm("_ZTV11BasicAction");
void *action_table[action_words]{};
static void *label_table[2]{};
static void *widget_table[28]{};
static void *page_table[44]{};
static void require(bool condition, const char *message) { if (!condition) throw std::runtime_error(message); }
extern "C" void *prompt_destroy(void *) asm("_ZN6PromptD1Ev");
extern "C" void *prompt_delete(void *) asm("_ZN6PromptD0Ev");
extern "C" void *prompt_destroy(void *p) { require(p!=active_choice,"destroying active choice callback");items.erase(p); return p; }
extern "C" void *prompt_delete(void *p) { prompt_destroy(p); ::operator delete(p); return p; }
static void label_delete(void *p) { labels.erase(p); ::operator delete(p); }
static Shared share_prompt(void *p) { return Shared(p, [](void *v) {
    auto table = *static_cast<void ***>(v);
    reinterpret_cast<void *(*)(void *)>(table[2])(v);
}); }
static void *make_item(const std::string &label, void *parent, const char *type) {
    void *p = ::operator new(112); *static_cast<void ***>(p) = widget_table + 2;
    items[p].label = label; items[p].parent = parent; items[p].type = type; return p;
}
#ifndef FIXTURE_NLS31
extern "C" void *label_ctor(void *, const std::string &) asm("_ZN5LabelC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");
extern "C" void *label_ctor(void *p, const std::string &text) {
    *static_cast<void ***>(p) = label_table; labels[p] = text; return p;
}
extern "C" void *action_ctor(void *, Shared, void *) asm("_ZN11BasicActionC1ESt10shared_ptrI5LabelEP9Container");
extern "C" void *action_ctor(void *p, Shared label, void *parent) {
    *static_cast<void ***>(p) = action_table + 2;
    items[p].label = labels.at(label.get()); items[p].parent = parent; items[p].type = "action"; return p;
}
#define CTOR1 "_ZN9ContainerC1ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE"
#define CTOR2 "_ZN9ContainerC2ERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP7BaseAppPS_St10shared_ptrI5LabelE"
extern "C" void *page_ctor(void *, const std::string &, void *, void *, Shared) asm(CTOR1);
extern "C" void *page_ctor(void *p, const std::string &name, void *app, void *parent, Shared close) {
    *static_cast<void***>(p)=page_table+2;
    pages[p] = Page{name, app, parent, {}};
    if (parent && close) pages[p].items.push_back(share_prompt(make_item(labels.at(close.get()), p, "back")));
    return p;
}
extern "C" void *page_ctor2(void *, const std::string &, void *, void *, Shared) asm(CTOR2);
extern "C" void *page_ctor2(void *p, const std::string &n, void *a, void *parent, Shared close) {
    return page_ctor(p, n, a, parent, std::move(close));
}
#endif
extern "C" void *get_app(const void *) asm("_ZNK9Container10getBaseAppEv");
extern "C" void *get_app(const void *p) { return pages.at(const_cast<void *>(p)).app; }
static void insert(void *page, Shared p, int index = -1) {
    auto &v = pages.at(page).items;
    if (index >= 0 && static_cast<unsigned>(index) <= v.size()) v.insert(v.begin()+index, std::move(p));
    else if (!v.empty() && items.at(v.back().get()).type == "back") v.insert(v.end()-1, std::move(p));
    else v.push_back(std::move(p));
}
extern "C" void *add_raw(void *, void *) asm("_ZN9Container9addPromptEP6Prompt");
extern "C" void *add_raw(void *page, void *p) { insert(page, share_prompt(p)); return p; }
extern "C" Shared add_shared(void *, Shared) asm("_ZN9Container9addPromptESt10shared_ptrI6PromptE");
extern "C" Shared add_shared(void *page, Shared p) { insert(page, p); return p; }
extern "C" Shared add_index(void *, Shared, int) asm("_ZN9Container9addPromptESt10shared_ptrI6PromptEi");
extern "C" Shared add_index(void *page, Shared p, int i) { insert(page, p, i); return p; }
extern "C" void clear_page(void *) asm("_ZN9Container5clearEv");
extern "C" void clear_page(void *p) { pages.at(p).items.clear(); }
extern "C" void *destroy_page(void *) asm("_ZN9ContainerD1Ev");
extern "C" void *destroy_page(void *p) { pages.erase(p); ++destroyed_pages; return p; }
extern "C" void *destroy_page2(void *) asm("_ZN9ContainerD2Ev");
extern "C" void *destroy_page2(void *p) { return destroy_page(p); }
extern "C" void *delete_page(void *) asm("_ZN9ContainerD0Ev");
extern "C" void *delete_page(void *p) { destroy_page(p); ::operator delete(p); return p; }
extern "C" void set_current(void *, void *, bool, bool) asm("_ZN7BaseApp19setCurrentContainerEP9Containerbb");
extern "C" void set_current(void *, void *p, bool, bool) { current = p; }
extern "C" void set_current_shared(void *, Shared, bool) asm("_ZN7BaseApp19setCurrentContainerESt10shared_ptrI9ContainerEb");
extern "C" void set_current_shared(void *app, Shared p, bool refresh) {set_current(app,p.get(),refresh,true);}
static std::map<std::string,std::string> native_values;
static int native_rate=5,native_writes=0,voice_switches=0;
static char settings_helper[64];
static int settings_proxy,audio_proxy;
static void native_log(const std::string &text) {std::ofstream(std::getenv("UI_CALLS"),std::ios::app)<<text<<'\n';}
static bool native_fail(const char *key) {const char *p=std::getenv("UI_NATIVE_FAIL");return p&&key==std::string(p);}
static std::string fixture_escape(std::string value) {std::size_t i=0;while((i=value.find('&',i))!=std::string::npos){value.replace(i,1,"&amp;");i+=5;}return value;}
static std::string fixture_unescape(std::string value) {std::size_t i=0;while((i=value.find("&amp;",i))!=std::string::npos){value.replace(i,5,"&");++i;}return value;}
extern "C" void *setting_instance() asm("_ZN13SettingHelper11getInstanceEv");
extern "C" void *setting_instance() {void *proxy=&settings_proxy;std::memcpy(settings_helper+36,&proxy,sizeof proxy);return settings_helper;}
extern "C" bool native_language_match(std::string,std::string,unsigned) asm("_ZN8hwcommon11strCmpBeginENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES5_j");
extern "C" bool native_language_match(std::string a,std::string b,unsigned count) {require(count==2,"wrong native language comparison");return a.substr(0,count)==b.substr(0,count);}
extern "C" std::string native_get(void *,const std::string &) asm("_ZN8hwcommon17DBusSettingsProxy10getSettingERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");
extern "C" std::string native_get(void *p,const std::string &key) {
    require(p==&settings_proxy,"wrong native settings proxy");native_log("native get "+key);
    if(native_fail("get"))return "<!DOCTYPE bad><BrailleReaderProfile/>";
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?><BrailleReaderProfile version=\"0.4\"><Setting name=\""+key+"\">"+fixture_escape(native_values.at(key))+"</Setting></BrailleReaderProfile>";
}
extern "C" bool native_set(void *,const std::string &) asm("_ZN8hwcommon17DBusSettingsProxy10setSettingERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE");
extern "C" bool native_set(void *p,const std::string &xml) {
    require(p==&settings_proxy,"wrong native write proxy");native_log("native set "+xml);++native_writes;
    if(native_fail("throw"))throw std::runtime_error("native service unavailable");
    require(xml.find("<BrailleReaderProfile version=\"0.4\">")!=std::string::npos,"wrong SettingMap root");
    std::regex row("<Setting name=\"([^\"]+)\">([^<]*)</Setting>");std::map<std::string,std::string> updates;
    for(std::sregex_iterator i(xml.begin(),xml.end(),row),end;i!=end;++i)updates[(*i)[1]]=fixture_unescape((*i)[2]);
    require(!updates.empty(),"empty native setting write");
    for(const auto &entry:updates)if(native_fail(entry.first.c_str()))return false;
    for(const auto &entry:updates)native_values.at(entry.first)=entry.second;
    return true;
}
extern "C" Shared native_audio(void *) asm("_ZN7BaseApp19getAudioServerProxyEv");
extern "C" Shared native_audio(void *) {return Shared(&audio_proxy,[](void*){});}
extern "C" int native_get_rate(void *,int) asm("_ZN14libaudioclient20DBusAudioServerProxy15getAudioControlENS_12AudioControlE");
extern "C" int native_get_rate(void *p,int control) {require(p==&audio_proxy&&control==5,"wrong native rate control");return native_fail("rate_get")?15:native_rate;}
extern "C" void native_set_rate(void *,int,int,const bool&,const int&,const bool&) asm("_ZN14libaudioclient20DBusAudioServerProxy16applyAudioActionENS_12AudioControlENS_11AudioActionERKbRKiS4_");
extern "C" void native_set_rate(void *p,int control,int action,const bool &silent,const int &value,const bool &beep) {
    require(p==&audio_proxy&&control==5&&action==4&&silent&&beep,"wrong native rate request");
    require(value>=0&&value<=14,"native rate outside bounds");native_log("native rate "+std::to_string(value));++native_writes;
    if(!native_fail("rate"))native_rate=value;
}
extern "C" std::string native_voices(void *) asm("_ZN14libaudioclient20DBusAudioServerProxy21getAvailableTtsVoicesB5cxx11Ev");
extern "C" std::string native_voices(void *p) {
    require(p==&audio_proxy,"wrong voice catalogue proxy");
    if(native_fail("voices"))return "<voices><voiceInfo name=\"bad\" isoCode=\"en\"/><voiceInfo name=\"bad\" isoCode=\"en\"/></voices>";
    std::string result="<voices><voiceInfo name=\"Rachel\" isoCode=\"en_US\" buildNumber=\"1\"/><voiceInfo name=\"Maria\" isoCode=\"es_ES\"/><voiceInfo name=\"A &amp; B\" isoCode=\"en_GB\"/>";
    if(getenv("UI_NATIVE_EXTERNAL")) result+="<voiceInfo name=\"bread-5-first-alpha\" isoCode=\"en-US\"/><voiceInfo name=\"bread-5-first-beta\" isoCode=\"de-DE\"/><voiceInfo name=\"bread-6-second-alpha\" isoCode=\"fr-FR\"/>";
    return result+"</voices>";
}
extern "C" void *displayer_instance() asm("_ZN9Displayer11getInstanceEv");
extern "C" void *displayer_instance() {return &audio_proxy;}
extern "C" void native_switch(void *,int,const std::string&,const std::string&) asm("_ZN9Displayer11switchVoiceEN14libaudioclient15MessagePriorityERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES9_");
extern "C" void native_switch(void *p,int priority,const std::string &voice,const std::string &locale) {
    require(p==&audio_proxy&&priority==3,"wrong menu voice priority");require(voice==native_values.at("PrimaryTtsVoice")&&locale==native_values.at("PrimaryTtsLocale"),"voice switched before persistence");++voice_switches;
}
#ifndef FIXTURE_NLS31
extern "C" void show_error(void *, Shared, int, int) asm("_ZN7BaseApp9showErrorESt10shared_ptrI5LabelE12FeedbackType14MessageRefresh");
extern "C" void show_error(void *, Shared text, int, int) { require(!labels.at(text.get()).empty(), "empty error"); ++errors; }
#endif
extern "C" bool refresh_prompt(void *, bool) asm("_ZN6Prompt14refreshDisplayEb");
extern "C" bool refresh_prompt(void *p, bool) { require(items.count(p)!=0,"refreshing dead prompt");return true; }
#ifndef FIXTURE_NLS31
extern "C" void *toggle_ctor(void *, Shared, void *, const std::string &, const std::string &, bool,
    const std::function<void(bool)> &, const std::function<bool(bool)> &, const std::string &)
    asm("_ZN17ToggleValuePromptC1ESt10shared_ptrI5LabelEP9ContainerRKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEESC_bRKSt8functionIFvbEERKSD_IFbbEESC_");
extern "C" void *toggle_ctor(void *p, Shared label, void *parent, const std::string &, const std::string &, bool active,
    const std::function<void(bool)> &changed, const std::function<bool(bool)> &blocked, const std::string &) {
    *static_cast<void ***>(p) = widget_table+2;
    auto &v = items[p]; v.label=labels.at(label.get());v.parent=parent;v.type="toggle";
    v.active=active;v.changed=changed;v.blocked=blocked;return p;
}
#endif
extern "C" void set_toggle(void *, bool) asm("_ZN17ToggleValuePrompt21setFirstElementActiveEb");
extern "C" void set_toggle(void *p, bool v) { items.at(p).active=v; }
#ifndef FIXTURE_NLS31
extern "C" void *choice_ctor(void *, Shared, void *, std::function<void(std::any)>)
    asm("_ZN19MultipleValuePromptC1ESt10shared_ptrI5LabelEP9ContainerSt8functionIFvSt3anyEE");
extern "C" void *choice_ctor(void *p, Shared label, void *parent, std::function<void(std::any)> changed) {
    *static_cast<void ***>(p)=widget_table+2;auto &v=items[p];v.label=labels.at(label.get());v.parent=parent;
    v.type="choice";v.selected=std::move(changed);return p;
}
extern "C" void choice_value(void *, const std::string &, const std::any &)
    asm("_ZN19MultipleValuePrompt8addValueERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEERKSt3any");
extern "C" void choice_value(void *p, const std::string &label, const std::any &v) { items.at(p).values.push_back(v);items.at(p).value_labels.push_back(label); }
#endif
extern "C" void choice_select(void *, int) asm("_ZN19MultipleValuePrompt12setSelectionEi");
extern "C" void choice_select(void *p, int i) { require(i>=0 && static_cast<unsigned>(i)<items.at(p).values.size(), "bad index");items.at(p).index=i; }
extern "C" void choice_clear(void *) asm("_ZN19MultipleValuePrompt11clearValuesEv");
extern "C" void choice_clear(void *p) {require(p!=active_choice,"clearing active choice");items.at(p).values.clear();items.at(p).value_labels.clear();}
#ifdef FIXTURE_NLS31
#include "fixture31.h"
#endif
#include "fixture_engine_options.h"
static void *find(void *page, const char *label) {
    for (const auto &p: pages.at(page).items) if(items.at(p.get()).label==label)return p.get();
    for(const auto &p:pages.at(page).items)if(items.at(p.get()).label.rfind(std::string(label)+": ",0)==0)return p.get();
    throw std::runtime_error(std::string("missing ")+label);
}
static void activate(void *p) {
    if(items.at(p).type=="back"){current=pages.at(items.at(p).parent).parent;return;}
    if(items.at(p).type=="native-speech") {
        if(shared_activation)set_current_shared(pages.at(native_speech_page).app,Shared(native_speech_page,[](void*){}),true);
        else set_current(pages.at(native_speech_page).app,native_speech_page,true,true);
        return;
    }
    auto table=*static_cast<void ***>(p); require(reinterpret_cast<bool(*)(void*)>(table[action_slot])(p), "activation failed");
}
static void change(void *page,const char *name,int value) {
    auto p=find(page,name);auto &v=items.at(p);
    if(v.type=="toggle"){if(v.blocked&&v.blocked(v.active))return;v.active=!v.active;v.changed(v.active);}
    else {int i=0;for(const auto &a:v.values){if(std::any_cast<int>(a)==value){v.index=i;v.selected(a);return;}++i;}throw std::runtime_error("choice missing");}
}
static void change_string(void *page,const char *name,const std::string &value) {
    auto p=find(page,name);auto &v=items.at(p);int i=0;
    for(const auto &a:v.values){if(std::any_cast<std::string>(a)==value){
        v.index=i;auto copy=a;active_choice=p;v.selected(copy);active_choice=nullptr;
        require(items.count(p)!=0,"callback deleted choice");return;}++i;}
    throw std::runtime_error("string choice missing");
}
static std::string selected(void *page,const char *name) {
    auto &v=items.at(find(page,name));return std::any_cast<std::string>(v.values.at(v.index));
}
#include "fixture_engine_scenarios.h"
extern "C" int fixture_run(const char *argument) {
    try {
        require(dlopen("libhwcommon.so",RTLD_LAZY)!=nullptr,"fixture hwcommon alias");
        if(std::string(argument).rfind("native_",0)==0)require(dlopen("libaudioclient.so",RTLD_LAZY)!=nullptr,"fixture audioclient alias");
        label_table[1]=reinterpret_cast<void*>(label_delete);
        widget_table[3]=reinterpret_cast<void*>(prompt_destroy);widget_table[4]=reinterpret_cast<void*>(prompt_delete);
        std::string mode(argument);int app=1;void *root=::operator new(240);
        page_ctor(root,"Setting container",&app,nullptr,{});current=root;
        if(mode.rfind("native_",0)==0) {
            require(dlopen("libaudioclient.so",RTLD_LAZY)!=nullptr,"fixture audioclient alias");
            native_values={{"TTSStatus","1"},{"MenuSpeak","1"},{"RoutingWordSpeak","0"},{"PanningSpeak","1"},{"EchoDelete","1"},{"KeyboardEcho","3"},{"PrimaryTtsVoice","Rachel"},{"PrimaryTtsLocale","en_US"},{"SystemLanguage","en_US"}};
            if(mode=="native_empty_locale")native_values["PrimaryTtsLocale"]="";
            if(mode=="native_removed_provider"){native_values["PrimaryTtsVoice"]="bread-5-first-alpha";native_values["PrimaryTtsLocale"]="en-US";}
            if(mode=="native_menu_blocked"){native_values["MenuSpeak"]="0";native_values["SystemLanguage"]="fr_FR";}
            auto initial=native_values;
            native_speech_page=::operator new(288);page_ctor(native_speech_page,"Speech setting container",&app,root,{});
            add_raw(root,make_item("Speech settings",root,"native-speech"));
            require(pages.at(root).items.size()==1,"stock Speech action duplicated");
            void *other=::operator new(240);page_ctor(other,"Other",&app,root,{});set_current(&app,other,true,true);require(current==other,"unrelated page redirected");
            set_current(&app,root,true,true);shared_activation=mode=="native_shared";
            activate(find(root,"Speech settings"));
            if(mode=="native_guard")require(current==native_speech_page&&native_writes==0&&errors==0,"native profile guard bypassed");
            else if(mode=="native_unavailable")require(current==root&&errors==1,"invalid native backend opened");
            else {
                require(current!=root&&current!=native_speech_page,"stock Speech page was not overridden");void *speech=current;
                require(native_values==initial&&native_writes==0&&voice_switches==0,"opening changed native preferences");
                require(pages.at(speech).items.size()==11,"native options lost");
                require(selected(speech,"Synthesizer")=="native:acapela","native default changed");
                require(items.at(find(speech,"Synthesizer")).values.size()==(mode=="native_external"?3:mode=="native_engine"?2:1),"wrong native engine choices");
                auto &rate=items.at(find(speech,"Rate"));require(rate.index==35&&rate.value_labels.front()=="1%"&&rate.value_labels.back()=="100%","native percentage scale");
                auto &echo=items.at(find(speech,"Keyboard echo"));require(echo.values.size()==4&&echo.index==3,"native echo modes lost");
                require(echo.value_labels==std::vector<std::string>({"Off","Words","Characters","Characters and words"}),"wrong native echo enum mapping");
                const auto original_voice=selected(speech,"Voice");
                if(mode=="native_external") {
                    change_string(speech,"Synthesizer","first");
                    require(selected(speech,"Synthesizer")=="first"&&items.at(find(speech,"Voice")).values.size()==2,"external voice grouping failed");
                    require(native_values.at("PrimaryTtsVoice")=="bread-5-first-alpha","provider was not selected natively");
                    const auto &voice=items.at(find(speech,"Voice"));
                    change_string(speech,"Voice",std::any_cast<std::string>(voice.values.at(1)));
                    require(native_values.at("PrimaryTtsVoice")=="bread-5-first-beta"&&native_values.at("PrimaryTtsLocale")=="de-DE","external voice locale not saved");
                    change_string(speech,"Synthesizer","native:acapela");
                    require(native_values.at("PrimaryTtsVoice")=="Rachel"&&items.at(find(speech,"Voice")).values.size()==3,"native voices not restored");
                    require(errors==0,"external selection raised error");
                }
                if(mode=="native_controls") {
                    change(speech,"Rate",1);require(native_rate==0,"minimum native rate");change(speech,"Rate",100);require(native_rate==14,"maximum native rate");change(speech,"Rate",50);require(native_rate==7,"middle native rate");
                    change(speech,"Speech",0);change(speech,"Menu speech",0);change(speech,"Routing word",1);change(speech,"Panning speech",0);change(speech,"Echo delete",0);change(speech,"Keyboard echo",2);
                    require(native_values.at("TTSStatus")=="0"&&native_values.at("MenuSpeak")=="0"&&native_values.at("RoutingWordSpeak")=="1"&&native_values.at("PanningSpeak")=="0"&&native_values.at("EchoDelete")=="0"&&native_values.at("KeyboardEcho")=="2","native controls disconnected");
                }
                if(mode=="native_failure") {change(speech,"Rate",100);require(native_rate==5&&items.at(find(speech,"Rate")).index==35&&errors==1,"native failed rate not restored");}
                if(mode=="native_toggle_failure"||mode=="native_toggle_exception") {change(speech,"Speech",0);require(items.at(find(speech,"Speech")).active&&native_values.at("TTSStatus")=="1"&&errors==1,"native failed toggle not restored");}
                if(mode=="native_menu_blocked") {change(speech,"Menu speech",1);require(native_values.at("MenuSpeak")=="0"&&!items.at(find(speech,"Menu speech")).active&&native_writes==0&&errors==1,"native menu language restriction bypassed");}
                if(mode=="native_voice"||mode=="native_voice_failure"||mode=="native_voice_exception") {
                    auto &voice=items.at(find(speech,"Voice"));const auto id=std::any_cast<std::string>(voice.values.at(1));change_string(speech,"Voice",id);
                    if(mode=="native_voice")require(native_values.at("PrimaryTtsVoice")=="Maria"&&native_values.at("PrimaryTtsLocale")=="es_ES"&&voice_switches==1,"native voice not committed");
                    else require(selected(speech,"Voice")==original_voice&&native_values==initial&&voice_switches==0&&errors==1,"native failed voice not restored");
                }
                if(mode=="native_voice_entities") {
                    auto &voice=items.at(find(speech,"Voice"));const auto id=std::any_cast<std::string>(voice.values.at(2));change_string(speech,"Voice",id);
                    require(native_values.at("PrimaryTtsVoice")=="A & B"&&native_values.at("PrimaryTtsLocale")=="en_GB"&&voice_switches==1,"XML voice escaping failed");
                }
                if(mode=="native_engine")run_engine_scenario(speech,"engine_native");
                activate(find(speech,"Back"));require(current==root,"native replacement Back failed");
                if(mode=="native_lifecycle") {auto old=destroyed_pages;clear_page(root);require(destroyed_pages>old,"native replacement leaked on clear");add_raw(root,make_item("Speech settings",root,"native-speech"));activate(find(root,"Speech settings"));require(current!=native_speech_page,"native redirect lost on rebuild");}
                if(mode=="native_shared") {set_current(&app,root,true,true);shared_activation=false;activate(find(root,"Speech settings"));require(current==speech,"raw/shared activation differs");}
            }
            current=root;delete_page(root);delete_page(native_speech_page);delete_page(other);
            require(pages.empty()&&items.empty()&&labels.empty(),"native UI objects leaked");printf("PASS %s\n",argument);return 0;
        }
        void *unrelated=::operator new(240);page_ctor(unrelated,"Other",&app,nullptr,{});
        add_raw(unrelated,make_item("Other",unrelated,"native"));require(pages.at(unrelated).items.size()==1,"wrong root matched");
        void *parented=::operator new(240);page_ctor(parented,"Setting container",&app,root,{});
        add_raw(parented,make_item("Child",parented,"native"));require(pages.at(parented).items.size()==1,"parented page matched root");
        add_raw(root,make_item("Native",root,"native"));
        if(mode=="untouched"){require(pages.at(root).items.size()==1,"guard bypass");}
        else {
            require(pages.at(root).items.size()==2,"missing Speech action");
            auto extra=share_prompt(make_item("Shared",root,"native"));
            auto returned=add_shared(root,extra);require(returned.get()==extra.get(),"shared return ABI");
            auto indexed=add_index(root,extra,0);require(indexed.get()==extra.get(),"indexed return ABI");
            require(pages.at(root).items.size()==4,"Speech duplicated");
            if(mode=="unavailable") {
                activate(find(root,"Speech"));require(current==root && errors==1,"invalid catalogue was opened or error hidden");
            } else {
            activate(find(root,"Speech"));void *speech=current;require(speech!=root,"did not navigate");
            require(pages.at(speech).parent==root,"wrong parent");require(pages.at(speech).items.size()==7,"wrong controls");
            require(items.at(pages.at(speech).items[1].get()).label=="Synthesizer","Synthesizer row order");
            require(items.at(pages.at(speech).items[2].get()).label=="Voice","Voice row order");
            require(selected(speech,"Synthesizer")=="first" && selected(speech,"Voice")=="en","provider defaults");
            require(items.at(pages.at(speech).items.back().get()).label=="Back","missing native Back");
            require(items.at(find(speech,"Rate")).values.size()==100,"rate percentage bounds");
            require(items.at(find(speech,"Rate")).value_labels.front()=="1%" && items.at(find(speech,"Rate")).value_labels.back()=="100%","rate percentage labels");
            for(const auto &item:pages.at(speech).items)require(items.at(item.get()).label!="Volume","Volume still exposed");
            require(items.at(find(speech,"Rate")).index==17,"rate default percentage");
            if(mode=="controls") {change(speech,"Rate",1);change(speech,"Rate",50);change(speech,"Rate",100);change(speech,"Rate",33);change(speech,"Keyboard echo",0);change(speech,"Speech",0);}
            if(mode=="failure") {change(speech,"Rate",33);require(items.at(find(speech,"Rate")).index==17,"failed value not reset");require(errors==1,"failure not visible");}
            if(mode=="providers") {change_string(speech,"Synthesizer","second");require(selected(speech,"Voice")=="default","voice not refreshed");change_string(speech,"Voice","other");require(selected(speech,"Voice")=="other","voice not selected");}
            if(mode=="provider_failure") {change_string(speech,"Synthesizer","second");require(selected(speech,"Synthesizer")=="first","failed synth not restored");require(selected(speech,"Voice")=="en","failed synth changed voice");require(errors==1,"provider failure hidden");}
            if(mode=="voice_failure") {change_string(speech,"Voice","es");require(selected(speech,"Voice")=="en","failed voice not restored");require(errors==1,"voice failure hidden");}
            if(mode=="voice_unavailable") {change_string(speech,"Synthesizer","second");require(selected(speech,"Voice").empty(),"stale provider voice left selectable");require(items.at(find(speech,"Voice")).values.size()==1,"stale voice catalogue retained");require(errors==1,"catalogue failure hidden");}
            if(mode=="large_catalog")require(items.at(find(speech,"Voice")).values.size()==512,"large voice catalogue truncated");
            if(mode.rfind("engine_",0)==0)run_engine_scenario(speech,mode);
            activate(find(speech,"Back"));require(current==root,"Back did not return");
            if(mode=="catalog_reopen") {setenv("UI_NEW_PROVIDER","1",1);activate(find(root,"Speech"));require(items.at(find(current,"Synthesizer")).values.size()==3,"catalogue not reloaded");activate(find(current,"Back"));}
            if(mode=="lifecycle") {unsigned before=destroyed_pages;clear_page(root);require(destroyed_pages>before,"submenu allocation leaked");
                add_raw(root,make_item("Rebuilt",root,"native"));require(pages.at(root).items.size()==2,"no rebuilt Speech action");
                activate(find(root,"Speech"));require(current!=root,"rebuilt submenu unavailable");}
            }
        }
        current=root;delete_page(root);delete_page(unrelated);delete_page(parented);
        require(pages.empty(),"page leak");require(items.empty(),"prompt leak");require(labels.empty(),"label leak");
#ifdef FIXTURE_NLS31
        require(hw_live31==0,"HWLabel temporary leak");
#endif
        printf("PASS %s\n",argument);return 0;
    } catch(const std::exception &e){fprintf(stderr,"fixture: %s\n",e.what());return 1;}
}
