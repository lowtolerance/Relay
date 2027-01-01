#pragma once
#include "inbox.hpp"
#include "replies.hpp"
#include <algorithm>
#include <string_view>
namespace relay::desk {
// A queue belongs to a single tab and a single open QWK packet.
struct Outbox {
    qwk::ReplyQueue queue;
    qwk::ReplyDraft draft;
    int mode=0, selected=0, edit=-1, first=0, start=0, width=32, height=1;
    bool subject=false, dirty=false;
    size_t caret=0;
    std::wstring status;
    bool pending() const {return queue.size() || dirty;}
    bool composing() const {return mode==1;}
    void cancel() {
        mode=edit>=0?2:0; edit=-1; dirty=false; draft={}; caret=0; subject=false;
    }
    bool begin(const qwk::Inbox& box, int index, std::wstring& error){
        if(index>=0) {
            if(size_t(index)>=queue.size()) return false;
            draft=queue.at(index);
        } else if(!box.current() || !queue.begin(box.packet,*box.current(),draft,error))return false;
        status.clear(); mode=1; edit=index; subject=dirty=false; caret=start=0;
        return true;
    }
    bool accept(const qwk::Packet &packet,std::wstring& error){
        if(!composing())return false;
        if(edit<0 ? !queue.queue(packet,draft,error) : !queue.replace(edit,packet,draft,error)) return false;
        selected=edit<0?int(queue.size())-1:edit;
        cancel();mode=2;
        status=L"Queued locally. Export a .REP to take to your board.";
        return true;
    }
    bool exportPacket(const qwk::Packet& packet,const std::filesystem::path& file,std::wstring& error){
        if(composing() || !queue.save(packet,file,error))return false;
        queue.clear();mode=2;selected=0;
        status=L"Saved "+file.filename().wstring()+L" locally. No mail was sent.";
        return true;
    }
    void move(int n) {
        selected=std::clamp(selected+n,0,std::max(0,int(queue.size())-1));
    }
    std::wstring &field() {return subject ? draft.subject : draft.body;}
    void focus(bool title) {
        if(title!=subject){subject=title;caret=field().size();}
    }
    bool insert(wchar_t c) {
        auto &s=field();
        if(s.size()>=(subject?25u:8192u) || (c<32 && (subject||c!='\n')) ||
           c==127 || (c>=0xd800 && c<=0xdfff))return false;
        s.insert(caret++,1,c);dirty=true;return true;
    }
    void remove(bool backward){
        auto &s=field();
        if(backward && !caret)return;
        if(backward)--caret;
        if(caret<s.size()){s.erase(caret,1);dirty=true;}
    }
    // Fixed hard wraps are visual only. Never put them in the packet.
    std::vector<size_t> rows() const {
        std::vector<size_t> starts{0};
        for(size_t i=0;i<draft.body.size();++i)
            if(draft.body[i]=='\n' || i+1-starts.back()>=size_t(width)) starts.push_back(i+1);
        return starts;
    }
    void navigate(int direction,bool edge=false){
        if(subject){caret=direction<0?0:draft.subject.size();return;}
        auto starts=rows();
        int row=int(std::upper_bound(starts.begin(),starts.end(),caret)-starts.begin())-1;
        size_t col=caret-starts[row];
        int target=std::clamp(row+(edge?0:direction),0,int(starts.size()-1));
        size_t last=target+1<int(starts.size())?starts[target+1]-1:draft.body.size();
        caret=edge?(direction<0?starts[target]:last):std::min(last,starts[target]+col);
    }
    template<class Quote> void model(std::string &data,int cols,int h,Quote quote){
        auto number=[&](const char* key,int n){data+=",\""+std::string(key)+"\":"+std::to_string(n);};
        auto text=[&](const char* key,std::wstring_view s){data+=",\""+std::string(key)+"\":"+quote(s);};
        number("queued",int(queue.size()));number("post",mode);
        if(!mode)return;
        if(composing()){
            width=std::max(1,cols-2);
            height=std::max(1,h-9);
            text("recipient",draft.to);text("sender",draft.from);text("subject",draft.subject);
            number("private",draft.isPrivate);number("isSubject",subject);number("used",int(draft.body.size()));
            auto starts=rows();
            int row=subject?-1:int(std::upper_bound(starts.begin(),starts.end(),caret)-starts.begin())-1;
            if(!subject) start=std::clamp(start,row-height+1,row);
            start=std::clamp(start,0,std::max(0,int(starts.size())-height));
            number("cx",int(subject?caret:caret-starts[row]));number("cy",row-start);
            data+=",\"lines\":[";
            for(int n=start;n<std::min(start+height,int(starts.size()));++n){
                if(n>start)data+=",";
                size_t end=n+1<int(starts.size())?starts[n+1]:draft.body.size();
                if(end>starts[n] && draft.body[end-1]=='\n')--end;
                data+=quote(std::wstring_view(draft.body).substr(starts[n],end-starts[n]));
            }
        } else {
            height=std::max(1,h-8);move(0);
            first=std::clamp(selected-height/2,0,std::max(0,int(queue.size())-height));
            number("picked",selected-first);text("status",status);
            data+=",\"mailItems\":[";
            for(int n=first;n<std::min(first+height,int(queue.size()));++n){
                if(n>first)data+=",";
                auto &d=queue.at(n);
                data+="["+quote(d.subject)+","+quote(d.to)+","+std::to_string(d.conference)+","+
                      std::to_string(d.isPrivate)+"]";
            }
        }
        data+="]";
    }
};
}
