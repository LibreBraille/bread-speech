#pragma once
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>
namespace engine_options {
struct Row {
    std::string key,type,title,fallback,current;
    long long low{},high{},step{1};std::size_t maxlen{4096};
    std::vector<std::pair<std::string,std::string>> choices;
    void *prompt{};
};
inline bool printable(const std::string &text,std::size_t limit,bool empty=true) {
    if(text.size()>limit||(!empty&&text.empty()))return false;
    for(std::size_t i=0;i<text.size();) {
        auto a=static_cast<unsigned char>(text[i++]);unsigned more=0;std::uint32_t v=a;
        if(a<0x80){}else if(a>=0xc2&&a<=0xdf){more=1;v=a&31;}else if(a>=0xe0&&a<=0xef){more=2;v=a&15;}else if(a>=0xf0&&a<=0xf4){more=3;v=a&7;}else return false;
        auto n=more;if(i+more>text.size())return false;
        while(more--){auto b=static_cast<unsigned char>(text[i++]);if((b&0xc0)!=0x80)return false;v=(v<<6)|(b&63);}
        if((n==1&&v<0x80)||(n==2&&v<0x800)||(n==3&&v<0x10000)||v>0x10ffff||(v>=0xd800&&v<=0xdfff)||v<32||(v>=127&&v<=159))return false;
    }return true;
}
inline bool id(const std::string &s) {if(s.empty()||s.size()>63)return false;for(unsigned char c:s)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c=='+'))return false;return true;}
inline bool integer(const std::string &s,long long &value) {
    if(s.empty()||s.size()>20||s=="-")return false;
    const bool negative=s[0]=='-';
    const auto limit=static_cast<unsigned long long>(LLONG_MAX)+(negative?1ULL:0ULL);
    unsigned long long number=0;
    for(std::size_t i=negative?1:0;i<s.size();++i) {
        if(s[i]<'0'||s[i]>'9')return false;
        unsigned digit=static_cast<unsigned>(s[i]-'0');
        if(number>(limit-digit)/10)return false;
        number=number*10+digit;
    }
    if(negative&&number==static_cast<unsigned long long>(LLONG_MAX)+1ULL)value=LLONG_MIN;
    else value=negative?-static_cast<long long>(number):static_cast<long long>(number);
    return true;
}
inline std::vector<std::string> fields(const std::string &s) {
    std::vector<std::string> v;std::size_t start=0;
    for(;;){auto end=s.find('\t',start);v.push_back(s.substr(start,end==std::string::npos?end:end-start));if(end==std::string::npos)return v;start=end+1;}
}
inline int find(const std::vector<Row> &rows,const std::string &key) {for(std::size_t i=0;i<rows.size();++i)if(rows[i].key==key)return static_cast<int>(i);return -1;}
inline bool valid(const Row &r,const std::string &v) {
    if(!printable(v,4096))return false;
    if(r.type=="bool")return v=="0"||v=="1";
    if(r.type=="int"){if(v.empty())return r.fallback.empty();long long n;if(!integer(v,n)||n<r.low||n>r.high)return false;return (static_cast<std::uint64_t>(n)-static_cast<std::uint64_t>(r.low))%static_cast<std::uint64_t>(r.step)==0;}
    if(r.type=="choice"){for(auto &p:r.choices)if(p.first==v)return true;return false;}
    return v.size()<=r.maxlen;
}
inline bool schema(const std::string &text,std::vector<Row> &result) {
    result.clear();if(text.size()>65536||text.rfind("settings\t1\n",0)!=0)return false;
    std::vector<Row> rows;std::size_t off=11,total=0;
    while(off<text.size()) {
        auto end=text.find('\n',off);if(end==std::string::npos)return false;
        auto f=fields(text.substr(off,end-off));off=end+1;
        if(f.size()==9&&f[0]=="setting") {
            if(rows.size()>=64||!id(f[1])||find(rows,f[1])>=0||!printable(f[3],255,false)||!printable(f[4],4096))return false;
            Row r;r.key=f[1];r.type=f[2];r.title=f[3];r.fallback=f[4];
            if(r.type=="int") {
                if(!integer(f[5],r.low)||!integer(f[6],r.high)||!integer(f[7],r.step)||r.low>r.high||r.step<=0||!f[8].empty())return false;
            }else if(r.type=="text"||r.type=="file") {
                long long max;if(!f[5].empty()||!f[6].empty()||!f[7].empty()||!integer(f[8],max)||max<1||max>4096)return false;r.maxlen=static_cast<std::size_t>(max);
            }else if(r.type=="bool"||r.type=="choice") {
                if(!f[5].empty()||!f[6].empty()||!f[7].empty()||!f[8].empty())return false;
            }else return false;
            rows.push_back(std::move(r));
        }else if(f.size()==4&&f[0]=="choice") {
            auto n=find(rows,f[1]);if(n<0||rows[n].type!="choice"||++total>512||!printable(f[2],4096)||!printable(f[3],255,false))return false;
            for(auto &p:rows[n].choices)if(p.first==f[2])return false;
            rows[n].choices.emplace_back(f[2],f[3]);
        }else return false;
    }
    for(auto &r:rows)if((r.type=="choice"&&r.choices.empty())||!valid(r,r.fallback))return false;
    result=std::move(rows);return true;
}
inline bool values(const std::string &text,std::vector<Row> &rows) {
    if(text.size()>65536||text.rfind("values\t1\n",0)!=0)return false;
    std::vector<bool> seen(rows.size());auto copy=rows;std::size_t off=9;
    while(off<text.size()) {
        auto end=text.find('\n',off);if(end==std::string::npos)return false;
        auto f=fields(text.substr(off,end-off));off=end+1;
        if(f.size()!=3||f[0]!="value")return false;
        int n=find(copy,f[1]);if(n<0||seen[n]||!valid(copy[n],f[2]))return false;
        seen[n]=true;copy[n].current=f[2];
    }
    for(bool value:seen)if(!value)return false;
    rows=std::move(copy);return true;
}
inline bool small_integer(const Row &r) {return r.type=="int"&&(static_cast<std::uint64_t>(r.high)-static_cast<std::uint64_t>(r.low))/static_cast<std::uint64_t>(r.step)<200;}
}
