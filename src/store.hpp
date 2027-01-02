// TAFS1. The reader thread owns a connection-local replica and declarative view.
// The wire carries JSON data only. Rendering writes cells, never terminal input.
#pragma once

#include "model.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <utility>

namespace relay::store {
using Text = std::u16string;
using Str = std::u16string_view;
constexpr size_t limit = 512 * 1024;
inline void check(bool ok) { if (!ok) throw std::runtime_error("TAFS1"); }
inline Text decimal(uint64_t v) {
    auto s = std::to_string(v);
    return {s.begin(),s.end()};
}
inline int digit(char16_t c) {
    if (c >= '0' && c <= '9') return c-'0';
    if (c >= 'a' && c <= 'f') return c-'a'+10;
    if (c >= 'A' && c <= 'F') return c-'A'+10;
    return -1;
}
inline Text hex32(uint32_t h) {
    Text s(8,'0');
    for (int i=7;i>=0;--i,h>>=4) s[i]=u"0123456789abcdef"[h&15];
    return s;
}

// Keep object member order and UTF-16 code units for the same state checksum
// as the host. Numeric tokens already have JSON.stringify's canonical spelling.
struct Json {
    enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
    Text text;
    std::vector<Text> keys;
    std::vector<Json> items;
    const Json& get(Str name) const {
        static const Json empty;
        for (size_t i=0;i<keys.size();++i) if(keys[i]==name) return items[i];
        return empty;
    }
    bool has(Str name) const { return std::find(keys.begin(),keys.end(),name)!=keys.end(); }
    size_t size() const { return items.size(); }
    const Json& at(size_t i) const { check(kind==Array && i<size()); return items[i]; }
    uint64_t number(uint64_t max = 9007199254740991ULL) const {
        check(kind==Number && !text.empty());
        uint64_t n=0;
        for (auto c:text) {
            check(c>='0' && c<='9');
            n=n*10+c-'0'; check(n<=max);
        }
        return n;
    }
    const Text& id() const {
        check(kind==String && !text.empty() && text.size()<=128);
        return text;
    }
    static void quote(Text& out,Str s) {
        out+='"';
        for(auto c:s) {
            switch(c) {
            case '"': case '\\': out+='\\'; out+=c; break;
            case '\b':out+=u"\\b";break;
            case '\f':out+=u"\\f";break;
            case '\n':out+=u"\\n";break;
            case '\r':out+=u"\\r";break;
            case '\t':out+=u"\\t";break;
            default: if(c<32)out+=u"\\u"+hex32(c).substr(4);else out+=c;
            }
        }
        out+='"';
    }
    void encode(Text& out,size_t& count) const {
        check(++count<=32768 && out.size()<=limit);
        if(kind==String) quote(out,text);
        else if(kind==Array || kind==Object) {
            out+=kind==Array?'[':'{';
            for(size_t i=0;i<size();++i) {
                if(i) out+=',';
                if(kind==Object){quote(out,keys[i]);out+=':';}
                items[i].encode(out,count);
            }
            out+=kind==Array?']':'}';
        } else out+=text;
    }
    std::pair<uint32_t,uint32_t> hash() const {
        size_t n=0; Text out; encode(out,n); check(out.size()<=limit);
        uint32_t a=0x811c9dc5,b=0x9e3779b9;
        for(auto c:out) { a=(a^c)*0x01000193u; b=(b^c)*0x5bd1e995u^(b>>15); }
        return {a,b};
    }
};

class Parser {
    std::string_view s;
    size_t nodes=0;
    char take() { check(!s.empty()); char c=s.front(); s.remove_prefix(1); return c; }
    bool eat(char c){ if(!s.starts_with(c))return false; s.remove_prefix(1); return true; }
    Text string() {
        check(eat('"')); Text t;
        while(!eat('"')) {
            auto c=take();
            if(c!='\\') {t+=c;continue;}
            switch(c=take()) {
            case 'u':{
                int v=0;
                for(int i=0;i<4;++i){int d=digit(take());check(d>=0);v=v*16+d;}
                t+=char16_t(v);break;
            }
            case 'b':t+='\b';break;
            case 'f':t+='\f';break;
            case 'n':t+='\n';break;
            case 'r':t+='\r';break;
            case 't':t+='\t';break;
            case '"':case '/':case '\\':t+=c;break;
            default:check(false);
            }
        }
        return t;
    }
    void digits() {
        size_t old=s.size();
        while(!s.empty() && s.front()>='0' && s.front()<='9')s.remove_prefix(1);
        check(old>s.size());
    }
    Json read(int depth) {
        check(depth<=32 && ++nodes<=32768 && !s.empty());
        Json v;
        if(s.front()=='"'){v.kind=Json::String;v.text=string();}
        else if(s.front()=='[' || s.front()=='{'){
            const bool map=take()=='{'; const char end=map?'}':']';
            v.kind=map?Json::Object:Json::Array;
            if(eat(end))return v;
            do {
                if(map){
                    Text key=string();
                    check(v.size()<128 && key.size()<=128 && !v.has(key) && eat(':'));
                    v.keys.push_back(std::move(key));
                }
                v.items.push_back(read(depth+1));
            } while(eat(','));
            check(eat(end));
        }else if(s.starts_with("true") || s.starts_with("false") || s.starts_with("null")){
            v.kind=s.front()=='n'?Json::Null:Json::Bool;
            size_t n=s.front()=='f'?5:4;
            v.text.assign(s.begin(),s.begin()+n);s.remove_prefix(n);
        }else{
            auto orig=s; eat('-');
            if(!eat('0'))digits();
            if(eat('.'))digits();
            if(eat('e') || eat('E')){if(!eat('+'))eat('-');digits();}
            auto token=orig.substr(0,orig.size()-s.size());
            check(token.size()<=32);
            double d=0;
            auto res=std::from_chars(token.data(),token.data()+token.size(),d);
            check(res.ec==std::errc{} && res.ptr==token.data()+token.size() && std::isfinite(d));
            v.kind=Json::Number;
            v.text.assign(token.begin(),token.end());
        }
        return v;
    }
public:
    explicit Parser(std::string_view src):s(src){}
    Json parse(){auto v=read(0);check(s.empty());return v;}
};

struct Scope {
    uint64_t id{},seq{};
    Text name;
    Json fields,data;
    bool stale=false;
    size_t find(Str field) const {
        for(size_t i=0;i<fields.size();++i) if(fields.at(i).at(0).text==field)return i;
        return fields.size();
    }
    void snapshot(const Json& m) {
        check(m.size()==8);
        id=m.at(1).number(); name=m.at(2).id(); m.at(3).id(); seq=m.at(4).number();
        fields=m.at(5);data=m.at(6);
        check(fields.kind==Json::Array && fields.size()>0 && fields.size()<=64 &&
              data.kind==Json::Array && data.size()==fields.size());
        for(size_t i=0;i<fields.size();i++) {
            const auto& f=fields.at(i); const auto& d=data.at(i);
            check(f.size()==3 && find(f.at(0).id())==i);
            const auto& k=f.at(1).id();const auto cap=f.at(2).number(4096);
            if(k==u"list"){check(cap>0 && d.kind==Json::Array && d.size()<=cap);continue;}
            check(!cap && (k==u"map" || k==u"value"));
            if(k==u"map"){
                check(d.kind==Json::Array && d.size()<=4096);
                Str prev;
                for(auto& row:d.items){
                    check(row.size()==2 && row.at(1).kind==Json::Object && prev<row.at(0).id());
                    prev=row.at(0).text;
                }
            }
        }
        check(data.hash().first==m.at(7).number(UINT32_MAX));
    }
    static void updateRow(Json& map,const Json& op) {
        const auto& key=op.at(1).id();
        auto& rows=map.items;
        auto pos=std::lower_bound(rows.begin(),rows.end(),key,
            [](const Json& row,Str k){return row.at(0).text<k;});
        bool exists=pos!=rows.end() && pos->at(0).text==key;
        if(op.size()==2){if(exists)rows.erase(pos);return;}
        const auto& row=op.at(2); check(row.kind==Json::Object);
        if(op.size()==3) {
            if(exists)pos->items[1]=row;
            else {
                check(rows.size()<4096);
                Json pair;pair.kind=Json::Array;pair.items={op.at(1),row};
                rows.insert(pos,std::move(pair));
            }
            return;
        }
        check(op.size()==4 && op.at(3).number()==1 && exists);
        auto& dest=pos->items[1];
        for(size_t j=0;j<row.size();++j){
            auto it=std::find(dest.keys.begin(),dest.keys.end(),row.keys[j]);
            if(it==dest.keys.end()){
                check(dest.size()<128);
                dest.keys.push_back(row.keys[j]);dest.items.push_back(row.items[j]);
            } else dest.items[it-dest.keys.begin()]=row.items[j];
        }
    }
    void update(const Json& m,bool merged){
        const size_t at=merged?3:2;
        check(m.size()==at+2 || m.size()==at+3);
        uint64_t next=m.at(at).number();
        check(merged?(m.at(2).number()==seq && next>=seq):(next==seq+1));
        const auto& ops=m.at(at+1);
        check(ops.kind==Json::Array && ops.size()<=4096 && (next!=seq || !ops.size()));
        for(auto& op:ops.items) {
            size_t i=op.at(0).number(fields.size()-1);
            const auto& f=fields.at(i);auto& d=data.items[i];
            check(op.size()>=2);
            if(f.at(1).text==u"value"){check(op.size()==2);d=op.at(1);}
            else if(f.at(1).text==u"map")updateRow(d,op);
            else {
                auto cap=f.at(2).number();
                d.items.insert(d.items.end(),op.items.begin()+1,op.items.end());
                if(d.size()>cap)d.items.erase(d.items.begin(),d.items.end()-cap);
            }
        }
        // Also bound the retained state across many small commits.
        auto checksum=data.hash().first;
        if(m.size()==at+3)check(m.at(at+2).number(UINT32_MAX)==checksum);
        seq=next;
    }
};

// A bounded interpreter for TAF box layouts and chat bindings. Paint directly
// into Frame, preserving the ANSI grid underneath for a return from the view.
class Layout {
    using Glyphs=std::u32string;
    struct Run { int x; Glyphs s; uint32_t fg; uint16_t attr; };
    using Line=std::vector<Run>;
    Frame& f;
    const std::vector<Scope>& scopes;
    const Json& bind;
    int (*width)(char32_t);
    size_t work=1<<20;
    void spend(size_t n){check(n<=work);work-=n;}
    static int sizeOf(const Json& n,Str key,int fallback=0){
        return n.has(key)?int(n.get(key).number(1000)):fallback;
    }
    const Json& lookup(Str path,const Json& row,bool* isMap=nullptr) const {
        static const Json none;
        auto dot=path.find('.');
        if(dot==Str::npos)return row.get(path);
        const auto& name=bind.get(path.substr(0,dot)).text;
        for(const auto& s:scopes)if(s.name==name){
            auto i=s.find(path.substr(dot+1));
            if(i==s.fields.size())return none;
            if(isMap)*isMap=s.fields.at(i).at(1).text==u"map";
            return s.data.at(i);
        }
        return none;
    }
    static Glyphs glyphs(Str t) {
        Glyphs out;
        for(size_t i=0;i<t.size();++i) {
            char32_t c=t[i];
            if(c>=0xd800 && c<=0xdfff){
                if(c<=0xdbff && i+1<t.size() && t[i+1]>=0xdc00 && t[i+1]<=0xdfff)
                    c=0x10000+(c-0xd800)*1024+t[++i]-0xdc00;
                else c=0xfffd;
            }
            if(c>=32 && (c<127 || c>=160))out+=c;
        }
        return out;
    }
    Glyphs label(Str t,const Json& row) {
        spend(t.size()+1);
        Text out;
        while(!t.empty()){
            auto a=t.find('{');
            if(a==Str::npos){out+=t;break;}
            auto b=t.find('}',a);
            if(b==Str::npos){out+=t;break;}
            out+=t.substr(0,a);
            auto expr=t.substr(a+1,b-a-1);auto sep=expr.find('|');
            const auto& v=lookup(expr.substr(0,sep),row);
            if(sep==Str::npos){
                if(v.kind!=Json::Null){spend(v.text.size());out+=v.text;}
            }else if(expr.substr(sep)==u"|count"){
                out+=decimal(v.kind==Json::Array?v.size():v.kind==Json::Null?0:1);
            }else if(expr.substr(sep)==u"|time" && v.kind==Json::Number){
                auto minutes=v.number()/60000;
                out+=decimal(100+(minutes/60)%24).substr(1)+u":"+decimal(100+minutes%60).substr(1);
            }
            t.remove_prefix(b+1);
        }
        return glyphs(out);
    }
    uint32_t color(const Json& c,const Json& row,uint32_t fallback=0xdddddd){
        const Json* v=&c;
        if(c.kind==Json::Null)return fallback;
        if(c.kind==Json::Object){
            const auto& colors=c.get(u"of");check(colors.size()>0);
            uint32_t h=0;
            const auto& key=lookup(c.get(u"by").text,row).text;
            spend(key.size());
            for(auto ch:key)h=h*31+(ch>='A'&&ch<='Z'?ch+32:ch);
            v=&colors.at(h%colors.size());
        }
        const auto& s=v->text;check(s.size()==7 && s[0]=='#');
        uint32_t result=0;
        for(size_t i=1;i<7;++i){int n=digit(s[i]);check(n>=0);result=result*16+n;}
        return result;
    }
    int measure(std::u32string_view s)const{
        int n=0;for(auto c:s)n+=width(c);return n;
    }
    int put(int x,int y,int end,const Glyphs& s,uint32_t fg,uint32_t bg,uint16_t attr=0) {
        if(y<0||y>=f.rows||x<0)return x;
        end=std::min(end,f.cols);
        Cell* prev=nullptr;
        for(auto ch:s){
            int w=width(ch);
            if(!w){if(prev)prev->mark[prev->mark[0]?1:0]=ch;continue;}
            if(x+w>end)break;
            prev=&f.cells[y*f.cols+x];*prev={ch,fg,bg,attr};
            if(w==2){prev->attr|=16;prev[1]={U' ',fg,bg,32};}
            x+=w;
        }
        return x;
    }
    std::vector<Line> lay(const Json& spans,const Json& row,int w,bool wrap){
        check(spans.size()<=32);
        std::vector<const Json*> shown;
        for(auto& p:spans.items){
            if(p.has(u"when")){
                auto& v=lookup(p.get(u"when").text,row);
                if(v.kind==Json::Null || v.text.empty() || (v.kind==Json::Bool && v.text==u"false"))continue;
            }
            shown.push_back(&p);
        }
        std::vector<Line> lines(1);
        int x=0;
        for(auto* p:shown){
            auto fg=color(p->get(u"fg"),row);
            uint16_t attr=0;
            for(auto c:p->get(u"at").text)attr|=c=='b'?1:c=='i'?4:c=='u'?2:0;
            auto s=label(p->get(u"t").text,row);
            if(wrap && p==shown.back() && w>x){
                // Wrap words, then split a long word by cell width.
                Glyphs line;int used=0;
                auto flush=[&](){lines.back().push_back({x,std::move(line),fg,attr});line.clear();used=0;};
                for(size_t start=0;start<=s.size();){
                    auto end=s.find(' ',start);if(end==Glyphs::npos)end=s.size();
                    auto word=std::u32string_view(s).substr(start,end-start);
                    if(used && used+1+measure(word)<=w-x){line+=' ';++used;}
                    else if(used){flush();lines.emplace_back();}
                    for(auto c:word){
                        int n=width(c);
                        if(used && used+n>w-x){flush();lines.emplace_back();}
                        line+=c;used+=n;
                    }
                    start=end+1;
                }
                flush();
            } else {
                int field=sizeOf(*p,u"w"),max=field?field:std::max(0,w-x),used=0;
                size_t len=0;
                while(len<s.size() && used+width(s[len])<=max)used+=width(s[len++]);
                s.resize(len);
                int pad=field&&p->get(u"right").text==u"true"?field-used:0;
                lines.front().push_back({x+pad,std::move(s),fg,attr});
                x+=field?field:used;
            }
        }
        return lines;
    }
    void draw(const Json& n,int x,int y,int w,int h,int depth){
        if(w<=0 || h<=0)return;
        check(depth<=16 && n.kind==Json::Object && x>=0 && x+w<=f.cols && y>=0 && y+h<=f.rows);
        const auto& k=n.get(u"k").text;
        const Json none;
        uint32_t bg=color(n.get(u"bg"),none,0),fg=color(n.get(u"fg"),none);
        if(k==u"line"||k==u"rule"||n.has(u"bg")){
            int rows=k==u"line"?1:h,cols=k==u"rule"?1:w;
            spend(rows*cols);
            for(int dy=0;dy<rows;++dy)
                std::fill_n(f.cells.begin()+(y+dy)*f.cols+x,cols,Cell{k==u"line"?U'─':k==u"rule"?U'│':U' ',fg,bg});
            if(k==u"line"||k==u"rule")return;
        }
        auto line=[&](const Line& l,int dy){for(auto& run:l)put(x+run.x,y+dy,x+w,run.s,run.fg,bg,run.attr);};
        if(k==u"text"){
            if(n.has(u"spans"))line(lay(n.get(u"spans"),none,w,false).front(),0);
            else put(x,y,x+w,label(n.get(u"t").text,none),fg,bg,n.get(u"at").text==u"b");
        }else if(k==u"field"){
            int start=put(x,y,x+w,glyphs(n.get(u"prompt").text),fg,bg,1);
            auto& value=lookup(n.get(u"of").text,none).text;spend(value.size());
            auto draft=glyphs(value);
            size_t from=draft.size();int left=x+w-start-1;
            while(from && width(draft[from-1])<left){left-=width(draft[from-1]);--from;}
            f.cx=std::min(x+w-1,put(start,y,x+w,draft.substr(from),fg,bg));f.cy=y;f.cursor=true;
        }else if(k==u"list"){
            bool map=false,follow=n.get(u"follow").text==u"true";
            auto& v=lookup(n.get(u"of").text,none,&map);
            for(int j=0,dy=0;j<int(v.size())&&dy<h;++j){
                auto& item=v.at(follow?v.size()-1-j:j);
                auto lines=lay(n.get(u"item"),map?item.at(1):item,w,true);
                for(int a=0;a<int(lines.size()) && dy<h;++a,++dy)
                    line(lines[follow?lines.size()-1-a:a],follow?h-1-dy:dy);
            }
        }else{
            check(k==u"col" || k==u"row");
            bool across=k==u"row";int end=across?w:h,gap=sizeOf(n,u"gap"),left=end,open=0;
            std::vector<const Json*> visible;
            for(auto& child:n.get(u"in").items)if(sizeOf(child,u"wide")<=f.cols){
                if(!visible.empty())left-=gap;
                visible.push_back(&child);
                if(child.has(u"size"))left-=sizeOf(child,u"size");else ++open;
            }
            left=std::max(left,0);int start=0;
            for(auto child:visible){
                if(start>=end)break;
                int extent=sizeOf(*child,u"size",-1);
                if(extent<0){extent=(left+open-1)/open;--open;left-=extent;}
                extent=std::min(extent,end-start);
                if(across)draw(*child,x+start,y,extent,h,depth+1);
                else draw(*child,x,y+start,w,extent,depth+1);
                start+=gap+extent;
            }
        }
    }
public:
    Layout(Frame& target,const std::vector<Scope>& replica,const Json& names,int(*cellWidth)(char32_t))
        :f(target),scopes(replica),bind(names),width(cellWidth){}
    void render(const Json& view){
        f.cursor=false;f.cx=f.cy=0;f.images.clear();f.links.reset();f.regions.clear();
        std::fill(f.cells.begin(),f.cells.end(),Cell{});
        draw(view,0,0,f.cols,f.rows,0);
    }
};

class Receiver {
    std::string partial;
    std::vector<Scope> scopes;
    Text requested;
    Json bind,view;
    uint64_t revision=0;
    void apply(const Json& m,const Sender& send,uint64_t& serial){
        const auto& op=m.at(0).id();
        auto reply=[&](std::string body){if(send)send("\033_TAFS1;0;"+body+"\033\\");};
        if(op==u"v"){
            check(m.size()==3 && m.at(2).kind==Json::Object && m.at(2).size()<=8);
            auto hash=m.at(1).id();
            check(hash.size()==16 && std::all_of(hash.begin(),hash.end(),[](auto c){return digit(c)>=0;}));
            for(auto& name:m.at(2).items)name.id();
            bind=m.at(2);requested=hash;view={};
            reply("[\"V\",\""+std::string(hash.begin(),hash.end())+"\"]");
        }else if(op==u"V"){
            check(m.size()==3 && m.at(1).id()==requested && m.at(2).kind==Json::Object);
            auto [a,b]=m.at(2).hash();
            check(hex32(a)+hex32(b)==requested);
            view=m.at(2);
        }else if(op==u"s"){
            Scope ready;ready.snapshot(m);
            auto same=[&](const Scope& old){return old.id==ready.id||old.name==ready.name;};
            check(scopes.size()<8||std::any_of(scopes.begin(),scopes.end(),same));
            std::erase_if(scopes,same);
            scopes.push_back(std::move(ready));
        }else{
            auto id=m.at(1).number();
            auto it=std::find_if(scopes.begin(),scopes.end(),[&](auto& old){return old.id==id;});
            if(it==scopes.end())return;
            if(op==u"x"){
                check(m.size()==2);
                for(auto& name:bind.items)if(it->name==name.text){requested.clear();view={};break;}
                scopes.erase(it);
            }else if((op==u"c"||op==u"u")&&!it->stale){
                try{
                    Scope staged=*it;
                    staged.update(m,op==u"u");
                    *it=std::move(staged);
                }catch(const std::runtime_error&){
                    it->stale=true;
                    reply("[\"r\","+std::to_string(id)+"]");
                    return;
                }
            }else return;
        }
        revision=++serial;
    }
public:
    void cancel(){partial.clear();}
    void reset(){*this=Receiver{};}
    void receive(std::string_view control,const Sender& send,uint64_t& serial){
        try{
            check(control.starts_with("TAFS1;0;") || control.starts_with("TAFS1;1;"));
            bool more=control[6]=='1';control.remove_prefix(8);
            check(control.size()<=4096 && (!more||control.size()==4096) && partial.size()+control.size()<=limit);
            for(auto c:control)check(c>=32&&c<=126);
            partial+=control;
            if(more)return;
            auto m=Parser(partial).parse();
            partial.clear();
            apply(m,send,serial);
        }catch(const std::runtime_error&){cancel();}
    }
    bool render(Frame& f,int(*width)(char32_t))const{
        if(view.kind!=Json::Object || !revision)return false;
        for(auto& name:bind.items)
            if(std::none_of(scopes.begin(),scopes.end(),[&](const auto& s){return s.name==name.text;}))return false;
        if(std::all_of(f.revisions.begin(),f.revisions.end(),[&](auto old){return old==revision;}))return true;
        try {
            Layout(f,scopes,bind,width).render(view);
            std::fill(f.revisions.begin(),f.revisions.end(),revision);
            return true;
        }catch(const std::runtime_error&){
            std::fill(f.revisions.begin(),f.revisions.end(),0);
            return false;
        }
    }
};
} // namespace relay::store
