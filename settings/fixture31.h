// Host fixture for the inspected HWLabel calling convention. By-value native
// HWLabel arguments are passed by invisible reference by the firmware compiler.
#include <tuple>
#include <cstdint>
using Segments31=std::vector<std::tuple<std::string,int,unsigned>>;
static void *hw_table31[2];
static unsigned hw_live31;
static Segments31 &segments31(void *p) {return *reinterpret_cast<Segments31*>(static_cast<void**>(p)+1);}
static std::uint32_t &tail31(void *p) {return *reinterpret_cast<std::uint32_t*>(static_cast<char*>(p)+sizeof(void*)+sizeof(Segments31));}
static std::string text31(const void *p) {require(tail31(const_cast<void*>(p))==0,"HWLabel trailing field");auto &v=segments31(const_cast<void*>(p));return v.empty()?"":std::get<0>(v.front());}
static void hw_destroy31(void *p) {segments31(p).~Segments31();--hw_live31;}
extern "C" void *hw_ctor31(void*,const Segments31&) asm("_ZN7HWLabelC1ERKSt6vectorIN5sdbus6StructIJNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEijEEESaIS9_EE");
extern "C" void *hw_ctor31(void *p,const Segments31 &v) {
    hw_table31[0]=reinterpret_cast<void*>(hw_destroy31);*static_cast<void***>(p)=hw_table31;
    new(static_cast<void**>(p)+1) Segments31(v);++hw_live31;return p;
}
extern "C" std::string hw_text31(const void*) asm("_ZNK7HWLabel12getTTSStringB5cxx11Ev");
extern "C" std::string hw_text31(const void *p) {return text31(p);}
struct FixtureLabel31 {void *storage[6]{};explicit FixtureLabel31(const std::string &s){hw_ctor31(storage,Segments31{{s,0,0u}});}~FixtureLabel31(){hw_destroy31(storage);}};
#define CTOR31 "_ZN9ContainerC1ERK7HWLabelP7BaseAppPS_S0_"
extern "C" void *page_ctor31(void*,const void*,void*,void*,void*) asm(CTOR31);
static void *page_common31(void *p,const void *title,void *app,void *parent,void *close) {
    *static_cast<void***>(p)=page_table+2;
    pages[p]=Page{text31(title),app,parent,{}};
    if(parent&&!text31(close).empty())pages[p].items.push_back(share_prompt(make_item(text31(close),p,"back")));
    return p;
}
extern "C" void *page_ctor31(void *p,const void *title,void *app,void *parent,void *close) {return page_common31(p,title,app,parent,close);}
extern "C" void *page_ctor31_2(void*,const void*,void*,void*,void*) asm("_ZN9ContainerC2ERK7HWLabelP7BaseAppPS_S0_");
extern "C" void *page_ctor31_2(void *p,const void *title,void *app,void *parent,void *close) {return page_common31(p,title,app,parent,close);}
static void *page_ctor(void *p,const std::string &name,void *app,void *parent,Shared) {
    FixtureLabel31 title(name),close("");return (std::getenv("UI_CTOR2")?page_ctor31_2:page_ctor31)(p,title.storage,app,parent,close.storage);
}
extern "C" void *action_ctor31(void*,const void*,void*) asm("_ZN11BasicActionC1ERK7HWLabelP9Container");
extern "C" void *action_ctor31(void *p,const void *label,void *parent) {
    *static_cast<void***>(p)=action_table+2;auto &v=items[p];v.label=text31(label);v.parent=parent;v.type="action";return p;
}
extern "C" void show_error31(void*,const void*,int,int) asm("_ZN7BaseApp9showErrorERK7HWLabel12FeedbackType14MessageRefresh");
extern "C" void show_error31(void*,const void *p,int,int) {require(!text31(p).empty(),"empty HWLabel error");++errors;}
extern "C" void *toggle_ctor31(void*,const void*,void*,void*,void*,bool,const std::function<void(bool)>&,const std::function<bool(bool)>&,void*)
asm("_ZN17ToggleValuePromptC1ERK7HWLabelP9ContainerS0_S0_bRKSt8functionIFvbEERKS5_IFbbEES0_");
extern "C" void *toggle_ctor31(void *p,const void *label,void *parent,void *on,void *off,bool active,const std::function<void(bool)> &changed,const std::function<bool(bool)> &blocked,void *suffix) {
    require(text31(on)=="On"&&text31(off)=="Off"&&text31(suffix).empty(),"HWLabel toggle captions");
    *static_cast<void***>(p)=widget_table+2;auto &v=items[p];v.label=text31(label);v.parent=parent;v.type="toggle";v.active=active;v.changed=changed;v.blocked=blocked;return p;
}
extern "C" void *choice_ctor31(void*,void*,void*,std::function<void(std::any)>) asm("_ZN19MultipleValuePromptC1E7HWLabelP9ContainerSt8functionIFvSt3anyEE");
extern "C" void *choice_ctor31(void *p,void *label,void *parent,std::function<void(std::any)> changed) {
    *static_cast<void***>(p)=widget_table+2;auto &v=items[p];v.label=text31(label);v.parent=parent;v.type="choice";v.selected=std::move(changed);return p;
}
extern "C" void choice_value31(void*,const void*,const std::any&) asm("_ZN19MultipleValuePrompt8addValueERK7HWLabelRKSt3any");
extern "C" void choice_value31(void *p,const void *label,const std::any &value) {items.at(p).values.push_back(value);items.at(p).value_labels.push_back(text31(label));}
