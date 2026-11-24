static std::map<void*,std::string> editor_values;
static void *initialize_editor(void *p,const std::string &title,std::string value,void *parent,bool masked,bool flag2,bool flag3) {
    require(!masked&&!flag2&&!flag3,"unexpected editor flags");
    *static_cast<void***>(p)=widget_table+2;auto &v=items[p];v.label=title;v.parent=parent;v.type="edit";editor_values[p]=std::move(value);return p;
}
#ifndef FIXTURE_NLS31
extern "C" void *edit_ctor(void*,Shared,std::string,void*,bool,bool,bool) asm("_ZN10EditPromptC1ESt10shared_ptrI5LabelENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP9Containerbbb");
extern "C" void *edit_ctor(void *p,Shared title,std::string value,void *parent,bool a,bool b,bool c) {return initialize_editor(p,labels.at(title.get()),std::move(value),parent,a,b,c);}
#else
extern "C" void *edit_ctor31(void*,void*,std::string,void*,bool,bool,bool) asm("_ZN10EditPromptC1E7HWLabelNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP9Containerbbb");
extern "C" void *edit_ctor31(void *p,void *title,std::string value,void *parent,bool a,bool b,bool c) {return initialize_editor(p,text31(title),std::move(value),parent,a,b,c);}
#endif
extern "C" std::string edit_get(void*) asm("_ZN10EditPrompt8getValueB5cxx11Ev");
extern "C" std::string edit_get(void *p) {return editor_values.at(p);}
extern "C" void edit_set(void*,const std::string&,bool) asm("_ZN10EditPrompt8setValueERKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEb");
extern "C" void edit_set(void *p,const std::string &value,bool) {editor_values[p]=value;}
extern "C" void edit_literal(void*,bool) asm("_ZN10EditPrompt18setUseBrailleTableEb");
extern "C" void edit_literal(void*,bool value) {require(!value,"translated option editor");}
extern "C" void edit_writable(void*,bool) asm("_ZN10EditPrompt15setReadOnlyModeEb");
extern "C" void edit_writable(void*,bool value) {require(!value,"read-only option editor");}
extern "C" void edit_spelling(void*,bool) asm("_ZN10EditPrompt11setSpellingEb");
extern "C" void edit_spelling(void*,bool value) {require(!value,"spelled option editor");}

#ifndef FIXTURE_NLS31
extern "C" bool option_set_label(void*,Shared,bool) asm("_ZN6Prompt8setLabelESt10shared_ptrI5LabelEb");
extern "C" bool option_set_label(void *p,Shared text,bool){items.at(p).label=labels.at(text.get());return true;}
#else
extern "C" bool option_set_label31(void*,void*,bool) asm("_ZN6Prompt8setLabelE7HWLabelb");
extern "C" bool option_set_label31(void *p,void *text,bool){items.at(p).label=text31(text);return true;}
#endif
