#pragma once
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "catalog.h"
// Exact Braille Reader 2.6.0 build5120 native service boundary.
// Included after the adapter's typed symbol lookup.
namespace native_settings {
struct Node {
    std::string name,text;
    std::map<std::string,std::string> attributes;
    std::vector<Node> children;
};
class Xml {
    const std::string &input;std::size_t offset{},nodes{};
    [[noreturn]] static void bad(){throw std::runtime_error("Invalid native speech XML");}
    bool at(const char *s) const {return input.compare(offset,std::strlen(s),s)==0;}
    void space(){while(offset<input.size()&&(input[offset]==' '||input[offset]=='\t'||input[offset]=='\r'||input[offset]=='\n'))++offset;}
    std::string name() {
        const auto start=offset;
        while(offset<input.size()) {
            const auto c=static_cast<unsigned char>(input[offset]);
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c==':'||c=='-'||c=='.'))break;
            ++offset;
        }
        if(offset==start)bad();
        return input.substr(start,offset-start);
    }
    std::string value(char until) {
        std::string out;
        while(offset<input.size()&&input[offset]!=until) {
            auto c=static_cast<unsigned char>(input[offset++]);
            if(c=='&') {
                auto end=input.find(';',offset);if(end==std::string::npos||end-offset>12)bad();
                auto entity=input.substr(offset,end-offset);offset=end+1;
                if(entity=="amp")out+='&';else if(entity=="lt")out+='<';else if(entity=="gt")out+='>';
                else if(entity=="quot")out+='"';else if(entity=="apos")out+='\'';
                else if(entity.size()>1&&entity[0]=='#') {
                    unsigned number=0;std::size_t i=1;unsigned base=10;
                    if(entity[i]=='x'){base=16;++i;}
                    if(i==entity.size())bad();
                    for(;i<entity.size();++i){unsigned digit=entity[i]>='0'&&entity[i]<='9'?entity[i]-'0':entity[i]>='a'&&entity[i]<='f'?entity[i]-'a'+10:entity[i]>='A'&&entity[i]<='F'?entity[i]-'A'+10:99;if(digit>=base||number>0x10ffff/base)bad();number=number*base+digit;}
                    if(number<32||number>0x10ffff||(number>=0xd800&&number<=0xdfff))bad();
                    if(number<0x80)out+=static_cast<char>(number);
                    else {if(number>=0x10000){out+=static_cast<char>(0xf0|(number>>18));out+=static_cast<char>(0x80|((number>>12)&63));}
                        else if(number>=0x800)out+=static_cast<char>(0xe0|(number>>12));
                        if(number<0x800)out+=static_cast<char>(0xc0|(number>>6));else out+=static_cast<char>(0x80|((number>>6)&63));out+=static_cast<char>(0x80|(number&63));}
                }else bad();
            }else {if(c==0||c=='<'||(c<32&&c!='\t'&&c!='\r'&&c!='\n'))bad();out+=static_cast<char>(c);}
        }
        if(offset>=input.size())bad();
        return out;
    }
    Node node(unsigned depth) {
        if(depth>8||++nodes>2048||!at("<"))bad();
        ++offset;Node result;result.name=name();space();
        while(!at(">")&&!at("/>")) {
            if(result.attributes.size()>=16)bad();
            auto key=name();space();if(!at("="))bad();++offset;space();
            if(offset>=input.size()||(input[offset]!='\''&&input[offset]!='"'))bad();
            char quote=input[offset++];auto text=value(quote);++offset;
            if(!result.attributes.emplace(key,std::move(text)).second)bad();
            space();
        }
        if(at("/>")){offset+=2;return result;}++offset;
        for(;;) {
            if(at("</")){offset+=2;if(name()!=result.name)bad();space();if(!at(">"))bad();++offset;return result;}
            if(at("<")){result.children.push_back(node(depth+1));continue;}
            result.text+=value('<');
        }
    }
public:
    explicit Xml(const std::string &text):input(text){}
    Node parse() {
        if(input.empty()||input.size()>65536)bad();
        space();
        if(at("<?xml ")){auto end=input.find("?>",offset);if(end==std::string::npos)bad();offset=end+2;space();}
        auto root=node(0);space();if(offset!=input.size())bad();return root;
    }
};
inline bool plain(const std::string &s){if(s.empty()||s.size()>1024)return false;for(unsigned char c:s)if(c<32||c==127)return false;return true;}
inline std::string escape(const std::string &s) {
    std::string out;
    for(char c:s){switch(c){case '&':out+="&amp;";break;case '<':out+="&lt;";break;case '>':out+="&gt;";break;case '"':out+="&quot;";break;case '\'':out+="&apos;";break;default:out+=c;}}
    return out;
}
inline std::string setting(const std::string &xml,const std::string &key) {
    auto root=Xml(xml).parse();if(root.name!="BrailleReaderProfile"||root.children.size()!=1)throw std::runtime_error("Invalid native setting reply");
    const auto &row=root.children[0];
    auto name=row.attributes.find("name");
    if(row.name!="Setting"||name==row.attributes.end()||name->second!=key||!row.children.empty())throw std::runtime_error("Wrong native setting reply");
    return row.text;
}
struct Voice {std::string id,name,locale;};
class ProviderCatalog {
    std::vector<BreadVoice> entries;
public:
    ProviderCatalog():entries(BREAD_MAX_VOICES) {
        const char *path=std::getenv("BREAD_SPEECH_CATALOG");if(!path||!*path)path="/run/nls-speech/catalog";
        std::size_t count=0;
        if(auto file=std::fopen(path,"r")){if(bread_catalog(file,entries.data(),&count))count=0;std::fclose(file);}
        entries.resize(count);
    }
    const BreadVoice *find(const Voice &voice) const {
        for(const auto &item:entries)if(voice.name==item.name&&voice.locale==item.locale)return &item;
        return nullptr;
    }
    std::string engine(const Voice &voice) const {auto item=find(voice);return item?item->engine:"native:acapela";}
};
inline std::string voice_id(const std::string &name,const std::string &locale){return "native:"+std::to_string(name.size())+":"+name+locale;}
inline void collect(const Node &node,std::vector<Voice> &voices) {
    if(node.name=="voiceInfo") {
        auto n=node.attributes.find("name"),l=node.attributes.find("isoCode");
        if(n==node.attributes.end()||l==node.attributes.end()||!plain(n->second)||!plain(l->second)||voices.size()>=512)throw std::runtime_error("Invalid native voice");
        Voice v{voice_id(n->second,l->second),n->second,l->second};
        for(const auto &old:voices)if(old.id==v.id)throw std::runtime_error("Duplicate native voice");
        voices.push_back(std::move(v));
    }
    for(const auto &child:node.children)collect(child,voices);
}
} // namespace native_settings
