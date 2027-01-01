#pragma once
#include "model.hpp"
#include "retro.hpp"
#include "rip_icons.hpp"
#include <atomic>
#include <cstring>
#include <algorithm>
#include <array>
#include <cmath>

namespace relay {
// Opt-in RIP drawing and board controls. Palette indices are retained
// so that changing a palette entry recolors previously drawn pixels.
class RipCanvas {
    static constexpr int W=640,H=350;
    std::array<uint32_t,16> colors{};
    std::vector<uint8_t> pixels;
    std::shared_ptr<RipIcons> icons;
    int color=15,fill=15,ix=0,iy=0,vx=0,vy=0,xmax=W-1,ymax=H-1,scale=1;
    bool xormode=false;
    int budget=0;

    static int read(std::string_view s,int idx){
        if(idx<0 || 2*idx+2>int(s.size()))return -1;
        int ret=0;
        for(char c:s.substr(2*idx,2)){
            int n=c>='0'&&c<='9'?c-'0':c>='A'&&c<='Z'?c-'A'+10:-1;
            if(n<0)return -1;
            ret=ret*36+n;
        }
        return ret;
    }
    static uint32_t ega(int n){
        return 0xff000000u | (((n>>2)&1)*170+((n>>5)&1)*85)<<16 |
            (((n>>1)&1)*170+((n>>4)&1)*85)<<8 | ((n&1)*170+((n>>3)&1)*85);
    }
    void reset(){
        constexpr int def[]={0,1,2,3,4,5,20,7,56,57,58,59,60,61,62,63};
        for(int i=0;i<16;i++)colors[i]=ega(def[i]);
        tty={};ix=iy=vx=vy=0;xmax=W-1;ymax=H-1;
        xormode=false;color=fill=15;scale=1;
        fields.clear();form.clear();clip.clear();style={};pattern=fills[1];dash=65535;thick=1;
    }
    void point(int x,int y,int index){
        x+=vx;y+=vy;
        if(--budget<0||x<vx||y<vy||x>xmax||y>ymax)return;
        auto& pixel=pixels[y*W+x];
        pixel=xormode?pixel^index:index;
    }
    void line(int x,int y,int x1,int y1){
        int dx=std::abs(x-x1),dy=-std::abs(y-y1),e=dx+dy;
        int sx=x<x1?1:-1,sy=y<y1?1:-1;
        int phase=0;
        while(budget>0){
            if(dash&(32768>>(phase++&15))){
                point(x,y,color);
                if(thick==3){
                    if(dx>=-dy){point(x,y-1,color);point(x,y+1,color);}
                    else{point(x-1,y,color);point(x+1,y,color);}
                }
            }else --budget;
            if(x==x1&&y==y1)break;
            int t=2*e;
            if(t>=dy){e+=dy;x+=sx;}
            if(t<=dx){e+=dx;y+=sy;}
        }
    }
    void oval(int x,int y,int rx,int ry,int from,int to,bool solid){
        const int savedDash=dash;
        dash=65535;
        if(solid && rx&&ry){
            for(int j=-ry;j<=ry && budget>0;j++){
                int span=int(rx*std::sqrt(std::max(0.0,1.0-double(j*j)/(ry*ry))));
                for(int i=-span;i<=span;i++)paint(x+i,y+j);
            }
        }
        from%=360;
        if(to<=from)to+=360;
        int steps=std::max(1,int(std::min(to-from,360)*std::max(rx,ry)/45));
        int a=x,b=y;
        for(int i=0;i<=steps&&budget>0;i++){
            double angle=(from+(to-from)*double(i)/steps)*0.0174532925199433;
            int xx=x+int(std::round(rx*std::cos(angle))),yy=y-int(std::round(ry*std::sin(angle)));
            if(i)line(a,b,xx,yy);
            a=xx;b=yy;
        }
        dash=savedDash;
    }
    using Pattern=std::array<uint8_t,8>;
    static constexpr Pattern fills[12]={
        {},{255,255,255,255,255,255,255,255},{255,255,0,0,255,255,0,0},
        {1,2,4,8,16,32,64,128},{224,193,131,7,14,28,56,112},
        {240,120,60,30,15,135,195,225},{165,210,105,180,90,45,150,75},
        {255,136,136,136,255,136,136,136},{129,66,36,24,24,36,66,129},
        {204,51,204,51,204,51,204,51},{128,0,8,0,128,0,8,0},{136,0,34,0,136,0,34,0}
    };
    Pattern pattern=fills[1];
    int dash=65535,thick=1;
    std::vector<RipRegion> fields;
    struct Button {
        int w=0,h=0,orient=2,flags=1280,bevel=0;
        int fg=0,bg=8,light=15,dark=8,surface=7,extra=0,accent=4,group=0;
    } style;
    void paint(int x,int y){
        point(x,y,(pattern[(y+vy)&7]&(128>>((x+vx)&7)))?fill:0);
    }
    void text(std::string_view s){
        static constexpr char32_t extended[]=
            U"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»"
            U"░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
            U"αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";
        static_assert(std::size(extended)==129);
        for(unsigned char c:s){
            if(budget<=0||ix>=W)break;
            auto glyph=retro::lookup(1,c>=128?extended[c-128]:char32_t(c));
            if(glyph.row)for(int y=0;y<8*scale;y++)for(int x=0;x<8*scale;x++)
                if(glyph.sample(x,y,8*scale,8*scale))point(ix+x,iy+y,color);
            ix+=8*scale;
        }
    }
    std::vector<RipInput> form;
    // Every action has a session-independent nonce to prevent a queued click
    // acting on a replacement region after a redraw, resize or reconnect.
    static uint64_t nextId(){
        static std::atomic<uint64_t> sequence{1};
        return sequence.fetch_add(1,std::memory_order_relaxed);
    }
    static int digit(char c){return c>='0'&&c<='9'?c-'0':c>='A'&&c<='Z'?c-'A'+10:-1;}
    static bool printable(std::string_view s){
        for(unsigned char c:s)if(c<32||c>126)return false;
        return true;
    }
    static bool identifier(std::string_view name){
        if(name.empty()||name.size()>12)return false;
        for(size_t i=0;i<name.size();++i){
            char c=name[i];
            if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(i&&(c=='_'||(c>='0'&&c<='9'))))continue;
            return false;
        }
        return true;
    }
    static std::string upper(std::string_view name){
        std::string result(name);
        for(auto& c:result)if(c>='a'&&c<='z')c-=32;
        return result;
    }
    void define(std::string_view s){
        if(s.size()<7||s.size()>212||!s.starts_with("00")||s[2]<'0'||s[2]>'7'||
           digit(s[3])<0||digit(s[4])<0||!printable(s))return;
        RipInput input;input.required=(s[2]-'0')&2;
        s.remove_prefix(5);
        const auto colon=s.find(':');
        if(colon==s.npos)return;
        auto id=s.substr(0,colon);s.remove_prefix(colon+1);
        auto comma=id.find(',');
        if(comma!=id.npos){
            auto size=id.substr(comma+1);
            if(size.empty()||size.size()>2)return;
            input.width=0;
            for(char c:size){
                if(c<'0'||c>'9')return;
                input.width=input.width*10+c-'0';
            }
            if(input.width<1||input.width>60)return;
            id=id.substr(0,comma);
        }
        if(!identifier(id))return;
        input.name=upper(id);
        if(s.starts_with("?")){
            auto end=s.find('?',1);
            if(end==s.npos||end>121)return;
            input.question=s.substr(1,end-1);
            s.remove_prefix(end+1);
        }
        if(int(s.size())>input.width)return;
        input.value=s;
        for(auto& entry:form)if(entry.name==input.name){entry=std::move(input);return;}
        if(form.size()<32)form.push_back(std::move(input));
    }
    static bool append(std::string& dest,std::string_view part){
        if(part.size()>256-dest.size())return false;
        dest+=part;return true;
    }
    // Only a single layer of group expansion. Untrusted values are appended
    // literally in a later pass, never reinterpreted as controls or variables.
    bool groups(std::string_view command,std::string& expanded)const{
        while(!command.empty()){
            if(command.starts_with("$?")){
                if(command.size()<4||command[3]!='$')return false;
                int group=digit(command[2]);
                if(group<0)return false;
                bool known=false,found=false,mustSelect=false;
                for(auto& c:fields)if(c.kind&&c.group==group){
                    known=true;mustSelect|=c.kind!=2;
                    if(c.checked){
                        if(!append(expanded,c.command))return false;
                        found=true;
                    }
                }
                if(!known||(!found&&mustSelect))return false;
                command.remove_prefix(4);
            }else{
                if(!append(expanded,command.substr(0,1)))return false;
                command.remove_prefix(1);
            }
        }
        return true;
    }
    bool variables(std::string_view text,std::vector<RipInput>& prompts,std::string* output=nullptr)const{
        while(!text.empty()){
            auto start=text.find('$');
            if(output&&!append(*output,text.substr(0,start)))return false;
            if(start==text.npos)break;
            text.remove_prefix(start+1);
            auto end=text.find('$');
            if(end==text.npos||!identifier(text.substr(0,end)))return false;
            auto key=upper(text.substr(0,end));
            auto field=std::find_if(prompts.begin(),prompts.end(),[&](auto& p){return p.name==key;});
            if(output){
                if(field==prompts.end()||!append(*output,field->value))return false;
            }else if(field==prompts.end()){
                if(prompts.size()>=8)return false;
                RipInput info;info.name=key;
                for(auto& item:form)if(item.name==key){info=item;break;}
                if(info.question.empty())info.question="Enter "+key;
                prompts.push_back(std::move(info));
            }
            text.remove_prefix(end+1);
        }
        return true;
    }
    // Compute prompts only after all fields on a line are registered.
    void refreshInputs(){
        for(auto& c:fields)if(!c.kind&&c.command.find('$')!=std::string::npos){
            std::string expanded;
            std::vector<RipInput> next;
            if(!groups(c.command,expanded)||!variables(expanded,next))next.clear();
            if(next!=c.inputs){c.id=nextId();c.inputs=std::move(next);}
        }
    }
    void select(RipRegion& target,bool state){
        if(target.kind!=2&&state)
            for(auto& c:fields)if(c.kind==target.kind&&c.group==target.group)c.checked=false;
        target.checked=state;
        cached.reset();
    }
    bool region(int l,int t,int r,int b,int key,bool enter,bool clear,bool click,std::string_view input,
                int kind=0,int group=0,bool selected=false){
        l=std::max(vx,l+vx);t=std::max(vy,t+vy);
        r=std::min(xmax,r+vx);b=std::min(ymax,b+vy);
        if(fields.size()>=128||l>r||t>b||(!kind&&input.empty())||input.size()>256||!printable(input))return false;
        if(input.starts_with("[")){
            if(input.starts_with("[]"))input.remove_prefix(2);
            else if(input.size()>=4&&input.substr(2,2)==":]"&&digit(input[1])>=0){
                if(!kind)kind=3;
                group=digit(input[1]);
                input.remove_prefix(4);
            }else return false;
        }
        std::string send;
        for(size_t i=0;i<input.size();++i){
            char c=input[i];
            if(c=='^'&&i+1<input.size()){
                char code=input[++i];
                if(!kind&&(code=='M'||code=='m')&&i+1==input.size())c='\r';
                else if(code!='^')return false;
            }
            send+=c;
        }
        RipRegion field{l,t,r,b,key,enter,clear&&!kind,click,std::move(send)};
        field.id=nextId();field.kind=kind;field.group=group;
        fields.push_back(std::move(field));
        if(kind&&selected)select(fields.back(),true);
        return true;
    }
    void buttonStyle(std::string_view s){
        if(s.size()<30)return;
        int n[15];
        for(int i=0;i<15;++i)if((n[i]=read(s,i))<0)return;
        for(int i:{6,7,8,9,10,13})if(n[i]>15)return;
        style={n[0],n[1],n[2],n[3]*1296+n[4],std::min(16,n[5]),n[6],n[7],n[8],n[9],n[10],n[12],n[13],n[11]};
    }
    bool stamp(int x,int y,int mode,const RipIcon& ic){
        return ic.stamp(pixels,vx+x,vy+y,xmax,ymax,mode,budget);
    }
    void missingIcon(int x,int y){
        int before=color;color=15;
        line(x,y,x+9,y);line(x,y+9,x+9,y+9);
        line(x,y,x,y+9);line(x+9,y,x+9,y+9);
        line(x,y,x+9,y+9);color=before;
    }
    void button(std::string_view s,int x,int y,int r,int b){
        int key=read(s,4);
        if(s.size()<12||key<0||s[10]<'0'||s[10]>'3')return;
        int f=style.flags,flags=s[10]-'0';
        int kind=(style.extra&1)?2:(f&16384)?1:0;
        auto iconName=s.substr(12);iconName=iconName.substr(0,iconName.find("<>"));
        const RipIcon* ic=nullptr;
        int imode=0;
        if(f&128){
            ic=icons->find(iconName);
            if(!ic){missingIcon(x,y);return;}
            if(!kind&&(flags&1)&&(f&4096)){
                auto hot=icons->find(iconName,true);
                if(hot&&hot->width==ic->width&&hot->height==ic->height)ic=hot;
                else imode=4;
            }
            r=x+ic->width-1;b=y+ic->height-1;
        }else if(f&1){
            if(clip.empty())return;
            r=x+clipWidth-1;b=y+int(clip.size())/clipWidth-1;
        }else if(style.w&&style.h){r=x+style.w-1;b=y+style.h-1;}
        if(r<x||b<y||x+vx>xmax||y+vy>ymax)return;
        auto args=s.substr(12);
        auto first=args.find("<>");
        std::string_view label,host;
        if(first!=args.npos){
            args.remove_prefix(first+2);
            auto next=args.find("<>");
            label=args.substr(0,next).substr(0,100);
            if(next!=args.npos)host=args.substr(next+2);
        }
        int border=(f&512)?style.bevel:0;
        if(ic&&!stamp(x,y,imode,*ic))return;
        if((f&1024)&&region(x-border,y-border,r+border,b+border,key,flags&2,f&4,f&2,host,kind,style.group,flags&1)){
            if(ic&&(f&4096)){
                auto hot=icons->share(iconName,true);
                if(hot&&hot->width==ic->width&&hot->height==ic->height){
                    fields.back().hot=hot;fields.back().hotX=vx+x;fields.back().hotY=vy+y;
                }else fields.back().invert=true;
            }
        }
        int old=color,oldx=ix,oldy=iy;
        bool xorSaved=xormode;xormode=false;
        bool pressed=(flags&1)&&!kind;
        if(!ic&&(f&1))paste(x,y,0);
        else if(!ic)for(int j=y;j<=std::min(b,ymax-vy)&&budget>0;++j)
            for(int i=x;i<=std::min(r,xmax-vx);++i)point(i,j,style.surface);
        auto rim=[&](int d,bool reverse){
            if(x-d>r+d||y-d>b+d)return;
            int hi=reverse?style.dark:style.light,lo=reverse?style.light:style.dark;
            for(int i=x-d;i<=r+d;++i){point(i,y-d,hi);point(i,b+d,lo);}
            for(int j=y-d;j<=b+d;++j){point(x-d,j,hi);point(r+d,j,lo);}
        };
        for(int i=1;i<=border;++i)rim(i,pressed);
        if(f&16)rim(border+2,true);
        if(f&32768)rim(-1,true);
        if(f&8){rim(-3,true);rim(-4,false);}
        if(f&64){copy(x,y,r,b);style.flags=(f&~(128|256|8|512|64|32768))|1;}
        int h=8*scale,w=int(label.size())*h;
        int left=(x+r+1-w)/2,top=(y+b+1-h)/2;
        switch(style.orient){
            case 0:top=y-border-h-2;break;
            case 1:left=x-border-w-2;break;
            case 3:left=r+border+3;break;
            case 4:top=b+border+3;break;
        }
        if(style.extra&8)left=x+2;
        if(style.extra&16)left=r-w-1;
        if(pressed){++left;++top;}
        if(f&32){ix=left+1;iy=top+1;color=style.bg;text(label);}
        ix=left;iy=top;color=style.fg;text(label);
        if((f&2048)||(style.extra&2)){
            auto upper=[](int c){return c>='a'&&c<='z'?c-32:c;};
            for(size_t j=0;j<label.size();++j)if(upper(label[j])==upper(key)){
                int pos=left+int(j)*h;
                color=style.accent;
                if(f&2048)for(int i=0;i<h;i++)point(pos+i,top+h,color);
                if(style.extra&2){ix=pos;iy=top;text(label.substr(j,1));}
                break;
            }
        }
        color=old;ix=oldx;iy=oldy;xormode=xorSaved;
    }
    // Per-scene pixel storage, isolated from the system clipboard.
    std::vector<uint8_t> clip;
    int clipWidth=0;
    void copy(int x,int y,int r,int b){
        if(x>r||y>b||r+vx>xmax||b+vy>ymax)return;
        budget-=(r-x+1)*(b-y+1);
        if(budget<0)return;
        clipWidth=r-x+1;clip.resize(clipWidth*(b-y+1));
        for(int j=y;j<=b;++j)
            std::copy_n(pixels.begin()+(j+vy)*W+x+vx,clipWidth,clip.begin()+(j-y)*clipWidth);
    }
    void paste(int x,int y,int mode){
        if(clip.empty()||mode<0||mode>4||vx+x+clipWidth>W)return;
        budget-=int(clip.size());
        if(budget<0)return;
        for(int i=0;i<int(clip.size());i++){
            int px=vx+x+i%clipWidth,py=vy+y+i/clipWidth;
            if(px>xmax||py>ymax)continue;
            uint8_t& d=pixels[py*W+px];uint8_t value=clip[i];
            switch(mode){
                case 0:d=value;break;
                case 1:d^=value;break;
                case 2:d|=value;break;
                case 3:d&=value;break;
                case 4:d=value^15;break;
            }
        }
    }
    void interactive(std::string_view s){
        if(s.empty())return;
        char op=s[0];s.remove_prefix(1);
        if(op=='K'){fields.clear();return;}
        if(op=='B'){buttonStyle(s);return;}
        if(op=='D'){define(s);return;}
        if(op=='W'){
            if(s.size()>1&&s[0]=='0'&&int(clip.size())<=budget){
                budget-=int(clip.size());
                icons->store(s.substr(1),clipWidth,clip);
            }
            return;
        }
        if(op=='M'){
            if(s.size()<17||read(s,0)<0)return;
            s.remove_prefix(2);
        }
        int x=read(s,0),y=read(s,1),r=read(s,2),b=read(s,3);
        if(op=='P'&&x>=0&&y>=0){paste(x,y,r);return;}
        if(op=='I'){
            if(s.size()>9&&x>=0&&y>=0&&r>=0&&r<=4&&(s[6]=='0'||s[6]=='1')){
                if(auto ic=icons->find(s.substr(9))){
                    if(stamp(x,y,r,*ic)&&s[6]=='1'){clip=ic->pixels;clipWidth=ic->width;}
                }else missingIcon(x,y);
            }
            return;
        }
        if(std::min({x,y,r,b})<0)return;
        if(op=='C'){copy(x,y,r,b);return;}
        if(op=='M'&&(s[8]=='0'||s[8]=='1')&&(s[9]=='0'||s[9]=='1'))
            region(x,y,r,b,0,false,s[9]=='1',s[8]=='1',s.substr(15));
        if(op=='U')button(s,x,y,r,b);
    }
    void polygon(std::string_view s,int count,bool solid,bool close){
        if(count<2||count>512||int(s.size())<2+4*count)return;
        std::vector<std::pair<int,int>> p;
        for(int i=0;i<count;i++){
            int x=read(s,2*i+1),y=read(s,2*i+2);
            if(x<0||y<0)return;
            p.emplace_back(x,y);
        }
        if(solid){
            std::vector<double> cuts;
            for(int j=0;j<=ymax-vy&&budget>0;++j){
                budget-=count;
                cuts.clear();
                for(int i=0;i<count;++i){
                    auto [x,y]=p[i];auto [r,b]=p[(i+1)%count];
                    if((j<y)!=(j<b))cuts.push_back(x+(j-y)*double(r-x)/(b-y));
                }
                std::sort(cuts.begin(),cuts.end());
                for(size_t i=1;i<cuts.size();i+=2)
                    for(int x=int(std::ceil(cuts[i-1]));x<=cuts[i];++x)paint(x,j);
            }
        }
        if(close)p.push_back(p.front());
        for(size_t i=1;i<p.size();++i)line(p[i-1].first,p[i-1].second,p[i].first,p[i].second);
    }
    void flood(int x,int y,int border){
        if(border>=16||x+vx>xmax||y+vy>ymax)return;
        budget-=W*H/8;
        if(budget<0)return;
        std::vector<bool> visited(W*H);
        std::vector<int> work;
        auto visit=[&](int px,int py){
            if(px<vx||py<vy||px>xmax||py>ymax)return;
            int n=py*W+px;
            if(visited[n]||pixels[n]==border)return;
            visited[n]=true;work.push_back(n);
        };
        visit(x+vx,y+vy);
        while(!work.empty()&&budget>0){
            int n=work.back();work.pop_back();
            int px=n%W,py=n/W;
            paint(px-vx,py-vy);
            visit(px+1,py);visit(px-1,py);visit(px,py+1);visit(px,py-1);
        }
    }
    // The RIP TTY and drawing viewport share an indexed surface. ANSI output
    // overwrites only the addressed cells. Later graphics may cover them.
    struct Window {
        int left=0,top=0,cols=80,rows=43,cw=8,ch=8;
        int x=0,y=0,savedX=0,savedY=0;
        bool enabled=true,wrap=true,pending=false,explicitSize=false,showCursor=false;
    } tty;
    void window(std::string_view s,int x,int y,int r,int b){
        if(s.size()!=10||(s[8]!='0'&&s[8]!='1')||s[9]<'0'||s[9]>'4')return;
        if(s=="0000000000"){tty.enabled=false;tty.explicitSize=true;return;}
        constexpr int widths[]={8,7,8,7,16};
        int cw=widths[s[9]-'0'],ch=s[9]<'2'?8:14;
        if(x>r||y>b||r>=W/cw||b>=H/ch)return;
        if(!tty.enabled||tty.left!=x*cw||tty.top!=y*ch||tty.cols!=r-x+1||tty.rows!=b-y+1||
            tty.cw!=cw||tty.ch!=ch){
            tty={x*cw,y*ch,r-x+1,b-y+1,cw,ch};
        }
        tty.explicitSize=true;
        tty.wrap=s[8]=='1';
    }
    void locate(int x,int y){
        tty.x=std::clamp(x,0,tty.cols-1);
        tty.y=std::clamp(y,0,tty.rows-1);
        tty.pending=false;cached.reset();
    }
    uint8_t* rowAt(int scanline){
        return pixels.data()+(tty.top+scanline)*W+tty.left;
    }
    void wipe(int first,int end,uint8_t bg){
        if(!tty.enabled)return;
        cached.reset();
        for(int i=first;i<end;){
            int x=i%tty.cols,n=std::min(tty.cols-x,end-i);
            for(int j=0;j<tty.ch;j++)
                std::fill_n(rowAt(i/tty.cols*tty.ch+j)+x*tty.cw,n*tty.cw,bg);
            i+=n;
        }
    }
    void shiftRows(int top,int count,bool down,uint8_t bg){
        const int n=std::min(tty.rows-top,count)*tty.ch;
        int begin=top*tty.ch,end=tty.rows*tty.ch;
        for(int i=0;i<end-begin;i++){
            int dst=down?end-1-i:begin+i;
            auto scan=rowAt(dst);
            int src=dst+(down?-n:n);
            if(src>=begin&&src<end)std::copy_n(rowAt(src),tty.cols*tty.cw,scan);
            else std::fill_n(scan,tty.cols*tty.cw,bg);
        }
        cached.reset();
    }
    void advance(uint8_t bg,bool reverse=false){
        int y=tty.y+(reverse?-1:1);
        if((y<0||y>=tty.rows)&&tty.wrap)shiftRows(0,1,reverse,bg);
        locate(tty.x,y);
    }
    static uint8_t egaIndex(uint32_t rgb){
        if(rgb==0xdddddd)return 7;
        constexpr int base[]={0,1,2,3,4,5,20,7,56,57,58,59,60,61,62,63};
        int best=200000;uint8_t match=0;
        for(int i=0;i<16;i++){
            uint32_t value=ega(base[i]);
            auto diff=[&](int shift){
                int d=int((value>>shift)&255)-int((rgb>>shift)&255);return d*d;
            };
            int distance=diff(16)+diff(8)+diff(0);
            if(distance<best){best=distance;match=uint8_t(i);}
        }
        return match;
    }
    void shiftColumns(int count,bool insert,uint8_t bg){
        int width=(tty.cols-tty.x)*tty.cw;
        int n=std::min(tty.cols-tty.x,count)*tty.cw;
        for(int j=0;j<tty.ch;++j){
            auto p=rowAt(tty.y*tty.ch+j)+tty.x*tty.cw;
            if(insert)std::memmove(p+n,p,width-n);
            else std::memmove(p,p+n,width-n);
            std::fill_n(p+(insert?0:width-n),n,bg);
        }
    }
    void command(std::string_view s){
        if(s.empty())return;
        char cmd=s.front();s.remove_prefix(1);
        int x=read(s,0),y=read(s,1),a=read(s,2),b=read(s,3);
        if(cmd=='1'){interactive(s);return;}
        if(cmd=='*'){reset();cmd='E';}
        if(tty.enabled){
            if(cmd=='e'){wipe(0,tty.cols*tty.rows,0);budget-=tty.cols*tty.rows*tty.cw*tty.ch;locate(0,0);}
            if(cmd=='H')locate(0,0);
            if(cmd=='>'){wipe(tty.y*tty.cols+tty.x,(tty.y+1)*tty.cols,0);budget-=tty.cols*tty.cw*tty.ch;tty.pending=false;}
            if(cmd=='g'&&x>=0&&y>=0)locate(x,y);
        }
        if(cmd=='E'){
            for(int j=vy;j<=ymax && budget>0;j++){
                std::fill(pixels.begin()+W*j+vx,pixels.begin()+W*j+xmax+1,0);
                budget-=xmax-vx+1;
            }
        }
        if(cmd=='T')text(s);
        if(cmd=='Q'&&s.size()>=32)for(int i=0;i<16;i++){
            int n=read(s,i);if(n>=0&&n<64)colors[i]=ega(n);
        }
        if(x<0)return;
        if(cmd=='c'&&x<16)color=x;
        if(cmd=='W')xormode=x==1;
        if(y<0)return;
        if(cmd=='a'&&x<16&&y<64)colors[x]=ega(y);
        if(cmd=='S'&&x<12&&y<16){pattern=fills[x];fill=y;}
        if(cmd=='s'){
            Pattern p;
            for(int i=0;i<8;i++){
                int n=read(s,i);if(n<0||n>255)return;
                p[i]=uint8_t(n);
            }
            int n=read(s,8);if(n>=0&&n<16){pattern=p;fill=n;}
        }
        if(cmd=='X')point(x,y,color);
        if(cmd=='m'||cmd=='@'){ix=x;iy=y;if(cmd=='@')text(s.substr(4));}
        if(a<0)return;
        if(cmd=='Y')scale=std::clamp(a,1,8);
        if(cmd=='C')oval(x,y,a,(a*35+24)/48,0,360,false);
        if(cmd=='F')flood(x,y,a);
        if(b<0)return;
        if(cmd=='='&&x<=4&&(b==1||b==3)){
            constexpr int masks[]={65535,0x3333,0x1e3f,0x1f1f};
            dash=x==4?(y*1296+a)&65535:masks[x];thick=b;
        }
        if(cmd=='w')window(s,x,y,a,b);
        if(cmd=='v'&&!x&&!y&&!a&&!b){vx=vy=0;xmax=ymax=-1;}
        if(cmd=='v'&&x<a&&a<W&&y<b&&b<H){vx=x;vy=y;xmax=a;ymax=b;}
        if(cmd=='L')line(x,y,a,b);
        if(cmd=='R'){line(x,y,a,y);line(a,y,a,b);line(a,b,x,b);line(x,b,x,y);}
        if(cmd=='B')for(int j=y;j<=std::min(b,ymax-vy)&&budget>0;j++)
            for(int i=x;i<=std::min(a,xmax-vx);i++)paint(i,j);
        if(cmd=='o')oval(x,y,a,b,0,360,true);
        if(cmd=='p'||cmd=='P'||cmd=='l')polygon(s,x,cmd=='p',cmd!='l');
        int c=read(s,4),d=read(s,5);
        if(cmd=='Z'){
            int e=read(s,6),f=read(s,7),steps=read(s,8);
            if(std::min({c,d,e,f})<0||steps<1)return;
            int px=x,py=y;
            for(int i=1;i<=steps&&budget>0;++i){
                double t=double(i)/steps,u=1-t;
                auto coord=[&](int p,int q,int r,int z){
                    return int(std::round(u*u*u*p+3*u*u*t*q+3*u*t*t*r+t*t*t*z));
                };
                int nx=coord(x,a,c,e),ny=coord(y,b,d,f);
                line(px,py,nx,ny);px=nx;py=ny;
            }
        }
        if(cmd=='A'&&c>=0)oval(x,y,c,(c*35+24)/48,a,b,false);
        if((cmd=='O'||cmd=='V')&&c>=0&&d>=0)oval(x,y,c,d,a,b,false);
    }
public:
    mutable std::shared_ptr<const Image> cached;
    mutable bool cachedCursor=false;
    explicit RipCanvas(std::shared_ptr<RipIcons> library={}):pixels(W*H),
        icons(library?std::move(library):std::make_shared<RipIcons>()){reset();}
    int textX()const{return tty.x;}
    int textY()const{return tty.y;}
    bool explicitWindow()const{return tty.explicitSize;}
    void putChar(char32_t ch,const Cell& pen,bool insert=false){
        if(!tty.enabled)return;
        uint8_t fg=egaIndex(pen.fg),bg=egaIndex(pen.bg);
        if(tty.pending){
            if(!tty.wrap)return;
            tty.x=0;advance(bg);
        }
        if(insert)shiftColumns(1,true,bg);
        auto glyph=retro::lookup(tty.ch==14?2:1,ch);
        for(int y=0;y<tty.ch;++y){
            auto p=rowAt(tty.y*tty.ch+y)+tty.x*tty.cw;
            for(int x=0;x<tty.cw;++x){
                bool ink=(glyph.row&&glyph.sample(x,y,tty.cw,tty.ch))||((pen.attr&2)&&y==tty.ch-1);
                p[x]=ink?fg:bg;
            }
        }
        if(tty.x==tty.cols-1)tty.pending=true;
        else ++tty.x;
        tty.showCursor=true;
        cached.reset();
    }
    bool controlByte(uint8_t c,const Cell& pen,bool newline){
        if(c<8||c>13)return false;
        if(!tty.enabled)return true;
        if(c==8)locate(tty.x-1,tty.y);
        else if(c==9)locate((tty.x/8+1)*8,tty.y);
        else if(c==12){wipe(0,tty.cols*tty.rows,egaIndex(pen.bg));locate(0,0);}
        else if(c==13)locate(0,tty.y);
        else{if(newline)tty.x=0;advance(egaIndex(pen.bg));}
        return true;
    }
    void ttyWrap(bool on){tty.wrap=on;tty.pending=false;}
    bool ansi(char op,int n,int second,const Cell& pen){
        const int k=std::max(n,1),total=tty.rows*tty.cols,pos=tty.y*tty.cols+tty.x;
        const uint8_t bg=egaIndex(pen.bg);
        switch(op){
        case 'H':case 'f':locate(std::max(1,second)-1,k-1);break;
        case 'G':case 96:locate(k-1,tty.y);break;
        case 'd':locate(tty.x,k-1);break;
        case 'A':locate(tty.x,tty.y-k);break;
        case 'B':case 'e':locate(tty.x,tty.y+k);break;
        case 'C':case 'a':locate(tty.x+k,tty.y);break;
        case 'D':locate(tty.x-k,tty.y);break;
        case 'E':locate(0,tty.y+k);break;
        case 'F':locate(0,tty.y-k);break;
        case 'J':case 'K':{
            if(n>2)break;
            int from=op=='J'?0:pos-tty.x,end=op=='J'?total:from+tty.cols;
            wipe(n==0?pos:from,n==1?pos+1:end,bg);
            tty.pending=false;break;
        }
        case 'X':wipe(pos,pos+std::min(tty.cols-tty.x,k),bg);tty.pending=false;break;
        case 'L':case 'M':case 'S':case 'T':
            if(tty.enabled)shiftRows(op=='S'||op=='T'?0:tty.y,k,op=='L'||op=='T',bg);
            if(op=='L'||op=='M')locate(0,tty.y);
            break;
        case '@':case 'P':
            if(tty.enabled)shiftColumns(k,op=='@',bg);
            tty.pending=false;break;
        case 's':tty.savedX=tty.x;tty.savedY=tty.y;break;
        case 'u':locate(tty.savedX,tty.savedY);break;
        default:return false;
        }
        cached.reset();return true;
    }
    void indexLine(bool reverse,const Cell& pen){if(tty.enabled)advance(egaIndex(pen.bg),reverse);}
    auto palette()const{return colors;}
    bool activate(const RipRegion& action,std::string& data){
        data.clear();
        for(auto& c:fields)if(c.id==action.id){
            if(c.command!=action.command||c.reset!=action.reset||action.inputs.size()!=c.inputs.size())return false;
            if(c.kind){
                select(c,c.kind==2?!c.checked:true);
                refreshInputs();
                return true;
            }
            std::string expanded;
            if(!groups(c.command,expanded))return false;
            std::vector<RipInput> prompts;
            if(!variables(expanded,prompts)||prompts!=c.inputs)return false;
            for(size_t i=0;i<prompts.size();++i){
                auto& field=prompts[i];
                const auto& value=action.inputs[i].value;
                if(field.name!=action.inputs[i].name||value.size()>size_t(field.width)||!printable(value)||
                   (field.required&&value.find_first_not_of(' ')==std::string::npos))return false;
                field.value=value;
            }
            std::string result;
            if(!variables(expanded,prompts,&result)||result.empty())return false;
            data=std::move(result);
            return true;
        }
        return false;
    }
    const std::vector<RipRegion>& regions()const{return fields;}
    void run(std::string_view s){
        if(s.size()>32768)return;
        budget=2000000;
        cached.reset();
        std::string cmd;
        bool quoted=false;
        for(char c:s){
            if(quoted){cmd+=c;quoted=false;}
            else if(c=='\\')quoted=true;
            else if(c=='|'){
                command(cmd);cmd.clear();
                if(budget<=0)break;
            }else cmd+=c;
        }
        if(budget>0)command(cmd);
        refreshInputs();
    }
    std::shared_ptr<const Image> render(int cols,int rows,bool cursor=false)const{
        if(cursor!=cachedCursor){cached.reset();cachedCursor=cursor;}
        if(cached&&cached->cols==cols&&cached->rows==rows)return cached;
        auto im=std::make_shared<Image>();
        im->w=W;im->h=H;im->cols=cols;im->rows=rows;im->pixels.resize(W*H);
        for(size_t i=0;i<pixels.size();i++)im->pixels[i]=colors[pixels[i]];
        for(const auto& c:fields)if(c.kind&&c.checked){
            if(c.hot)c.hot->stampHeld(im->pixels,c.hotX,c.hotY,colors,c.right,c.bottom);
            else for(int y=c.top;y<=c.bottom;++y)for(int x=c.left;x<=c.right;++x)
                im->pixels[y*W+x]^=0xffffff;
        }
        if(cursor&&tty.enabled&&tty.showCursor&&!tty.pending){
            int pos=(tty.top+(tty.y+1)*tty.ch-1)*W+tty.left+tty.x*tty.cw;
            for(int x=0;x<tty.cw;++x)im->pixels[pos+x]^=0xffffff;
        }
        cached=im;return im;
    }
};
}
