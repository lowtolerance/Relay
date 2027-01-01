#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#ifdef _WIN32
#include "config.hpp"
#include <commdlg.h>
// config.hpp may follow an application header that has already pulled in
// Winsock 1. Avoid introducing the conflicting winsock2.h declarations.
extern "C" __declspec(dllimport) int WINAPI InetPtonW(int,LPCWSTR,PVOID);
extern "C" __declspec(dllimport) LPCWSTR WINAPI InetNtopW(int,LPCVOID,LPWSTR,size_t);
#else
#include <arpa/inet.h>
#endif

namespace relay::syncterm {
using View=std::wstring_view;
using Path=std::filesystem::path;
struct Entry {
    std::wstring name,host,user;
    bool ssh=true;
    int port=22,profile=3,grid=1;
};
struct Preview {
    std::vector<Entry> entries;
    std::vector<uint8_t> selected;
    size_t duplicates=0,unsupported=0,invalid=0,room=0;
    std::wstring group=L"SyncTERM",error;
    Path backup;
    size_t count() const {return size_t(std::count(selected.begin(),selected.end(),uint8_t(1)));}
};
inline View trim(View v) {
    while(!v.empty()&&(v.front()==L' '||v.front()==L'\t'))v.remove_prefix(1);
    while(!v.empty()&&(v.back()==L' '||v.back()==L'\t'))v.remove_suffix(1);
    return v;
}
inline std::wstring lower(View v) {
    std::wstring s(v);
    for(auto &c:s)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';
    return s;
}
inline bool safe(View v,size_t limit) {
    if(v.size()>limit)return false;
    for(auto c:v)if(c<32||c==L'|'||(c>=127&&c<=159)||c==0x61c||c==0x200e||c==0x200f||
        (c>=0x2028&&c<=0x202e)||(c>=0x2066&&c<=0x2069)||c==0xfeff)return false;
    return true;
}
inline int number(View v) {
    if(v.empty()||v.size()>5)return -1;
    int n=0;
    for(auto c:v) {
        if(c<L'0'||c>L'9')return -1;
        n=10*n+int(c-L'0');
    }
    return n;
}
inline std::wstring canonical(View input) {
    if(input.empty()||input.size()>253||
       input.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-:")!=View::npos)
        return {};
    auto host=lower(input);
    if(host.find(':')!=host.npos) {
        alignas(4) unsigned char network[16]{};
#ifdef _WIN32
        wchar_t normalized[64]{};
        constexpr int ipv6=23; // Windows AF_INET6
        if(InetPtonW(ipv6,host.c_str(),network)!=1 ||
           !InetNtopW(ipv6,network,normalized,64))return {};
        return lower(normalized);
#else
        char normalized[64]{};
        if(inet_pton(AF_INET6,std::string(host.begin(),host.end()).c_str(),network)!=1||
           !inet_ntop(AF_INET6,network,normalized,sizeof normalized))return {};
        return std::wstring(normalized,normalized+std::char_traits<char>::length(normalized));
#endif
    }
    if(host.back()==L'.')host.pop_back();
    if(host.empty()||host.back()==L'.')return {};
    View rest=host;
    bool numeric=host.find_first_not_of(L"0123456789.")==host.npos;
    unsigned parts=0;
    for(;;) {
        auto p=rest.find('.');
        auto label=rest.substr(0,p);
        if(label.empty()||label.size()>63||label.front()==L'-'||label.back()==L'-')return {};
        if(numeric&&(label.size()>3||number(label)>255||(label.size()>1&&label.front()==L'0')))return {};
        ++parts;
        if(p==View::npos)break;
        rest.remove_prefix(p+1);
    }
    if(numeric&&parts!=4)return {};
    return host;
}
struct Seen {
    std::map<std::wstring,std::set<std::wstring>> accounts;
    bool add(const Entry &b) {
        auto &users=accounts[(b.ssh?L"ssh/":L"telnet/")+canonical(b.host)+L"/"+std::to_wstring(b.port)];
        // A username-free bookmark should never shadow an existing account.
        if(!users.empty()&&(b.user.empty()||users.contains(L"")))return false;
        return users.insert(b.user).second;
    }
};
inline std::wstring profile(const Entry &e) {
    constexpr const wchar_t *modes[]={L"TAF",L"UTF-8 truecolor",L"UTF-8 256",L"ANSI CP437",
        L"PETSCII",L"ATASCII",L"RIP",L"VT100",L"VT220",L"VT320",L"PETSCII text",L"CTerm",L"UTF-8"};
    constexpr const wchar_t *sizes[]={L"fit",L"80x25",L"80x50",L"132x43",L"40x25",L"40x24"};
    return std::wstring(modes[e.profile])+L"  "+sizes[e.grid];
}
struct Section {
    View title,addr,port,connection,user,screen,font,term,rip,raw;
    bool broken=false;
    void assign(View key,View value) {
        // Never copy arbitrary options. In particular, password, private key,
        // SSH fingerprint, Wren scripts, comments and local paths are ignored.
        if(key.size()>24)return;
        auto k=lower(key);
        View *field=nullptr;
        if(k==L"address")field=&addr;
        else if(k==L"port")field=&port;
        else if(k==L"connectiontype")field=&connection;
        else if(k==L"username")field=&user;
        else if(k==L"screenmode")field=&screen;
        else if(k==L"font")field=&font;
        else if(k==L"terminaltype")field=&term;
        else if(k==L"rip")field=&rip;
        else if(k==L"bedumb")field=&raw;
        if(!field)return;
        if(value.size()>512||field->data()!=nullptr){broken=true;return;}
        if(value.size()>=2&&value.front()==L'"'&&value.back()==L'"')value=value.substr(1,value.size()-2);
        *field=value;
    }
    void finish(Preview &plan,Seen &seen)const {
        if(!title.data()||lower(title)==L"syncterm-system-cache")return;
        if(broken||title.empty()||!safe(title,64)||addr.empty()){++plan.invalid;return;}
        auto proto=lower(connection),legacy=lower(raw);
        if((!legacy.empty()&&legacy!=L"false"&&legacy!=L"no"&&legacy!=L"0"&&legacy!=L"off")||
           (!proto.empty()&&proto!=L"ssh"&&proto!=L"5"&&proto!=L"telnet"&&proto!=L"3")){
            ++plan.unsupported;return;
        }
        View a=addr;
        auto scheme=a.find(L"://");
        if(scheme!=View::npos) {
            auto type=lower(a.substr(0,scheme));
            if(type!=L"ssh"&&type!=L"telnet"){++plan.unsupported;return;}
            if(!proto.empty()&&((proto==L"ssh"||proto==L"5")!=(type==L"ssh"))){++plan.invalid;return;}
            proto=type;a.remove_prefix(scheme+3);
            if(!a.empty()&&a.back()==L'/')a.remove_suffix(1);
        }
        Entry b;
        b.name=title;
        b.ssh=proto!=L"telnet"&&proto!=L"3";
        if(b.ssh) {
            if(!safe(user,128)||user.find(L':')!=View::npos||trim(user)!=user){++plan.invalid;return;}
            b.user=user;
        }
        View inlinePort;
        if(a.starts_with(L"[")) {
            auto close=a.find(L']');
            if(close==View::npos||a.substr(0,close).find(L':')==View::npos){++plan.invalid;return;}
            if(close+1<a.size()) {
                if(a[close+1]!=L':'){++plan.invalid;return;}
                inlinePort=a.substr(close+2);
            }
            a=a.substr(1,close-1);
        } else if(auto colon=a.find(L':');colon!=View::npos&&colon==a.rfind(L':')) {
            inlinePort=a.substr(colon+1);a=a.substr(0,colon);
        }
        auto host=canonical(a);
        if(host.empty()){++plan.invalid;return;}
        // Keep an explicitly absolute DNS name absolute when dialing.
        b.host=host;
        if(a.ends_with(L".")&&a.find(L':')==View::npos&&host.size()<253)b.host+=L'.';
        b.port=port.empty()?(b.ssh?22:23):number(port);
        if(inlinePort.data()) {
            int p=number(inlinePort);
            if(!port.empty()&&p!=b.port){++plan.invalid;return;}
            b.port=p;
        }
        if(b.port<=0||b.port>65535){++plan.invalid;return;}
        auto mode=lower(screen),face=lower(font),type=lower(term),r=lower(rip);
        bool commodore=mode==L"c64"||mode.starts_with(L"c128")||type==L"petscii"||
            face.starts_with(L"commodore")||mode==L"17"||mode==L"18"||mode==L"19";
        if(mode==L"prestel"||mode==L"bbcmicro7"||mode==L"bbc micro mode 7"||mode.starts_with(L"atarist")||
           mode.starts_with(L"atari st")||(number(mode)>=25&&number(mode)<=29)){
            ++plan.unsupported;return;
        }
        if(commodore) {
            b.profile=face.find(L"lower")!=face.npos?10:4;
            b.grid=mode==L"c128-80col"||mode==L"c128 (80col)"||mode==L"19"?1:4;
        } else if(mode.starts_with(L"atari")||mode==L"20"||mode==L"21"||type==L"atascii"||
                  face.starts_with(L"atari 8")) {
            b.profile=5;b.grid=5;
        } else {
            if(r==L"ripv1"||r==L"1"||r==L"true"||r==L"yes")b.profile=6;
            else if(type==L"vt100")b.profile=7;
            else if(type==L"vt220")b.profile=8;
            else if(type==L"vt320")b.profile=9;
            else if(type==L"cterm"||type==L"syncterm")b.profile=11;
            else if(type==L"xterm-kitty")b.profile=0;
            else if(type==L"xterm-direct")b.profile=1;
            else if(type==L"xterm-256color"||type==L"xterm"||face==L"utf-8")b.profile=2;
            if(mode.starts_with(L"132x")||(number(mode)>=8&&number(mode)<=16))b.grid=3;
            else if(mode==L"80x50"||mode==L"80x43"||mode==L"80x60"||
                    mode==L"5"||mode==L"6"||mode==L"7")b.grid=2;
        }
        if(!seen.add(b)){++plan.duplicates;return;}
        plan.selected.push_back(uint8_t(plan.entries.size()<plan.room));
        plan.entries.push_back(std::move(b));
    }
};
inline Preview parse(View input,Seen seen={},size_t room=1024) {
    Preview plan;
    plan.room=room;
    if(input.empty()||input.size()>16*1024*1024||input.find(L'\0')!=View::npos) {
        plan.error=L"Choose an unencrypted SyncTERM text list of up to 16 MiB.";
        return plan;
    }
    if(input.front()==0xfeff)input.remove_prefix(1);
    Section section;
    size_t count=0;
    while(!input.empty()) {
        auto eol=input.find_first_of(L"\r\n");
        auto line=trim(input.substr(0,eol));
        input.remove_prefix(eol==View::npos?input.size():eol+1);
        if(line.empty()||line.front()==L';'||line.front()==L'#')continue;
        if(line.front()==L'[') {
            section.finish(plan,seen);
            section={};
            if(++count>25000){plan.error=L"Choose a smaller list with at most 25,000 sections.";return plan;}
            if(!line.ends_with(L"]")||line.size()>68){++plan.invalid;continue;}
            section.title=trim(line.substr(1,line.size()-2));
        } else if(section.title.data()) {
            auto sep=line.find_first_of(L"=:");
            if(sep!=View::npos)section.assign(trim(line.substr(0,sep)),trim(line.substr(sep+1)));
        }
    }
    section.finish(plan,seen);
    if(!count)plan.error=L"No SyncTERM sections found. Choose a plain-text syncterm.lst file.";
    return plan;
}

#ifdef _WIN32
struct File {
    HANDLE handle=INVALID_HANDLE_VALUE;
    ~File(){ close(); }
    void close(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(std::exchange(handle,INVALID_HANDLE_VALUE));}
    bool read(const Path &path,std::string &data) {
        handle=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if(handle==INVALID_HANDLE_VALUE||GetFileType(handle)!=FILE_TYPE_DISK||
           !GetFileInformationByHandle(handle,&info)||
           info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)||
           info.nFileSizeHigh||!info.nFileSizeLow||info.nFileSizeLow>16u*1024*1024)return false;
        data.resize(info.nFileSizeLow);
        DWORD got;
        return ReadFile(handle,data.data(),info.nFileSizeLow,&got,nullptr)&&got==info.nFileSizeLow;
    }
};
struct Input {
    std::string raw;
    std::wstring chars;
    ~Input() {
        SecureZeroMemory(raw.data(),raw.size());
        SecureZeroMemory(chars.data(),chars.size()*sizeof(wchar_t));
    }
    bool decode() {
        std::string_view bytes(raw);
        bool be=bytes.starts_with("\xfe\xff");
        if(be||bytes.starts_with("\xff\xfe")){
            if(bytes.size()%2)return false;
            bytes.remove_prefix(2);
            chars.resize(bytes.size()/2);
            for(size_t i=0;i<chars.size();++i)
                chars[i]=wchar_t((uint8_t(bytes[2*i+!be])<<8)|uint8_t(bytes[2*i+be]));
            return !chars.empty()&&WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,chars.data(),int(chars.size()),
                                                        nullptr,0,nullptr,nullptr)>0;
        }
        bool bom=bytes.starts_with("\xef\xbb\xbf");
        if(bom)bytes.remove_prefix(3);
        auto convert=[&](UINT cp,DWORD flags) {
            int n=MultiByteToWideChar(cp,flags,bytes.data(),int(bytes.size()),nullptr,0);
            if(!n)return false;
            chars.resize(n);
            return MultiByteToWideChar(cp,flags,bytes.data(),int(bytes.size()),chars.data(),n)==n;
        };
        return convert(CP_UTF8,MB_ERR_INVALID_CHARS)||(!bom&&convert(437,0));
    }
};
inline Seen existing(const Directory& dir) {
    Seen seen;
    for(auto &b:dir.boards)if(b.protocol()<=1)seen.add({{},b.host,b.ssh?b.user:L"",b.ssh,b.port});
    return seen;
}
inline Preview preview(const Path &path,const Directory &dir) {
    Input input;
    File f;
    if(!f.read(path,input.raw)||!input.decode()) {
        Preview failed;
        failed.error=L"Cannot read this list. Choose a plain-text SyncTERM file up to 16 MiB.";
        return failed;
    }
    return parse(input.chars,existing(dir),Directory::capacity-std::min(dir.boards.size(),Directory::capacity));
}
inline Board board(const Entry &e,const std::wstring &group) {
    Board b;
    b.host=e.host;b.user=e.user;b.port=e.port;b.ssh=e.ssh;
    b.name=e.name;b.profile=e.profile;b.grid=e.grid;b.group=group;
    return b;
}

// Insert only new rows. Preserve unknown sections, comments, key order, line
// endings and the original bytes of every existing board and label.
inline bool appendRows(std::wstring &text,View section,const std::wstring &rows) {
    size_t pos=1,insert=View::npos;
    while(pos<text.size()){
        auto end=text.find_first_of(L"\r\n",pos);
        auto line=trim(View(text).substr(pos,end-pos));
        pos=end==View::npos?text.size():text.find_first_not_of(L"\r\n",end);
        if(pos==View::npos)pos=text.size();
        if(line.starts_with(L"[")&&line.ends_with(L"]")&&lower(trim(line.substr(1,line.size()-2)))==section){
            if(insert!=View::npos)return false;
            insert=pos;
        }
    }
    if(insert==View::npos){
        if(text.size()>1&&!text.ends_with(L"\n"))text+=L"\r\n";
        text+=L"["; text+=section; text+=L"]\r\n"; text+=rows;
    } else {
        text.insert(insert,insert==text.size()&&!text.ends_with(L"\n")?L"\r\n"+rows:rows);
    }
    return true;
}
inline bool commit(Directory &dir,Preview &p) {
    auto fail=[&](const wchar_t *reason){p.error=reason;return false;};
    if(!p.error.empty())return false;
    if(ini().empty()||p.entries.size()!=p.selected.size()||!p.count()||
       p.count()+dir.boards.size()>Directory::capacity||!safe(p.group,32)||trim(p.group)!=p.group)
        return fail(L"Check the group name, selection and available space in the directory.");
    const wchar_t *changed=L"The directory has changed or contains conflicting entries. Reopen it before importing.";
    const wchar_t *storage=L"Could not safely update boards.ini. Check permissions, free space and file format.";
    WritePrivateProfileStringW(nullptr,nullptr,nullptr,ini().c_str());
    auto records=Directory::readTable(L"Boards"),labels=Directory::readTable(L"Labels");
    std::wstring rows,metadata;
    bool defaults=records.empty()&&dir.boards.size()==1&&dir.boards.front().packed()==Board{}.packed();
    if(defaults)rows=L"0="+Board{}.packed()+L"\r\n";
    else{
        if(records.size()!=dir.boards.size())return fail(changed);
        for(size_t i=0;i<dir.boards.size();++i)
            if(records[std::to_wstring(i)]!=dir.boards[i].packed())return fail(changed);
    }
    auto result=dir.boards;
    auto seen=existing(dir);
    for(size_t i=0;i<p.entries.size();++i)if(p.selected[i]){
        auto &e=p.entries[i];
        auto b=board(e,p.group);
        if(p.selected[i]!=1||!b.valid()||!b.metadataOK()||!safe(e.user,128)||!safe(e.name,64)||
           canonical(b.host).empty()||!seen.add(e)||labels.contains(b.infoKey()))return fail(changed);
        auto meta=L"0|"+b.name+L"|"+b.group;
        labels.emplace(b.infoKey(),meta);
        rows+=std::to_wstring(result.size())+L"="+b.packed()+L"\r\n";
        metadata+=b.infoKey()+L"="+meta+L"\r\n";
        result.push_back(std::move(b));
    }
    Input original;
    if(!File{}.read(ini(),original.raw)||!original.raw.starts_with("\xff\xfe")||!original.decode()||
       original.chars.find(L'\0')!=std::wstring::npos){
        if(original.raw!="\xff\xfe")return fail(storage);
    }
    auto text=L"\ufeff"+original.chars;
    if(!appendRows(text,L"boards",rows)||!appendRows(text,L"labels",metadata))return fail(changed);
    if(text.size()>8*1024*1024)return fail(storage);

    auto base=Path(ini()).parent_path()/(L"boards.pre-import-"+std::to_wstring(GetTickCount64())+
                                        L"-"+std::to_wstring(GetCurrentProcessId()));
    Path staged=base.wstring()+L".tmp",backup=base.wstring()+L".bak";
    // Consecutive imports can fall within the same Windows timer tick.
    for(unsigned suffix=1;GetFileAttributesW(backup.c_str())!=INVALID_FILE_ATTRIBUTES;++suffix){
        if(suffix>1024)return fail(storage);
        backup=base.wstring()+L"-"+std::to_wstring(suffix)+L".bak";
    }
    File temp;
    temp.handle=CreateFileW(staged.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(temp.handle==INVALID_HANDLE_VALUE)return fail(storage);
    DWORD written=0,total=DWORD(text.size()*sizeof(wchar_t));
    bool ready=WriteFile(temp.handle,text.data(),total,&written,nullptr)&&written==total&&FlushFileBuffers(temp.handle);
    temp.close();
    struct Cleanup {const Path &path; ~Cleanup(){DeleteFileW(path.c_str());}} clean{staged};
    if(!ready)return fail(storage);
    auto check=Directory::readTable(L"Boards",staged.c_str());
    if(check.size()!=result.size()||Directory::readTable(L"Labels",staged.c_str())!=labels)return fail(storage);
    for(size_t i=0;i<result.size();++i)
        if(check[std::to_wstring(i)]!=result[i].packed())return fail(storage);

    Input now;
    File lock;
    if(!lock.read(ini(),now.raw)||now.raw!=original.raw)return fail(changed);
    if(GetFileAttributesW(backup.c_str())!=INVALID_FILE_ATTRIBUTES)return fail(storage);
    if(!ReplaceFileW(ini().c_str(),staged.c_str(),backup.c_str(),0,nullptr,nullptr)){
        if(GetFileAttributesW(backup.c_str())!=INVALID_FILE_ATTRIBUTES){
            p.backup=backup;
            if(GetFileAttributesW(ini().c_str())==INVALID_FILE_ATTRIBUTES)
                CopyFileW(backup.c_str(),ini().c_str(),TRUE);
            p.error=std::wstring(storage)+L"\nOriginal backup\n"+backup.wstring();
            return false;
        }
        return fail(storage);
    }
    lock.close();
    WritePrivateProfileStringW(nullptr,nullptr,nullptr,ini().c_str());
    p.backup=std::move(backup);
    dir.boards.swap(result);
    return true;
}

struct Dialog {
    Preview &plan;
    std::vector<std::wstring> lines;
    std::vector<size_t> shown;
    void totals(HWND d) {
        auto n=plan.count();
        std::wstring s=std::to_wstring(n)+L" selected    /    "+std::to_wstring(plan.room)+
            L" open slots      \u00b7      "+std::to_wstring(shown.size())+L" shown";
        if(n>plan.room)s=L"Select "+std::to_wstring(n-plan.room)+L" fewer boards to fit the directory.";
        SetDlgItemTextW(d,786,s.c_str());
        EnableWindow(GetDlgItem(d,IDOK),n>0&&n<=plan.room&&safe(plan.group,32));
    }
    void refresh(HWND d) {
        wchar_t query[129]{};
        int length=GetDlgItemTextW(d,782,query,129);
        HWND list=GetDlgItem(d,785);
        shown.clear();
        SendMessageW(list,WM_SETREDRAW,FALSE,0);
        SendMessageW(list,LB_RESETCONTENT,0,0);
        SendMessageW(list,LB_INITSTORAGE,lines.size(),0);
        for(size_t i=0;i<lines.size();++i) {
            auto &line=lines[i];
            if(length&&FindNLSStringEx(LOCALE_NAME_INVARIANT,FIND_FROMSTART|NORM_IGNORECASE,line.data(),
                int(line.size()),query,length,nullptr,nullptr,nullptr,0)<0)continue;
            auto row=SendMessageW(list,LB_ADDSTRING,0,(LPARAM)line.c_str());
            if(row<0)break;
            shown.push_back(i);
            if(plan.selected[i])SendMessageW(list,LB_SETSEL,TRUE,row);
        }
        SendMessageW(list,LB_SETTOPINDEX,0,0);
        SendMessageW(list,WM_SETREDRAW,TRUE,0);
        InvalidateRect(list,nullptr,TRUE);
        totals(d);
    }
    static INT_PTR CALLBACK proc(HWND d,UINT msg,WPARAM w,LPARAM l){
        auto self=reinterpret_cast<Dialog*>(GetWindowLongPtrW(d,DWLP_USER));
        if(msg==WM_INITDIALOG) {
            self=reinterpret_cast<Dialog*>(l);
            SetWindowLongPtrW(d,DWLP_USER,l);
            auto &p=self->plan;
            std::wstring counts=std::to_wstring(p.entries.size())+L" available      \u00b7      "+
                std::to_wstring(p.duplicates)+L" duplicates      \u00b7      "+
                std::to_wstring(p.unsupported)+L" unsupported      \u00b7      "+std::to_wstring(p.invalid)+L" invalid";
            SetDlgItemTextW(d,781,counts.c_str());
            SendDlgItemMessageW(d,782,EM_SETLIMITTEXT,128,0);
            SendDlgItemMessageW(d,787,EM_SETLIMITTEXT,32,0);
            SetDlgItemTextW(d,787,L"SyncTERM");
            size_t longest=0;
            for(auto &e:p.entries) {
                auto line=e.name+L"    \u00b7    "+board(e,p.group).display()+L"    \u00b7    "+profile(e);
                longest=std::max(longest,line.size());
                self->lines.push_back(std::move(line));
            }
            SendDlgItemMessageW(d,785,LB_SETHORIZONTALEXTENT,longest*HIWORD(GetDialogBaseUnits()),0);
            self->refresh(d);
            return TRUE;
        }
        if(!self||msg!=WM_COMMAND)return FALSE;
        auto &p=self->plan;
        switch(LOWORD(w)) {
        case 782:
            if(HIWORD(w)==EN_CHANGE)self->refresh(d);
            break;
        case 783:case 784:{
            size_t n=p.count();
            bool select=LOWORD(w)==783;
            for(size_t row=0;row<self->shown.size();++row) {
                auto &flag=p.selected[self->shown[row]];
                if(flag==select)continue;
                if(select&&n>=p.room)break;
                if(select)++n;else --n;
                flag=uint8_t(select);
                SendDlgItemMessageW(d,785,LB_SETSEL,select,row);
            }
            self->totals(d);
            break;
        }
        case 785:
            if(HIWORD(w)==LBN_SELCHANGE){
                HWND list=GetDlgItem(d,785);
                // Keyboard range operations and drag-select can update several rows.
                std::vector<int> selected(self->shown.size());
                auto n=SendMessageW(list,LB_GETSELITEMS,selected.size(),(LPARAM)selected.data());
                if(n<0){self->refresh(d);break;}
                for(auto index:self->shown)p.selected[index]=0;
                for(LRESULT j=0;j<n;++j)p.selected[self->shown[selected[j]]]=1;
                self->totals(d);
            }
            break;
        case 787:
            if(HIWORD(w)==EN_CHANGE){
                wchar_t group[33]{};
                GetDlgItemTextW(d,787,group,33);
                p.group=trim(group);
                self->totals(d);
            }
            break;
        case IDOK: case IDCANCEL:
            EndDialog(d,LOWORD(w));
            break;
        default:return FALSE;
        }
        return TRUE;
    }
};
#endif
} // namespace relay::syncterm

#ifdef _WIN32
namespace relay {
inline bool importDirectory(HWND owner,Directory &dir) {
    constexpr auto title=L"Import SyncTERM directory";
    wchar_t file[32768]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner=owner;
    ofn.lpstrTitle=L"Choose your SyncTERM board list";
    ofn.lpstrFilter=L"SyncTERM lists (*.lst; *.ini; *.txt)\0*.lst;*.ini;*.txt\0All files (*.*)\0*.*\0";
    ofn.lpstrFile=file;
    ofn.nMaxFile=DWORD(std::size(file));
    ofn.Flags=OFN_EXPLORER|OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR|OFN_DONTADDTORECENT;
    if(!GetOpenFileNameW(&ofn))return false;
    auto p=syncterm::preview(file,dir);
    if(p.error.empty()){
        syncterm::Dialog dialog{p};
        auto action=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(780),owner,
                                    syncterm::Dialog::proc,(LPARAM)&dialog);
        if(action==IDCANCEL||action==0)return false;
        if(action!=IDOK)p.error=L"Cannot open the import preview.";
        else if(syncterm::commit(dir,p)){
            auto message=L"Added "+std::to_wstring(p.count())+(p.count()==1?L" board.":L" boards.")+
                         L" Your original Relay directory was backed up to\n\n"+
                         p.backup.wstring();
            MessageBoxW(owner,message.c_str(),title,MB_OK|MB_ICONINFORMATION);
            return true;
        }
    }
    MessageBoxW(owner,p.error.c_str(),title,MB_ICONERROR|MB_OK);
    return false;
}
} // namespace relay
#endif
