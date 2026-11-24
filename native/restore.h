// Restore only this adapter's saved native voice selections before removal.
#pragma once
#include "native-protocol.h"
#include "bounded-command.h"

static inline std::string native_request(const char *destination,const char *object,
                                         const char *method,const std::string &argument={}) {
    const char *tool=std::getenv("BREAD_SPEECH_DBUS_SEND");if(!tool||!*tool)tool="/usr/bin/dbus-send";
    std::string target=std::string("--dest=")+destination;
    std::string value="string:"+argument;
    const char *args[]={tool,"--system","--print-reply=literal","--reply-timeout=2000",
                        target.c_str(),object,method,argument.empty()?nullptr:value.c_str(),nullptr};
    std::string out;if(!run_command(args,65536,out))throw std::runtime_error("Native speech service unavailable");
    return out;
}
static inline std::string native_setting(const std::string &key) {
    return native_settings::setting(native_request("com.humanware.service.baker","/settings",
                                                   "hwcommon.settings.getSetting",key),key);
}
static inline int restore_native(const char *engine=nullptr) {
    try {
        char managed_prefix[160]="bread-";if(engine)bread_voice_name(managed_prefix,sizeof managed_prefix,engine,"");
        std::vector<std::pair<std::string,std::string>> managed;
        for(const std::string prefix:{"PrimaryTts","SecondaryTts"}) {
            auto name=native_setting(prefix+"Voice");
            if(name.rfind(managed_prefix,0)==0)managed.emplace_back(prefix,native_setting(prefix+"Locale"));
        }
        if(managed.empty())return 0;
        auto xml=native_request("com.humanware.service.audioserver","/audio_server",
                                "libaudioclient.audioServer.service.getAvailableTtsVoices");
        std::vector<native_settings::Voice> voices;
        native_settings::collect(native_settings::Xml(xml).parse(),voices);
        voices.erase(std::remove_if(voices.begin(),voices.end(),[](const native_settings::Voice &v){
            return v.name.rfind("bread-",0)==0||v.name=="OpenEVV"||v.name=="Eloquence (OpenEVV)";
        }),voices.end());
        if(voices.empty())throw std::runtime_error("No native voice available for restoration");
        std::vector<std::pair<std::string,std::string>> expected;
        std::string update="<?xml version=\"1.0\" encoding=\"utf-8\"?><BrailleReaderProfile version=\"0.4\">";
        auto language=[](std::string value){
            if(value.size()<2)return std::string();
            value.resize(2);
            for(auto &c:value)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
            return value;
        };
        for(const auto &item:managed) {
            const native_settings::Voice *voice=nullptr;
            for(const auto &v:voices)if(v.locale==item.second){voice=&v;break;}
            if(!voice)for(const auto &v:voices)if(language(v.locale)==language(item.second)){voice=&v;break;}
            if(!voice){auto system=native_setting("SystemLanguage");for(const auto &v:voices)if(language(v.locale)==language(system)){voice=&v;break;}}
            if(!voice)voice=&voices.front();
            expected.emplace_back(item.first+"Voice",voice->name);expected.emplace_back(item.first+"Locale",voice->locale);
        }
        for(const auto &value:expected)update+="<Setting name=\""+value.first+"\">"+native_settings::escape(value.second)+"</Setting>";
        update+="</BrailleReaderProfile>";
        auto reply=native_request("com.humanware.service.baker","/settings","hwcommon.settings.setSetting",update);
        auto start=reply.find_first_not_of(" \t\r\n"),end=reply.find_last_not_of(" \t\r\n");
        reply=start==std::string::npos?"":reply.substr(start,end-start+1);
        if(reply!="boolean true"&&reply!="true")throw std::runtime_error("Native voice restoration rejected");
        for(const auto &value:expected)if(native_setting(value.first)!=value.second)throw std::runtime_error("Native voice restoration did not persist");
        return 0;
    }catch(const std::exception &error){std::fprintf(stderr,"speech: %s\n",error.what());return 1;}
}
