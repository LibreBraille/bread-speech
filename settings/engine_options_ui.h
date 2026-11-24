bool engine_dispatch(void *action) noexcept;
void open_engine(const std::shared_ptr<Context> &c);
bool option_command(const char *verb,const std::string &engine,const char *key,const char *value,std::string &out) {
    const char *args[]={NLS_SETTINGS_PROVIDERS,verb,engine.c_str(),key,value,nullptr};
    return run_command(args,65536,out);
}
Shared engine_container(const std::shared_ptr<Context> &c,void *parent,const std::string &title,const std::string &back="Back") {
    bool modern=c->profile==Profile::nls31;void *p=::operator new(modern?248:240);
    try {
        if(modern){auto t=hwlabel(title),b=hwlabel(back);native<Ctor31>(ctor31_1)(p,t.get(),c->app,parent,b.get());}
        else native<Ctor>(ctor1)(p,title,c->app,parent,label(back));
    }catch(...){::operator delete(p);throw;}
    return Shared(p,[](void *v){native<void(*)(void*)>("_ZN9ContainerD0Ev")(v);});
}
void *engine_action(const std::shared_ptr<Context> &c,void *page,const std::string &text,std::function<void()> callback) {
    bool modern=c->profile==Profile::nls31;static std::array<void*,29> table;
    std::memcpy(table.data(),native<void**>("_ZTV11BasicAction"),(modern?29:28)*sizeof(void*));
    table[3]=lookup("_ZN6PromptD1Ev");table[4]=lookup("_ZN6PromptD0Ev");table[modern?27:26]=reinterpret_cast<void*>(engine_dispatch);
    if(!table[3]||!table[4])throw std::runtime_error("Missing native action interface");
    void *p=::operator new(modern?120:112);
    try {
        if(modern){auto title=hwlabel(text);native<void*(*)(void*,const void*,void*)>("_ZN11BasicActionC1ERK7HWLabelP9Container")(p,title.get(),page);}
        else native<void*(*)(void*,Shared,void*)>("_ZN11BasicActionC1ESt10shared_ptrI5LabelEP9Container")(p,label(text),page);
    }catch(...){::operator delete(p);throw;}
    *static_cast<void***>(p)=table.data()+2;
    native<void*(*)(void*,void*)>(raw_add)(page,p);
    if(callback)c->engine.actions.emplace(p,std::move(callback));
    return p;
}
void engine_current(const std::shared_ptr<Context> &c,void *page) {native<void(*)(void*,void*,bool,bool)>("_ZN7BaseApp19setCurrentContainerEP9Containerbb")(c->app,page,true,true);}
bool engine_valid(const std::shared_ptr<Context> &c,unsigned generation,const std::string &engine) {
    return c&&context()==c&&c->engine.generation==generation&&c->engine.engine==engine&&c->providers[0].current==engine;
}
std::string engine_title(const engine_options::Row &r) {return r.title+": "+(r.current.empty()?(r.type=="int"?"Default":"Not set"):r.current);}
void engine_synchronize(const std::shared_ptr<Context> &c,engine_options::Row &r) {
    if(!r.prompt)return;
    if(r.type=="bool"&&!r.fallback.empty())native<void(*)(void*,bool)>("_ZN17ToggleValuePrompt21setFirstElementActiveEb")(r.prompt,r.current=="1");
    else if(r.type=="choice"||r.type=="bool"||engine_options::small_integer(r)) {
        int index=-1;for(std::size_t i=0;i<r.choices.size();++i)if(r.choices[i].first==r.current)index=static_cast<int>(i);
        if(index>=0)native<void(*)(void*,int)>("_ZN19MultipleValuePrompt12setSelectionEi")(r.prompt,index);
    }else {
        auto title=engine_title(r);
        if(c->profile==Profile::nls31){auto text=hwlabel(title);native<bool(*)(void*,void*,bool)>("_ZN6Prompt8setLabelE7HWLabelb")(r.prompt,text.get(),false);}
        else native<bool(*)(void*,Shared,bool)>("_ZN6Prompt8setLabelESt10shared_ptrI5LabelEb")(r.prompt,label(title),false);
    }
}
bool save_option(const std::shared_ptr<Context> &c,unsigned generation,const std::string &engine,std::size_t index,const std::string &value) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if(!engine_valid(c,generation,engine)||index>=c->engine.rows.size())return false;
    auto &r=c->engine.rows[index];std::string out;bool saved=false;
    if(engine_options::valid(r,value))saved=option_command("option-set",engine,r.key.c_str(),value.c_str(),out);
    auto actual=c->engine.rows;
    bool read=option_command("option-values",engine,nullptr,nullptr,out)&&engine_options::values(out,actual);
    if(read)for(std::size_t i=0;i<actual.size();++i)c->engine.rows[i].current=actual[i].current;
    // Update selections and captions without replacing the active choice list.
    for(auto &row:c->engine.rows)engine_synchronize(c,row);
    if(!saved||!read){error(c);return false;}return true;
}
void option_changed(std::weak_ptr<Context> weak,unsigned generation,const std::string &engine,std::size_t index,const char *value) noexcept {
    auto c=weak.lock();if(!c)return;
    try{save_option(c,generation,engine,index,value);}
    catch(...) {
        std::lock_guard<std::recursive_mutex> lock(mutex());
        if(!engine_valid(c,generation,engine)||index>=c->engine.rows.size())return;
        try{engine_synchronize(c,c->engine.rows[index]);}catch(...){}
        error(c);
    }
}
void editor_save(const std::shared_ptr<Context> &c) {
    auto &e=c->engine;const auto generation=e.generation;const auto engine=e.engine;
    auto value=native<std::string(*)(void*)>("_ZN10EditPrompt8getValueB5cxx11Ev")(e.edit_prompt);
    if(save_option(c,generation,engine,e.edit_index,value))engine_current(c,e.page.get());
}
void editor_validate(void *page,void *prompt,std::wstring) noexcept {
    std::lock_guard<std::recursive_mutex> lock(mutex());auto c=context();
    if(!c||c->engine.editor.get()!=page||c->engine.edit_prompt!=prompt)return;
    try{editor_save(c);}catch(...){error(c);}
}
void open_editor(const std::shared_ptr<Context> &c,unsigned generation,const std::string &engine,std::size_t index) {
    if(!engine_valid(c,generation,engine))return;
    auto &e=c->engine;auto &r=e.rows.at(index);
    for(auto p:e.editor_actions)e.actions.erase(p);
    e.editor_actions.clear();e.editor.reset();e.edit_prompt=nullptr;
    auto page=engine_container(c,e.page.get(),r.title,"Cancel");bool modern=c->profile==Profile::nls31;
    // EditPrompt D0 passes 280 on both classic toolkits and 288 on 3.1.
    void *p=::operator new(modern?288:280);
    // Keep input unmasked, validate through the broker, and retain text on focus.
    try {
        if(modern){auto title=hwlabel(r.title);native<void*(*)(void*,void*,std::string,void*,bool,bool,bool)>("_ZN10EditPromptC1E7HWLabelNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP9Containerbbb")(p,title.get(),r.current,page.get(),false,false,false);}
        else native<void*(*)(void*,Shared,std::string,void*,bool,bool,bool)>("_ZN10EditPromptC1ESt10shared_ptrI5LabelENSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEEP9Containerbbb")(p,label(r.title),r.current,page.get(),false,false,false);
    }catch(...){::operator delete(p);throw;}
    native<void*(*)(void*,void*)>(raw_add)(page.get(),p);
    native<void(*)(void*,bool)>("_ZN10EditPrompt15setReadOnlyModeEb")(p,false);
    native<void(*)(void*,bool)>("_ZN10EditPrompt18setUseBrailleTableEb")(p,false);
    native<void(*)(void*,bool)>("_ZN10EditPrompt11setSpellingEb")(p,false);
    auto weak=std::weak_ptr<Context>(c);
    auto save=engine_action(c,page.get(),"Save",[weak,generation,engine]{auto v=weak.lock();if(engine_valid(v,generation,engine))editor_save(v);});
    e.editor_actions.push_back(save);
    auto table=*static_cast<void***>(page.get());std::copy(table-2,table+42,e.editor_table.begin());e.editor_table[2]=reinterpret_cast<void*>(editor_validate);
    *static_cast<void***>(page.get())=e.editor_table.data()+2;
    e.editor=std::move(page);e.edit_prompt=p;e.edit_index=index;
    engine_current(c,e.editor.get());
}
void open_engine(const std::shared_ptr<Context> &c) {
    auto &e=c->engine;++e.generation;e.actions.clear();e.editor_actions.clear();e.editor.reset();e.page.reset();e.rows.clear();e.engine=c->providers[0].current;
    const auto engine=e.engine;const auto generation=e.generation;std::string out;
    std::vector<engine_options::Row> rows;
    if(engine_options::id(engine)&&option_command("schema",engine,nullptr,nullptr,out)&&engine_options::schema(out,rows)) {
        if(!option_command("option-values",engine,nullptr,nullptr,out)||!engine_options::values(out,rows))rows.clear();
    }
    e.rows=std::move(rows);e.page=engine_container(c,c->submenu.get(),"Synthesizer settings");
    bool modern=c->profile==Profile::nls31;auto weak=std::weak_ptr<Context>(c);
    for(std::size_t i=0;i<e.rows.size();++i) {
        auto &r=e.rows[i];void *p=nullptr;
        if(r.type=="bool"&&!r.fallback.empty()) {
            std::function<void(bool)> changed=[weak,generation,engine,i](bool v){option_changed(weak,generation,engine,i,v?"1":"0");};std::function<bool(bool)> blocked;
            p=::operator new(modern?208:192);
            try {
                if(modern){auto title=hwlabel(r.title),on=hwlabel("On"),off=hwlabel("Off"),suffix=hwlabel("");native<void*(*)(void*,const void*,void*,void*,void*,bool,const std::function<void(bool)>&,const std::function<bool(bool)>&,void*)>(toggle31)(p,title.get(),e.page.get(),on.get(),off.get(),r.current=="1",changed,blocked,suffix.get());}
                else native<void*(*)(void*,Shared,void*,const std::string&,const std::string&,bool,const std::function<void(bool)>&,const std::function<bool(bool)>&,const std::string&)>(toggle_ctor)(p,label(r.title),e.page.get(),"On","Off",r.current=="1",changed,blocked,"");
            }catch(...){::operator delete(p);throw;}
        }else if(r.type=="choice"||r.type=="bool"||engine_options::small_integer(r)) {
            if(r.type!="choice") {
                r.choices.clear();if(r.fallback.empty())r.choices.emplace_back("","Default");
                if(r.type=="bool"){r.choices.emplace_back("0","Off");r.choices.emplace_back("1","On");}
                else for(long long value=r.low;;) {
                    auto text=std::to_string(value);r.choices.emplace_back(text,text);
                    if(static_cast<std::uint64_t>(r.high)-static_cast<std::uint64_t>(value)<static_cast<std::uint64_t>(r.step))break;
                    value+=r.step;
                }
            }
            std::function<void(std::any)> changed=[weak,generation,engine,i](std::any value){if(auto text=std::any_cast<std::string>(&value))option_changed(weak,generation,engine,i,text->c_str());};
            p=::operator new(modern?224:192);try{construct_choice(p,r.title,e.page.get(),std::move(changed));}catch(...){::operator delete(p);throw;}
        }else {
            p=engine_action(c,e.page.get(),engine_title(r),[weak,generation,engine,i]{auto c=weak.lock();if(engine_valid(c,generation,engine))open_editor(c,generation,engine,i);});r.prompt=p;continue;
        }
        native<void*(*)(void*,void*)>(raw_add)(e.page.get(),p);r.prompt=p;
        if(r.type!="bool"||r.fallback.empty())for(auto &v:r.choices)add_value(p,v.second,std::any(v.first));
        engine_synchronize(c,r);
    }
    engine_current(c,e.page.get());
}
bool engine_dispatch(void *action) noexcept {
    std::lock_guard<std::recursive_mutex> lock(mutex());auto c=context();if(!c)return false;
    try {
        if(action==c->engine.entry){open_engine(c);return true;}
        auto found=c->engine.actions.find(action);if(found==c->engine.actions.end())return false;
        auto callback=found->second;callback();return true;
    }catch(...){error(c);return true;}
}
