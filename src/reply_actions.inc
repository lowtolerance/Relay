bool confirmDiscard(const wchar_t *what) {
    return MessageBoxW(host?host:hwnd, what, L"Offline mail",
                       MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2)==IDYES;
}
bool discardMail() {
    return !desk.post.pending() || confirmDiscard(L"Discard this tab's unsaved QWK replies? Choose No to return and export them first.");
}
bool saveReplies() {
    auto &box=desk.mail;
    wchar_t path[4096]{};
    auto name=box.packet.id+L".REP";
    if(name.size()>20 || name.find_first_of(L"/\\:*?<>|\"")!=std::wstring::npos)
        return false;
    std::copy(name.begin(),name.end(),path);
    OPENFILENAMEW f{sizeof(f)};
    f.hwndOwner=host?host:hwnd;
    f.lpstrTitle=L"Export replies locally to a new .REP file";
    f.lpstrFilter=L"QWK reply packet (*.REP)\0*.REP\0\0";
    f.lpstrDefExt=L"REP";
    f.lpstrFile=path;
    f.nMaxFile=std::size(path);
    f.Flags=OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT|OFN_NOTESTFILECREATE;
    if(!GetSaveFileNameW(&f))return false;
    std::wstring error;
    if(desk.post.exportPacket(box.packet,path,error))return true;
    alert(error);return false;
}
void replyAction(int id) {
    auto &p=desk.post;
    auto &box=desk.mail;
    if(!box.loaded)return;
    std::wstring error;
    if(p.composing()){
        if(id==41){
            if(!p.accept(box.packet,error))alert(error);
        } else if(id==42) {
            if(!p.dirty || confirmDiscard(L"Discard the changes to this draft?"))p.cancel();
        } else if(id==45||id==46)p.focus(id==45);
    }else if(id==40 && box.current() && !p.mode) {
        if(!p.begin(box,-1,error))alert(error);
    }else if(id==43){
        p.mode=2;
    }else if(p.mode==2){
        if(id==42)p.mode=0;
        else if(id==44 && p.queue.size())saveReplies();
        else if(id==48 && p.queue.size() && confirmDiscard(L"Remove the selected reply from the outbox?")){
            p.queue.erase(p.selected);p.move(0);p.status=L"Reply removed.";
        }else if(id==47||id>=600) {
            if(id>=600){
                auto pos=p.first+id-600;
                if(size_t(pos)>=p.queue.size())return;
                if(pos!=p.selected){p.selected=pos;welcome();return;}
            }
            if(p.queue.size() && !p.begin(box,p.selected,error))alert(error);
        }
    }
    welcome();
}
bool replyKey(WPARAM key,unsigned mod,bool repeat) {
    auto &p=desk.post;
    if(mod==2 && key==VK_F4)return false;
    if(p.composing()){
        if((mod==4&&key=='S') || key==VK_F9) {if(!repeat)replyAction(41);return true;}
        if(key==VK_ESCAPE){if(!repeat)replyAction(42);return true;}
        if(mod&6)return true;
        switch(key){
        case VK_BACK:p.remove(true);break;
        case VK_DELETE:p.remove(false);break;
        case VK_RETURN:if(p.subject)p.focus(false);else p.insert('\n');break;
        case VK_TAB:if(!repeat)p.focus(!p.subject);break;
        case VK_LEFT:if(p.caret)--p.caret;break;
        case VK_RIGHT:if(p.caret<p.field().size())++p.caret;break;
        case VK_HOME:case VK_END:p.navigate(key==VK_HOME?-1:1,true);break;
        case VK_UP:case VK_DOWN:case VK_PRIOR:case VK_NEXT:
            p.navigate(key==VK_UP?-1:key==VK_DOWN?1:key==VK_PRIOR?-p.height:p.height);break;
        default:return key>=VK_F1 && key<=VK_F24;
        }
        welcome();return true;
    }
    if(key==VK_ESCAPE||key=='B'){if(!repeat)replyAction(42);}
    else if(key==VK_RETURN){if(!repeat)replyAction(47);}
    else if(key==VK_DELETE){if(!repeat)replyAction(48);}
    else if(key=='E'){if(!repeat)replyAction(44);}
    else if(key==VK_UP||key==VK_DOWN||key==VK_PRIOR||key==VK_NEXT||key==VK_HOME||key==VK_END){
        p.move(key==VK_UP?-1:key==VK_DOWN?1:key==VK_HOME?-1000:key==VK_END?1000:key==VK_PRIOR?-p.height:p.height);
        welcome();
    }else return false;
    return true;
}
