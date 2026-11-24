#include "native-protocol.h"
namespace native_settings {
// Resolver lanes: 0=BaseApp, 1=hwcommon, 2=audioclient. All are pinned before use.
using Resolver=void *(*)(const char*,int);
class Backend {
    void *app;Resolver resolve;
    template<class T>T call(const char *name,int lane){auto p=resolve(name,lane);if(!p)throw std::runtime_error("Missing native speech interface");return reinterpret_cast<T>(p);}
    void *settings() {
        auto helper=call<void*(*)()>("_ZN13SettingHelper11getInstanceEv",1)();if(!helper)throw std::runtime_error("Missing native setting helper");
        void *proxy{};std::memcpy(&proxy,static_cast<char*>(helper)+36,sizeof proxy);
        if(!proxy)throw std::runtime_error("Missing native setting proxy");
        return proxy;
    }
    Shared audio(){auto p=call<Shared(*)(void*)>("_ZN7BaseApp19getAudioServerProxyEv",0)(app);if(!p)throw std::runtime_error("Missing native audio proxy");return p;}
public:
    Backend(void *application,Resolver resolver):app(application),resolve(resolver){}
    bool menu_speech_available() {
        auto locale=get("PrimaryTtsLocale"),language=get("SystemLanguage");
        return call<bool(*)(std::string,std::string,unsigned)>("_ZN8hwcommon11strCmpBeginENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES5_j",1)(locale,language,2);
    }
    std::string get(const std::string &key) {
        auto text=call<std::string(*)(void*,const std::string&)>("_ZN8hwcommon17DBusSettingsProxy10getSettingERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE",1)(settings(),key);
        return setting(text,key);
    }
    bool set(const std::vector<std::pair<std::string,std::string>> &values) {
        std::string xml="<?xml version=\"1.0\" encoding=\"utf-8\"?><BrailleReaderProfile version=\"0.4\">";
        for(const auto &row:values)xml+="<Setting name=\""+escape(row.first)+"\">"+escape(row.second)+"</Setting>";
        xml+="</BrailleReaderProfile>";
        return call<bool(*)(void*,const std::string&)>("_ZN8hwcommon17DBusSettingsProxy10setSettingERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE",1)(settings(),xml);
    }
    int rate(){auto p=audio();return call<int(*)(void*,int)>("_ZN14libaudioclient20DBusAudioServerProxy15getAudioControlENS_12AudioControlE",2)(p.get(),5);}
    bool rate(int value) {
        if(value<0||value>14)return false;
        auto p=audio();bool silent=true;
        call<void(*)(void*,int,int,const bool&,const int&,const bool&)>("_ZN14libaudioclient20DBusAudioServerProxy16applyAudioActionENS_12AudioControlENS_11AudioActionERKbRKiS4_",2)(p.get(),5,4,silent,value,silent);
        return rate()==value;
    }
    std::vector<Voice> voices() {
        auto p=audio();auto xml=call<std::string(*)(void*)>("_ZN14libaudioclient20DBusAudioServerProxy21getAvailableTtsVoicesB5cxx11Ev",2)(p.get());
        std::vector<Voice> rows;collect(Xml(xml).parse(),rows);if(rows.empty())throw std::runtime_error("No native voices");return rows;
    }
    std::string voice(){
        auto name=get("PrimaryTtsVoice"),locale=get("PrimaryTtsLocale");
        if(!locale.empty())return voice_id(name,locale);
        // Stock defaults deliberately leave PrimaryTtsLocale empty. Resolve a
        // unique installed name for display without writing back inferred data.
        std::string id;
        for(const auto &v:voices())if(v.name==name){if(!id.empty())throw std::runtime_error("Ambiguous native voice");id=v.id;}
        return id;
    }
    bool voice(const std::string &id) {
        for(const auto &v:voices())if(v.id==id) {
            if(!set({{"PrimaryTtsVoice",v.name},{"PrimaryTtsLocale",v.locale}}))return false;
            if(voice()!=id)return false;
            auto displayer=call<void*(*)()>("_ZN9Displayer11getInstanceEv",0)();
            if(!displayer)throw std::runtime_error("Missing native speech displayer");
            call<void(*)(void*,int,const std::string&,const std::string&)>("_ZN9Displayer11switchVoiceEN14libaudioclient15MessagePriorityERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEES9_",0)(displayer,3,v.name,v.locale);return true;
        }return false;
    }
};
} // namespace native_settings
