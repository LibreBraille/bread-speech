static void run_engine_scenario(void *speech,const std::string &mode) {
    activate(find(speech,"Synthesizer settings"));
    require(current!=speech,"engine page did not open");void *options=current;
    if(mode=="engine_full") {
        require(pages.at(options).items.size()==std::strtoul(std::getenv("UI_ENGINE_COUNT"),nullptr,10)+1,"full engine schema truncated");
        activate(find(options,"Back"));return;
    }
    if(mode=="engine_absent") {
        require(pages.at(options).items.size()==1,"invalid schema created controls");
        activate(find(options,"Back"));return;
    }
    if(mode=="engine_native") {
        // Native Acapela has no package schema; selecting an external voice
        // must use that engine's identity rather than NLS preferences.
        activate(find(options,"Back"));change_string(speech,"Synthesizer","first");
        activate(find(speech,"Synthesizer settings"));options=current;
    }
    require(pages.at(options).items.size()==7,"engine option rows missing");
    if(mode=="engine_bulk_refresh") {
        change_string(options,"Mode","clear");
        require(selected(options,"Pitch")=="2","preset left sibling choice stale");
        require(items.at(find(options,"Exact frequency")).label=="Exact frequency: 54321","preset left sibling editor stale");
        require(errors==0,"preset change raised error");
    }else if(mode=="engine_clear") {
        for(const char *title:{"Name","Dictionary"}) {
            activate(find(options,title));void *editor=current;edit_set(find(editor,title),"",false);activate(find(editor,"Save"));require(current==options,"empty editor value rejected");
            require(items.at(find(options,title)).label==std::string(title)+": Not set","cleared value displayed as fallback");
        }
        require(errors==0,"clearing defaults raised error");
    }else if(mode=="engine_empty_choice") {
        auto &row=items.at(find(options,"Mode"));require(row.values.size()==2&&row.value_labels.front()=="Engine default","explicit empty choice duplicated or relabeled");
        change_string(options,"Mode",u8"voice value \u2603");require(selected(options,"Mode")==u8"voice value \u2603","Unicode choice value lost");
        change_string(options,"Mode","");require(selected(options,"Mode").empty()&&errors==0,"explicit empty choice rejected");
    }else if(mode=="engine_failure") {
        change_string(options,"Mode","clear");require(selected(options,"Mode")=="normal"&&errors==1,"failed option not restored");
    }else if(mode=="engine_editor_failure") {
        activate(find(options,"Exact frequency"));void *editor=current;
        edit_set(find(editor,"Exact frequency"),"999999999999999999999999",false);activate(find(editor,"Save"));require(current==editor&&errors==1,"invalid numeric edit accepted");
        edit_set(find(editor,"Exact frequency"),"54321",false);activate(find(editor,"Save"));require(current==editor&&errors==2,"failed numeric save closed editor");
        activate(find(editor,"Cancel"));
    }else if(mode=="engine_switch") {
        auto stale=items.at(find(options,"Boost")).changed;
        change(options,"Boost",1);activate(find(options,"Back"));
        change_string(speech,"Synthesizer","second");activate(find(speech,"Synthesizer settings"));options=current;
        stale(true);
        require(!items.at(find(options,"Boost")).active,"engine values leaked across synthesizers or stale callback committed");
        change_string(options,"Mode","clear");
    }else {
        require(items.at(find(options,"Pitch")).value_labels.front()=="Default","nullable integer lost Default");
        change(options,"Boost",1);change_string(options,"Mode","clear");change_string(options,"Pitch","2");change_string(options,"Pitch","");
        activate(find(options,"Exact frequency"));void *editor=current;
        edit_set(find(editor,"Exact frequency"),"54321",false);activate(find(editor,"Save"));require(current==options,"Save did not return");
        activate(find(options,"Name"));editor=current;edit_set(find(editor,"Name"),"discarded",false);activate(find(editor,"Cancel"));require(current==options,"Cancel did not return");
        activate(find(options,"Name"));editor=current;edit_set(find(editor,"Name"),"Custom voice",false);
        auto table=*static_cast<void***>(editor);reinterpret_cast<void(*)(void*,void*,std::wstring)>(table[0])(editor,find(editor,"Name"),L"Custom voice");require(current==options,"Enter did not save");
        activate(find(options,"Dictionary"));editor=current;edit_set(find(editor,"Dictionary"),"/mnt/user/My dictionary.txt",false);activate(find(editor,"Save"));
    }
    activate(find(options,"Back"));require(current==speech,"option Back did not return");
}
