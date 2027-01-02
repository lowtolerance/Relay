#include "terminal.hpp"
#include "store.hpp"
#include "indexed.hpp"
#include "rbi_receiver.hpp"
#include "inline_graphics.hpp"
#include "ripscrip.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <utility>
#include <zlib.h>

namespace relay {
namespace {
using namespace std::literals;
using Clock = std::chrono::steady_clock;
constexpr char32_t cp437[] =
    U"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»"
    U"░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
    U"αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";
static_assert(std::size(cp437) == 129);
constexpr char32_t lineDrawing[] = U"◆▒␉␌␍␊°±␤␋┘┐┌└┼⎺⎻─⎼⎽├┤┴┬│≤≥π≠£·";
static_assert(std::size(lineDrawing)==32);

// The 12 Latin NRCS share all but these ASCII positions. Keep the
// single-byte SCS designators in the cursor so DECSC/DECRC restore them.
constexpr char32_t decChar(char g,uint8_t ch,bool national) {
    if(g=='0'&&ch>=95&&ch<=126)return ch==95?U' ':lineDrawing[ch-96];
    if(g=='A'&&ch=='#')return U'£';
    if(g=='L')return ch+128; // ISO Latin-1 supplemental (96 positions)
    if(g=='<'){ // DEC supplemental graphics (94 positions)
        switch(ch){
        case 0x28:return U'¤';
        case 0x57:return U'Œ'; case 0x77:return U'œ';
        case 0x5d:return U'Ÿ'; case 0x7d:return U'ÿ';
        case 0x20:case 0x24:case 0x26:case 0x2c:case 0x2d:case 0x2e:case 0x2f:
        case 0x34:case 0x38:case 0x3e:case 0x50:case 0x5e:case 0x70:case 0x7e:case 0x7f:
            return U' ';
        default:return ch+128;
        }
    }
    if(!national)return ch;
    constexpr auto keys="#@[\\]^_`{|}~"sv;
    auto idx=keys.find(char(ch));if(idx==keys.npos)return ch;
    switch(g){
    case '4':return U"£¾ĳ½|^_`¨ƒ¼´"[idx];
    case 'C':case '5':return U"#@ÄÖÅÜ_éäöåü"[idx];
    case 'R':case 'f':return U"£à°ç§^_`éùè¨"[idx];
    case 'Q':case '9':return U"#àâçêî_ôéùèû"[idx];
    case 'K':return U"#§ÄÖÜ^_`äöüß"[idx];
    case 'Y':return U"£§°çé^_ùàòèì"[idx];
    case 'E':case '6':case '\x60':return U"#@ÆØÅ^_`æøå~"[idx];
    case 'P':return U"#@ÃÇÕ^_`ãçõ~"[idx]; // ESC ( % 6
    case 'Z':return U"£§¡Ñ¿^_`°ñç~"[idx];
    case 'H':case '7':return U"#ÉÄÖÅÜ_éäöåü"[idx];
    case '=':return U"ùàéçêîèôäöüû"[idx];
    default:return ch;
    }
}

constexpr auto makePalette() {
    std::array<uint32_t,256> colors = {
        0,0xaa0000,0xaa00,0xaa5500,0xaa,0xaa00aa,0xaaaa,0xaaaaaa,
        0x555555,0xff5555,0x55ff55,0xffff55,0x5555ff,0xff55ff,0x55ffff,0xffffff
    };
    constexpr int level[] = {0,95,135,175,215,255};
    for (int i=0;i<216;i++)
        colors[16+i]=(level[i/36]<<16)|(level[i/6%6]<<8)|level[i%6];
    for (int i=0;i<24;i++) colors[232+i]=(8+i*10)*0x10101;
    return colors;
}
constexpr auto palette = makePalette();
constexpr uint32_t rgbTag = 1u<<24;
constexpr uint32_t defaultFG = rgbTag | 0xdddddd;
constexpr uint32_t defaultBG = rgbTag;
constexpr uint32_t value(uint32_t c) {
    return (c&rgbTag) ? c&0xffffff : palette[c];
}

// Match TAF's cell widths for commonly used Unicode and East Asian text.
// Combining code points don't occupy a cell in the single-scalar grid.
inline int charWidth(char32_t c) {
    if (c<0x300) return c<0x7f || c>=0xa0;
    if ((c>=0x300 && c<=0x36f) || (c>=0x1ab0 && c<=0x1aff) ||
        (c>=0x1dc0 && c<=0x1dff)||(c>=0x20d0 && c<=0x20ff)||(c>=0xfe20 && c<=0xfe2f)|| (c>=0x200b && c<=0x200d) ||
        (c>=0xfe00 && c<=0xfe0f) || (c>=0x1f3fb && c<=0x1f3ff) ||
        (c>=0xe0020 && c<=0xe007f)) return 0;
    if (c<0x1100 || (c>=0x2500 && c<=0x25fc) || (c>=0x2800 && c<=0x28ff)) return 1;
    static constexpr uint32_t ranges[][2] = {
        {0x1100,0x115f},{0x231a,0x231b},{0x2329,0x232a},{0x23e9,0x23ec},
        {0x23f0,0x23f0},{0x23f3,0x23f3},{0x25fd,0x25fe},{0x2614,0x2615},
        {0x2648,0x2653},{0x267f,0x267f},{0x2693,0x2693},{0x26a1,0x26a1},
        {0x26aa,0x26ab},{0x26bd,0x26be},{0x26c4,0x26c5},{0x26ce,0x26ce},
        {0x26d4,0x26d4},{0x26ea,0x26ea},{0x26f2,0x26f3},{0x26f5,0x26f5},
        {0x26fa,0x26fa},{0x26fd,0x26fd},{0x2705,0x2705},{0x270a,0x270b},
        {0x2728,0x2728},{0x274c,0x274c},{0x274e,0x274e},{0x2753,0x2755},
        {0x2757,0x2757},{0x2795,0x2797},{0x27b0,0x27b0},{0x27bf,0x27bf},
        {0x2b1b,0x2b1c},{0x2b50,0x2b50},{0x2b55,0x2b55},{0x2e80,0x303e},
        {0x3041,0x33ff},{0x3400,0x4dbf},{0x4e00,0x9fff},{0xa000,0xa4cf},
        {0xac00,0xd7a3},{0xf900,0xfaff},{0xfe30,0xfe4f},{0xff00,0xff60},
        {0xffe0,0xffe6},{0x1f004,0x1f004},{0x1f0cf,0x1f0cf},{0x1f18e,0x1f18e},
        {0x1f191,0x1f19a},{0x1f200,0x1f251},{0x1f300,0x1f64f},{0x1f680,0x1f6ff},
        {0x1f7e0,0x1f7eb},{0x1f90c,0x1f9ff},{0x1fa70,0x1faff},{0x20000,0x3fffd}
    };
    auto p=std::lower_bound(std::begin(ranges),std::end(ranges),c,
        [](const auto& r,char32_t v){ return r[1]<v; });
    return p!=std::end(ranges) && (*p)[0]<=c ? 2 : 1;
}

struct Style {
    uint32_t fg=defaultFG,bg=defaultBG;
    uint16_t attr=0;
    bool reverse=false, invisible=false, brightBG=false;
    Cell pen(bool classic) const {
        uint32_t f=value((attr&1) && classic && fg<8 ? fg+8 : fg);
        uint32_t b=value(brightBG && classic && bg<8 ? bg+8 : bg);
        if (reverse) std::swap(f,b);
        return {U' ',invisible?b:f,b,attr};
    }
};
struct Cursor {
    int x=0,y=0;
    Style style;
    bool wrapPending=false, origin=false;
    char graphics[4]={};
    int charset=0, high=2;
    bool protect=false;
};
struct Row {
    std::vector<Cell> data;
    uint64_t revision=0;
    // DEC rows keep logical characters. Only the snapshot expands them.
    int sizeCode=5; // DECDHL 3/4, DECSWL 5, DECDWL 6
    int columns() const {
        return sizeCode==5?int(data.size()):std::max(1,int(data.size())/2);
    }
};
struct Grid {
    std::vector<Row> lines;
    Cursor pos, saved;
    int top=0,bottom=0;
    bool wrap=true,insert=false;
};

// A short bounded parser avoids allocating parameter lists for each SGR.
struct Parameters {
    int a[48];
    int count=1;
    char prefix=0, intermediate=0;
    bool valid=true, colon=false;
    explicit Parameters(std::string_view s) {
        if (!s.empty() && s.front()>='<' && s.front()<='?') {
            prefix=s.front(); s.remove_prefix(1);
        }
        if (!s.empty() && s.back()>=0x20 && s.back()<=0x2f) {
            intermediate=s.back(); s.remove_suffix(1);
        }
        a[0]=0;
        for (char c:s) {
            if (c>='0' && c<='9') {
                int &v=a[count-1];
                if (v<100000) v=10*v+(c-'0');
            } else if ((c==';' || c==':') && count<48) {
                colon|=c==':';
                a[count++]=0;
            } else { valid=false; return; }
        }
    }
    int orDefault(int i,int d=1) const {
        return i<count && a[i] ? a[i]:d;
    }
};

// Direct, in-band RGB graphics only. Never open a file, shared memory
// object or URL from a terminal sequence. Bound both decoded and queued data.
struct KittyHeader {
    char action=0, deletion='a', medium='d', compression=0;
    uint32_t id=0, w=0,h=0,cols=0,rows=0,format=32,quiet=0,more=0;
    bool parse(std::string_view fields) {
        if (fields.empty() || fields.size()>384) return false;
        uint64_t seen=0;
        while (!fields.empty()) {
            const size_t comma=fields.find(',');
            auto pair=fields.substr(0,comma);
            if (pair.size()<3 || pair.size()>12 || pair[1]!='=') return false;
            const char key=pair[0];
            if (key<'A' || key>'z') return false;
            const uint64_t mask=uint64_t(1)<<(key-'A');
            if (seen&mask) return false;
            seen|=mask;
            const auto v=pair.substr(2);
            if (key=='a'||key=='d'||key=='t'||key=='o') {
                if (v.size()!=1) return false;
                if (key=='a') action=v[0];
                if (key=='d') deletion=v[0];
                if (key=='t') medium=v[0];
                if (key=='o') compression=v[0];
            } else {
                uint64_t number=0;
                for (char c:v) {
                    if (c<'0' || c>'9') return false;
                    number=number*10+(c-'0');
                }
                if (number>0xffffffffu) return false;
                const uint32_t n=static_cast<uint32_t>(number);
                switch(key){
                case 'i': id=n; break;
                case 's': w=n; break;
                case 'v': h=n; break;
                case 'c': cols=n; break;
                case 'r': rows=n; break;
                case 'f': format=n; break;
                case 'q': quiet=n; break;
                case 'm': more=n; break;
                case 'p': case 'C': break;
                default: return false;
                }
            }
            if (comma==std::string_view::npos) break;
            fields.remove_prefix(comma+1);
        }
        return more<=1 && quiet<=2;
    }
};
constexpr auto makeBase64() {
    std::array<uint8_t,256> result{};
    result.fill(0xff);
    constexpr auto alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"sv;
    for (size_t i=0;i<alphabet.size();i++) result[uint8_t(alphabet[i])]=uint8_t(i);
    return result;
}
constexpr auto base64=makeBase64();
bool decode(std::string_view s,bool last,std::vector<uint8_t>& out,size_t bound=786432) {
    if (s.empty() || s.size()>4096 || (s.size()&3)) return false;
    const size_t padding=(s.back()=='=')+(s[s.size()-2]=='=');
    if (padding && (!last || s.back()!='=')) return false;
    const size_t offset=out.size(),end=offset+(s.size()/4)*3;
    if (end>bound) return false;
    out.resize(end);
    auto dst=out.data()+offset;
    const auto src=reinterpret_cast<const uint8_t*>(s.data());
    for (size_t i=0;i<s.size();i+=4) {
        const uint32_t a=base64[src[i]], b=base64[src[i+1]];
        const uint32_t c=padding==2 && i+4==s.size()?0:base64[src[i+2]];
        const uint32_t d=padding && i+4==s.size()?0:base64[src[i+3]];
        if ((a|b|c|d)>63) return false;
        const uint32_t v=(a<<18)|(b<<12)|(c<<6)|d;
        *dst++=uint8_t(v>>16); *dst++=uint8_t(v>>8); *dst++=uint8_t(v);
    }
    out.resize(end-padding);
    return true;
}
} // anonymous namespace

struct Terminal::Impl {
    Options opts;
    Sender send,audio;
    rbi::Receiver scene;
    store::Receiver replica;
    std::shared_ptr<std::vector<std::string>> links;
    size_t linkBytes=0;
    uint16_t activeLink=0;
    std::unique_ptr<RipCanvas> rip;
    bool lower=false,escaped=false,sixelFixed=false,musicM=false,ripContinuation=false,ripDisabled=false,ripCR=false;
    bool ripStart=true;
    uint8_t ripPrefix='!';
    int musicMode=1,singleShift=-1,level=0;
    bool reverseScreen=false,national=false,c1Replies=false,scs96=false,scsPercent=false;
    std::function<void()> bell;
    Modes modes;
    std::array<int,16> flags{};
    int depth=0;
    Clock::time_point syncUntil{};
    bool cursor=true;
    Grid grid,parked;
    bool alternate=false;
    uint64_t serial;
    std::deque<Row> history;
    std::vector<std::shared_ptr<const Image>> images;
    std::vector<uint8_t> body, expanded;
    KittyHeader header;
    unsigned parts=0;
    enum class State { ground, esc, csi, charset, apc, apcEsc, ignore, ignoreEsc, message, messageEsc, music, bang, ripLine, ripEnd, ripDiscard };
    State state=State::ground;
    int charsetTarget=0;
    bool osc=false;
    std::string control;
    int utfRemaining=0;
    char32_t point=0,minimum=0,last=0;
    Cell pen;
    bool classic;
    std::array<bool,1024> tabs{};

    explicit Impl(Options opt,Sender fn):opts(opt),send(std::move(fn)),classic(opt.cp437||opt.colors==16) {
        // Distinct generations keep a pooled Frame safe across reconnections.
        static std::atomic<uint64_t> next{1};
        serial=next.fetch_add(1, std::memory_order_relaxed)<<44;
        if(opts.rip&&!opts.ripIcons)opts.ripIcons=std::make_shared<RipIcons>();
        opts.cols=opts.rows=0;
        resize(opt.cols,opt.rows,opt.cellWidth,opt.cellHeight);
        level=opts.dec;resetTabs(); updatePen(); lower=opts.petText; setupLegacy();
        control.reserve(128);
        body.reserve(8192);
    }
    void answer(std::string_view s) const {
        if(!send)return;
        if(!c1Replies||national||level<2||(!s.starts_with("\033[")&&!s.starts_with("\033P")))return send(s);
        std::string packet(1,char(s[1]+0x40));
        s.remove_prefix(2);
        if(s.ends_with("\033\\")){s.remove_suffix(2);packet+=s;packet+=char(0x9c);}
        else packet+=s;
        send(packet);
    }
    void primaryDA() {
        if(opts.cterm){answer("\033[=67;84;101;114;109;1;329c");return;}
        if(level==1)answer("\033[?1;2c");
        else if(level==3)answer("\033[?63;1;2;6;8;9;15;18;21;22c");
        else if(level==2)answer("\033[?62;1;2;6;8;9;15;22c");
        else answer(opts.graphics||opts.sixel?"\033[?62;4;22c":"\033[?62;22c");
    }
    void updatePen() {
        pen=grid.pos.style.pen(classic);
        if(grid.pos.protect)pen.attr|=64;
        if(activeLink){pen.link=activeLink;pen.attr|=2;}
    }
    Cell blank() const {return {U' ',pen.fg,pen.bg,0};}
    void resetTabs() {for (int i=0;i<1024;i++) tabs[i]=i>0 && i%8==0;}
    void initGrid(Grid& g) {
        g=Grid{};
        g.bottom=opts.rows-1;
        g.lines.resize(opts.rows);
        for(auto& row:g.lines) {
            row.data.resize(opts.cols);
            row.revision=++serial;
        }
    }
    void retireScene() {
        scene.reset();
        std::erase_if(images, [](const auto& img) { return bool(img->rbi); });
    }
    void clearImages() {scene.reset();rip.reset();images.clear(); parts=0; body.clear();}
    void reset() {
        replica.reset();
        initGrid(grid); parked=Grid{}; alternate=false;ripDisabled=false;ripStart=true;
        cursor=true; modes={}; depth=0; syncUntil={};
        activeLink=0;links.reset();linkBytes=0;musicMode=1;sixelFixed=false;singleShift=-1;level=opts.dec;reverseScreen=national=c1Replies=false;
        history.clear(); historyCells=0; clearImages(); resetTabs(); updatePen(); last=0;
    }
    void resize(int cols,int rows,int cw,int ch) {
        cols=std::clamp(cols,1,1024);
        rows=std::clamp(rows,1,512);
        opts.cellWidth=std::clamp(cw,1,512);
        opts.cellHeight=std::clamp(ch,1,512);
        if (cols==opts.cols && rows==opts.rows) return;
        opts.cols=cols; opts.rows=rows;
        auto resizeOne=[&](Grid& g) {
            g.lines.resize(rows);
            for(auto& line:g.lines) {
                line.data.resize(cols);
                if(line.sizeCode!=5)std::fill(line.data.begin()+line.columns(),line.data.end(),Cell{});
                if(line.data.back().attr&16) line.data.back()={};
                line.revision=++serial;
            }
            for(Cursor *p:{&g.pos,&g.saved}) {
                p->y=std::min(p->y,rows-1); p->x=std::min(p->x,g.lines[p->y].columns()-1);
                p->wrapPending=false;
            }
            g.top=0;g.bottom=rows-1;
        };
        resizeOne(grid); if (alternate) resizeOne(parked);
        clearImages();
    }
    void setAlternate(bool on) {
        if (alternate==on) return;
        if (on) {parked=std::move(grid); initGrid(grid);}
        else {grid=std::move(parked); parked=Grid{};}
        alternate=on;
        for (auto& line:grid.lines) line.revision=++serial;
        clearImages(); updatePen();
    }
    void home() {
        auto& p=grid.pos;
        p.x=0; p.y=p.origin?grid.top:0; p.wrapPending=false;
    }
    void move(int x,int y) {
        auto& p=grid.pos;
        p.y=std::clamp(y,p.origin?grid.top:0,p.origin?grid.bottom:opts.rows-1);
        p.x=std::clamp(x,0,columns()-1);
        p.wrapPending=false;
    }
    int columns() const {return grid.lines[grid.pos.y].columns();}
    int physicalX() const {return grid.pos.x*(grid.lines[grid.pos.y].sizeCode==5?1:2);}
    void restoreCursor() {
        auto& p=grid.pos;
        p=grid.saved;
        if(p.origin)p.y=std::clamp(p.y,grid.top,grid.bottom);
        p.x=std::min(p.x,columns()-1);
        p.wrapPending=p.wrapPending&&grid.wrap&&p.x==columns()-1;
        singleShift=-1;
        updatePen();
    }
    void lineSize(int code) {
        auto& p=grid.pos;
        auto& line=grid.lines[p.y];
        line.sizeCode=code;
        if(code!=5)erase(p.y,columns(),opts.cols);
        line.revision=++serial;
        move(p.x,p.y);
    }
    void clearRow(int y) {
        grid.lines[y].sizeCode=5;
        erase(y,0,opts.cols);
    }
    void erase(int y,int begin,int end) {
        auto& line=grid.lines[y];
        if (begin>=end) return;
        if (begin>0 && line.data[begin].attr&32) begin--;
        if (end<opts.cols && line.data[end].attr&32) end++;
        std::fill(line.data.begin()+begin,line.data.begin()+end,blank());
        line.revision=++serial;
    }
    void selective(bool full,int mode){
        auto &p=grid.pos;p.wrapPending=false;
        if(mode<0||mode>2)return;
        for(int y=full&&mode!=0?0:p.y;y<=(full&&mode!=1?opts.rows-1:p.y);y++){
            auto& r=grid.lines[y];
            int a=y==p.y&&mode==0?p.x:0, b=y==p.y&&mode==1?p.x+1:opts.cols;
            if(a>0&&(r.data[a].attr&32))a--;
            if(b<opts.cols&&(r.data[b].attr&32))b++;
            for(int x=a;x<b;x++)if(!(r.data[x].attr&64))r.data[x]=blank();
            r.revision=++serial;
        }
    }
    void changeChars(int count,bool insert) {
        const auto& p=grid.pos;
        auto& line=grid.lines[p.y];
        const int n=std::min(count,line.columns()-p.x);
        Cell* a=line.data.data()+p.x;
        Cell* end=line.data.data()+line.columns();
        if (p.x && (a->attr&32)) a[-1]=*a=blank();
        if (insert) {
            std::memmove(a+n,a,(end-a-n)*sizeof(Cell));
            std::fill_n(a,n,blank());
            if(end[-1].attr&16) end[-1]=blank();
        } else {
            std::memmove(a,a+n,(end-a-n)*sizeof(Cell));
            std::fill(end-n,end,blank());
            if(a->attr&32) *a=blank();
        }
        line.revision=++serial;
    }
    void scroll(int top,int bottom,int count,bool down,bool remember) {
        const int n=std::min(count,bottom-top+1);
        auto first=grid.lines.begin()+top,lastRow=grid.lines.begin()+bottom+1;
        if (down) std::rotate(first,lastRow-n,lastRow);
        else std::rotate(first,first+n,lastRow);
        for(auto it=down?first:lastRow-n; it!=(down?first+n:lastRow); ++it) {
            if (remember && !alternate && !down && top==0 && bottom==opts.rows-1) {
                // Cap stored history by both row count and exact cell capacity.
                history.emplace_back(std::move(*it));
                historyCells+=history.back().data.capacity();
                while(history.size()>8192 || historyCells>1048576) {
                    historyCells-=history.front().data.capacity();
                    *it=std::move(history.front());
                    history.pop_front();
                }
            }
            it->data.assign(opts.cols,blank());
            it->sizeCode=5;
            it->revision=++serial;
        }
        grid.pos.x=std::min(grid.pos.x,columns()-1);
        if(!images.empty()) {scene.reset(); images.clear();}
    }
    size_t historyCells=0;
    void lineFeed(bool reverse=false) {
        auto& p=grid.pos;
        p.wrapPending=false;
        if(p.y==(reverse ? grid.top:grid.bottom))
            scroll(grid.top,grid.bottom,1,reverse,true);
        else move(p.x,p.y+(reverse?-1:1));
    }
    void tab(int n, bool back) {
        auto& p=grid.pos;
        p.wrapPending=false;
        if (back) while (p.x>0 && n>0) {if(tabs[--p.x])n--;}
        else while(p.x<columns()-1 && n>0) {if(tabs[++p.x])n--;}
    }
    void put(char32_t ch) {
        if(opts.rip)ripStart=false;
        if(rip){rip->putChar(ch,pen,grid.insert);last=ch;return;}
        int width=opts.cp437||opts.legacy||level?1:charWidth(ch);
        if(!width){
            if(ch<0x300||ch==0x200b)return;
            auto& row=grid.lines[grid.pos.y];
            int x=grid.pos.x-(grid.pos.wrapPending?0:1);
            if(x<0)return;
            if(x>0&&(row.data[x].attr&32))x--;
            for(auto& m:row.data[x].mark)if(!m){m=ch;row.revision=++serial;break;}
            return;
        }
        auto& p=grid.pos;
        if (width>columns()) {width=1;ch=U'\ufffd';}
        if (p.wrapPending || p.x+width>columns()) {
            if (grid.wrap) {p.x=0;lineFeed();}
            else if (width==2) {width=1;ch=U'\ufffd';}
        }
        if (grid.insert) changeChars(width,true);
        auto& line=grid.lines[p.y];
        auto* dst=line.data.data()+p.x;
        Cell c=pen; c.ch=ch;
        if(width==2)c.attr|=16;
        if (!(*dst==c) || width==2) {
            if ((dst->attr&32) && p.x) dst[-1]=blank();
            if (p.x+width<opts.cols && (dst[width].attr&32)) dst[width]=blank();
            *dst=c;
            if(width==2){dst[1]=pen;dst[1].attr|=32;}
            line.revision=++serial;
        }
        p.x+=width;
        p.wrapPending=p.x==line.columns() && grid.wrap;
        if (p.x==line.columns()) p.x--;
        last=ch;
    }


    void rendition(const Parameters& params) {
        auto& style=grid.pos.style;
        const auto a=params.a;
        for(int i=0;i<params.count;i++){
            const int n=a[i];
            switch(n) {
            case 0: style=Style{}; break;
            case 1: style.attr|=1; break;
            case 3: style.attr|=4; break;
            case 4: style.attr|=2; break;
            case 5: case 6: style.brightBG=true; break;
            case 7: style.reverse=true; break;
            case 8: style.invisible=true; break;
            case 9: style.attr|=8; break;
            case 22: style.attr&=~1; break;
            case 23: style.attr&=~4; break;
            case 24: style.attr&=~2; break;
            case 25: style.brightBG=false; break;
            case 27: style.reverse=false; break;
            case 28: style.invisible=false; break;
            case 29: style.attr&=~8; break;
            case 39: style.fg=defaultFG;break;
            case 49: style.bg=defaultBG;break;
            case 38: case 48: case 58: {
                if(++i>=params.count)break;
                uint32_t unused=0;
                auto& code=n==38?style.fg:n==48?style.bg:unused;
                if(a[i]==5 && i+1<params.count) {
                    ++i;
                    if(a[i]<256)code=a[i];
                } else if(a[i]==2 && i+3<params.count) {
                    if(params.colon && i+4<params.count && !a[i+1])i++;
                    if((a[i+1]|a[i+2]|a[i+3])<256)
                        code=rgbTag|(a[i+1]<<16)|(a[i+2]<<8)|a[i+3];
                    i+=3;
                }
                break;
            }
            default:
                if(n>=30 && n<=37) style.fg=n-30;
                else if(n>=40 && n<=47) style.bg=n-40;
                else if(n>=90 && n<=97) style.fg=n-90+8;
                else if(n>=100 && n<=107) style.bg=n-100+8;
            }
        }
        updatePen();
    }

    int modeStatus(int n) const {
        bool status;
        switch(n) {
        case 1: status=modes.appCursor;break;
        case 5: status=reverseScreen;break;
        case 6: status=grid.pos.origin;break;
        case 7: status=grid.wrap;break;
        case 25: status=cursor;break;
        case 42: if(level<2)return 0;status=national;break;
        case 66: status=modes.appKeypad;break;
        case 80: status=sixelFixed;break;
        case 47: case 1047: case 1049: status=alternate;break;
        case 1000: case 1002: case 1003: status=modes.mouse==n;break;
        case 1004: status=modes.focus;break;
        case 1006: status=modes.sgr;break;
        case 1016: status=modes.pixel;break;
        case 2004: status=modes.bracketed;break;
        case 2026: status=syncUntil>Clock::now();break;
        default: return 0;
        }
        return status?1:2;
    }
    void setMode(int n,bool on) {
        switch(n) {
        case 1: modes.appCursor=on;break;
        case 5:
            if(on!=reverseScreen){
                reverseScreen=on;
                for(auto &line:grid.lines)line.revision=++serial;
                for(auto &line:history)line.revision=++serial;
            }
            break;
        case 6: grid.pos.origin=on; home(); break;
        case 7: if(rip)rip->ttyWrap(on);grid.wrap=on;grid.pos.wrapPending=false;break;
        case 25: cursor=on;break;
        case 42:
            if(level>=2&&national!=on){
                national=on;
                resetCharsets();
            }
            break;
        case 66: modes.appKeypad=on;break;
        case 80: sixelFixed=on;break;
        case 47: case 1047: case 1049: setAlternate(on);break;
        case 1048:
            if(on) grid.saved=grid.pos;
            else {restoreCursor();}
            break;
        case 1000: case 1002: case 1003:
            if(on)modes.mouse=n;
            else if(modes.mouse==n)modes.mouse=0;
            break;
        case 1004: modes.focus=on;break;
        case 1006: modes.sgr=on;break;
        case 1016: modes.pixel=on;break;
        case 2004: modes.bracketed=on;break;
        case 2026: {
            if(!on)syncUntil={};
            else if(auto now=Clock::now(); now>=syncUntil)
                syncUntil=now+std::chrono::milliseconds(150);
            break;
        }
        }
    }
    void resetCharsets(){
        auto& p=grid.pos;
        p.charset=0;p.high=2;singleShift=-1;
        std::fill_n(p.graphics,4,0);
    }
    void softReset(){
        auto& p=grid.pos;
        activeLink=0;p.protect=false;p.style=Style{};
        national=false;resetCharsets();updatePen();
        p.origin=grid.insert=p.wrapPending=false;
        grid.saved=Cursor{};
        cursor=grid.wrap=true;grid.top=0;grid.bottom=opts.rows-1;
        modes={};depth=0;syncUntil={};clearImages();
    }
    void reportTabs() const {
        std::string report="\033P2$u";
        bool first=true;
        for(int x=0;x<opts.cols;x++)if(tabs[x]){
            if(!first)report+='/';
            report+=std::to_string(x+1);
            first=false;
        }
        answer(report+"\033\\");
    }
    void restoreTabs(std::string_view text) {
        // Validate the entire presentation state before replacing the stops.
        std::array<bool,1024> next{};
        while(!text.empty()){
            int n=0;
            while(!text.empty()&&text.front()>='0'&&text.front()<='9'){
                n=n*10+text.front()-'0';
                if(n>opts.cols)return;
                text.remove_prefix(1);
            }
            if(!n)return;
            next[n-1]=true;
            if(!text.empty()){
                if(text.front()!='/'||text.size()==1)return;
                text.remove_prefix(1);
            }
        }
        tabs=next;
    }
    void csi(char op) {
        const Parameters args(control);
        if(!args.valid) return;
        const int n=args.a[0], k=args.orDefault(0);
        auto& p=grid.pos;
        if(!level && !args.prefix && !args.intermediate && control.empty() &&
           (op=='|'||(op=='N'&&musicMode>=1)||(op=='M'&&musicMode==2))){
            state=State::music;musicM=op=='M';return;
        }
        if(args.intermediate) {
            if(level==3&&!args.prefix&&args.intermediate=='$'&&op=='w'&&n==2){
                reportTabs();
            }else if(!args.prefix&&args.intermediate=='"'&&op=='q'){
                if(n<=2){grid.pos.protect=n==1;updatePen();}
            }else if(!args.prefix&&args.intermediate=='"'&&op=='p'&&n>=61&&n<=63&&opts.dec){
                if(args.orDefault(1,0)>2)return;
                softReset();level=std::min(n-60,opts.dec);
                c1Replies=level>=2&&args.orDefault(1,0)!=1;
            }else if(args.prefix=='?' && args.intermediate=='$' && op=='p')
                answer("\x1b[?"+std::to_string(n)+";"+std::to_string(modeStatus(n))+"$y");
            else if(!args.prefix&&args.intermediate=='$'&&op=='p'){
                int result=n==4?(grid.insert?1:2):n==20?(modes.newline?1:2):0;
                answer("\033["+std::to_string(n)+";"+std::to_string(result)+"$y");
            }
            else if(!args.prefix && args.intermediate=='!'  && op=='p'){
                softReset();
            }
            return;
        }
        if(rip&&op=='n'&&n==6&&(!args.prefix||args.prefix=='?')){
            answer(std::string(args.prefix?"\033[?":"\033[")+std::to_string(1+rip->textY())+";"+std::to_string(1+rip->textX())+"R");
            return;
        }
        switch(args.prefix) {
        case '?':
            if(op=='l'||op=='h') {
                for(int i=0;i<args.count;i++)setMode(args.a[i],op=='h');
            } else if(op=='J'||op=='K')selective(op=='J',n);
            else if(op=='u') answer("\x1b[?"+std::to_string(modes.kitty)+"u");
            else if(op=='n'&&n==15)answer("\033[?13n");
            else if(op=='n'&&n==25)answer("\033[?21n");
            else if(op=='n'&&n==26)answer(level==2?"\033[?27;1n":"\033[?27;1;0;0n");
            else if(op=='n'&&n==6)
                answer("\x1b[?"+std::to_string(p.y+1-(p.origin?grid.top:0))+";"+std::to_string(p.x+1)+"R");
            return;
        case '>':
            if(op=='c'&&!n&&level!=1)answer(level==2?"\033[>1;0;0c":"\033[>24;0;0c");
            else if(op=='q' && opts.graphics && !classic && !level && scene.decoder)
                answer("\x1bP>|TAF Relay Native IDX1 RBI1 MESH1 RGB15 GEO1 SCENE1 SCENE2 SCENE3 SWARM1 SORT1 GAMMA1 FOG1 KEEP1 VECTOR1 TAFS1\x1b\\");
            else if(op=='q') answer(opts.graphics&&!classic?"\x1bP>|TAF Relay Native IDX1\x1b\\":"\x1bP>|TAF Relay Native\x1b\\");
            else if(op=='u'){
                if(depth==int(flags.size())){
                    std::move(flags.begin()+1,flags.end(),flags.begin());
                    depth--;
                }
                flags[depth++]=modes.kitty;
                modes.kitty=n&31;
            }
            return;
        case '<':
            if(opts.cterm && op=='c' && !n){answer("\033[<0;4;7c");return;}
            if (op=='u') {
                if(k>depth){depth=0;modes.kitty=0;}
                else {depth-=k;modes.kitty=flags[depth];}
            }
            return;
        case '=':
            if(op=='n' && n==7 && args.count<=2 && audio && !level)audio(control);
            if(op=='M'&&n<=2)musicMode=n;
            if(op=='u'){
                switch(args.orDefault(1)){
                case 1:modes.kitty=n&31;break;
                case 2:modes.kitty|=n&31;break;
                case 3:modes.kitty&=~n;break;
                }
            }
            return;
        case 0:break;
        default:return;
        }
        // A window explicitly selected with RIP w owns ANSI clear-screen.
        // Keep the traditional full-screen clear as an exit for older menus.
        if(rip&&!(op=='J'&&n==2&&!rip->explicitWindow())&&rip->ansi(op,n,args.orDefault(1),pen))return;
        switch(op) {
        case 'c': if(!n)primaryDA();break;
        case 'n':
            if(n==5)answer("\x1b[0n");
            else if(n==6)answer("\x1b["+std::to_string(p.y+1-(p.origin?grid.top:0))+";"+std::to_string(p.x+1)+"R");
            break;
        case 't':
            if(n==16)answer("\x1b[6;"+std::to_string(opts.cellHeight)+";"+std::to_string(opts.cellWidth)+"t");
            else if(n==14)answer("\x1b[4;"+std::to_string(opts.cellHeight*opts.rows)+";"+std::to_string(opts.cellWidth*opts.cols)+"t");
            else if(n==18)answer("\x1b[8;"+std::to_string(opts.rows)+";"+std::to_string(opts.cols)+"t");
            break;
        case 'h': case 'l':
            for(int i=0;i<args.count;i++){
                if(args.a[i]==4)grid.insert=op=='h';
                if(args.a[i]==20)modes.newline=op=='h';
            }
            break;
        case 'H': case 'f': move(args.orDefault(1)-1,k-1+(p.origin?grid.top:0)); break;
        case 'G': case '\x60': move(k-1,p.y); break;
        case 'd': move(p.x,k-1+(p.origin?grid.top:0)); break;
        case 'A': move(p.x,p.y>=grid.top?std::max(grid.top,p.y-k):p.y-k);break;
        case 'B': case 'e':move(p.x,p.y<=grid.bottom?std::min(grid.bottom,p.y+k):p.y+k);break;
        case 'C': case 'a':move(p.x+k,p.y);break;
        case 'D': move(p.x-k,p.y);break;
        case 'E': move(0,p.y<=grid.bottom?std::min(grid.bottom,p.y+k):p.y+k);break;
        case 'F': move(0,p.y>=grid.top?std::max(grid.top,p.y-k):p.y-k);break;
        case 'I': tab(k,false);break;
        case 'Z': tab(k,true);break;
        case 'g': if(n==0)tabs[p.x]=false;else if(n==3)tabs.fill(false);break;
        case 'J':
            p.wrapPending=false;
            if(n==0){
                erase(p.y,p.x,opts.cols);
                for(int i=p.y+1;i<opts.rows;i++)clearRow(i);
            }else if(n==1){
                for(int i=0;i<p.y;i++)clearRow(i);
                erase(p.y,0,p.x+1);
            }else if(n==2) {
                for(int i=0;i<opts.rows;i++)clearRow(i);
                clearImages();
            }else if(n==3){history.clear();historyCells=0;}
            break;
        case 'K':
            p.wrapPending=false;
            if(n==0)erase(p.y,p.x,opts.cols);
            else if(n==1)erase(p.y,0,p.x+1);
            else if(n==2)erase(p.y,0,opts.cols);
            break;
        case 'X': p.wrapPending=false;erase(p.y,p.x,std::min(p.x+k,opts.cols));break;
        case 'L': case 'M':
            if(p.y>=grid.top && p.y<=grid.bottom) {
                scroll(p.y,grid.bottom,k,op=='L',false);
                move(0,p.y);
            }
            break;
        case 'S': case 'T':p.wrapPending=false;scroll(grid.top,grid.bottom,k,op=='T',false);break;
        case '@': case 'P':p.wrapPending=false;changeChars(k,op=='@');break;
        case 'b': if(last)for(int i=0;i<std::min(k,opts.cols);i++)put(last);break;
        case 'r': {
            const int bottom=args.orDefault(1,opts.rows)-1;
            if(k-1<bottom && bottom<opts.rows) {
                grid.top=k-1;grid.bottom=bottom;home();
            }
            break;
        }
        case 's':grid.saved=p;break;
        case 'u':restoreCursor();break;
        case 'm':rendition(args);break;
        }
    }

    void apc(){
        if(control.starts_with("TAFS1;")){
            if(scene.decoder && opts.graphics && !classic && !level)
                replica.receive(control,send,serial);
            return;
        }
        replica.cancel();
        if(control.starts_with("RBI1;")) {
            if(scene.decoder && opts.graphics && !classic && !level) {
                parts=0; body.clear();
                scene.receive(control,send,opts.cols,opts.rows,images,decode);
            }
            return;
        }
        if(!level && (control.starts_with("SyncTERM:A;")||control.starts_with("SyncTERM:C;")||control.starts_with("SyncTERM:Q;"))){
            if(audio)audio(control);
            return;
        }
        if(!opts.graphics || classic || control.empty() || control[0]!='G') return;
        const auto s=std::string_view(control).substr(1);
        const size_t semi=s.find(';');
        KittyHeader entry;
        if(!entry.parse(s.substr(0,semi))) {parts=0;return;}
        if (entry.action=='d') {
            if(entry.deletion=='a'||entry.deletion=='A') scene.reset();
            parts=0;
            if(entry.deletion=='a'||entry.deletion=='A') images.clear();
            if(entry.deletion=='i'||entry.deletion=='I')
                std::erase_if(images,[&](const auto& img){return img->id==entry.id;});
            return;
        }
        if(entry.action) {
            parts=0;body.clear();header=entry;
            if(entry.action!='q' && entry.action!='T') return;
        }else if(!parts)return;
        if(++parts>512 || semi==s.npos || !decode(s.substr(semi+1),!entry.more,body)){
            parts=0;return;
        }
        if(entry.more)return;
        parts=0;
        const auto& h=header;
        auto response=[&](const char* result){
            if(h.id && h.quiet!=2 && (!h.quiet||result[0]!='O'))
                answer("\x1b_Gi="+std::to_string(h.id)+";"+result+"\x1b\\");
        };
        const bool idx=h.format==Indexed::wire_format && h.action=='T' && h.compression=='z' &&
                       h.id && h.w==Indexed::width && h.h==Indexed::height;
        if(h.medium!='d'||(!idx && h.format!=24 && h.format!=32)||!h.w||!h.h||h.w>8192||h.h>8192||
           h.w*h.h>524288||(h.compression && h.compression!='z'))return response("EINVAL");
        const uint32_t pixels=h.w*h.h;
        const unsigned channels=h.format/8;
        const uint32_t bytes=pixels*channels;
        const uint8_t *src=body.data();
        if(!idx && h.compression=='z'){
            expanded.resize(bytes);
            uLongf actual=bytes;
            if(::uncompress(expanded.data(),&actual,body.data(),static_cast<uLong>(body.size()))!=Z_OK ||
               actual!=bytes)return response("EINVAL");
            src=expanded.data();
        }else if (!idx && body.size()!=bytes) return response("EINVAL");
        if(h.action=='q')return response("OK");
        auto& p=grid.pos;
        if(!h.cols || !h.rows || h.cols>uint32_t(opts.cols-physicalX())||h.rows>uint32_t(opts.rows-p.y))
            return response("EINVAL");
        size_t total=pixels;
        auto target=images.end();
        for(auto it=images.begin();it!=images.end();++it){
            if((*it)->id==h.id)target=it;
            else total+=(*it)->pixels.size();
        }
        if(total>1048576 || (images.size()>=16 && target==images.end()))return response("ENOSPC");
        auto img=std::make_shared<Image>();
        img->id=h.id; img->w=int(h.w);img->h=int(h.h);
        img->cols=int(h.cols);img->rows=int(h.rows);img->x=physicalX();img->y=p.y;
        img->pixels.resize(pixels);
        if(idx) {
            auto state=std::make_shared<Indexed>();
            auto previous=target==images.end()?nullptr:(*target)->indexed.get();
            if(!state->unpack(body,expanded,previous))return response("EINVAL");
            state->expand(img->pixels);
            img->indexed=std::move(state);
        } else for(auto& dst:img->pixels) {
            dst=0xff000000u|(src[0]<<16)|(src[1]<<8)|src[2];
            src+=channels;
        }
        if (!images.empty() && images.front()->rbi) {
            retireScene();
            target=images.end();
        } else if(scene.active())scene.reset();
        if(target==images.end())images.push_back(std::move(img));
        else *target=std::move(img);
        response("OK");
    }


    void setupLegacy(){
        if(!opts.legacy)return;
        auto& style=grid.pos.style;
        style.fg=rgbTag|(opts.legacy==1?0x9f9fff:0xf0f2ff);
        style.bg=rgbTag|(opts.legacy==1?0x40318d:0x2045a0);
        updatePen();
        for(int y=0;y<opts.rows;y++)erase(y,0,opts.cols);
    }
    void legacyControl(uint8_t b){
        auto &p=grid.pos;
        auto clear=[&]{home();for(int i=0;i<opts.rows;i++)clearRow(i);};
        auto back=[&]{if(p.wrapPending)p.wrapPending=false;else if(p.x)move(p.x-1,p.y);else if(p.y)move(opts.cols-1,p.y-1);};
        auto ret=[&]{p.x=0;lineFeed();};
        if(opts.legacy==1){
            static constexpr uint8_t controlCodes[]={144,5,28,159,156,30,31,158,129,149,150,151,152,153,154,155};
            static constexpr uint32_t colors[]={
                0,0xffffff,0x883932,0x67b6bd,0x8b3f96,0x55a049,0x40318d,0xbfce72,
                0x8b5429,0x574200,0xb86962,0x505050,0x787878,0x94e089,0x9f9fff,0xbfbfbf
            };
            if((b&0x7f)<32){
                for(int i=0;i<16;i++)if(b==controlCodes[i]){
                    p.style.fg=rgbTag|colors[i];updatePen();return;
                }
                switch(b){
                case 7:if(bell)bell();break;
                case 13:case 141:p.style.reverse=false;updatePen();ret();break;
                case 14:lower=true;break;
                case 142:lower=false;break;
                case 17:lineFeed();break;
                case 145:move(p.x,p.y-1);break;
                case 29:if(p.x==opts.cols-1)ret();else move(p.x+1,p.y);break;
                case 157:back();break;
                case 18:case 146:p.style.reverse=b==18;updatePen();break;
                case 19:home();break;
                case 147:clear();break;
                case 20:back();changeChars(1,false);break;
                case 148:changeChars(1,true);break;
                }
                return;
            }
            constexpr char32_t pet[]=U"─♠🭲🭸🭷🭶🭺🭱🭴╮╰╯🭼╲╱🭽🭾•🭻♥🭰╭╳○♣🭵♦┼🮌│π◥";
            constexpr char32_t blocks[]=U" ▌▄▔▁▏▒▕🮏◤🮇├▗└┐▂┌┴┬┤▎▍🮈🮂🮃▃🭿▖▝┘▘▚";
            if(b==255)b=126;
            if(b>=224)b-=64;
            else if(b>=192)b-=96;
            char32_t c=b;
            if(b>=160)c=blocks[b-160];
            else if(b>=96)c=(lower&&b>=97&&b<=122)?b-32:pet[b-96];
            else if(lower&&b>='A'&&b<='Z')c=b+32;
            else if(b==92)c=U'£';
            else if(b==94)c=U'↑';
            else if(b==95)c=U'←';
            if(lower&&b==186)c=U'✓';
            put(c);
        }else{
            if(!escaped) switch(b){
            case 27:escaped=true;return;
            case 28:move(p.x,(p.y+opts.rows-1)%opts.rows);return;
            case 29:move(p.x,(p.y+1)%opts.rows);return;
            case 30:move((p.x+opts.cols-1)%opts.cols,p.y);return;
            case 31:move((p.x+1)%opts.cols,p.y);return;
            case 125:clear();return;
            case 126:back();erase(p.y,p.x,p.x+1);return;
            case 127:tab(1,false);return;
            case 155:ret();return;
            case 156:case 157:scroll(p.y,opts.rows-1,1,b==157,false);move(0,p.y);return;
            case 158:case 159:tabs[p.x]=b==159;return;
            case 253:if(bell)bell();return;
            case 254:case 255:changeChars(1,b==255);return;
            }
            escaped=false;
            constexpr char32_t ata[]=U"♥├🮇┘┤┐╱╲◢▗◣▝▘▂▁▖♣┌─┼●▄▎┬┴▌└␛↑↓←→";
            int k=b&127;
            char32_t c=k<32?ata[k]:k==96?U'♦':k==123?U'♠':k>=125?U"🢰◀▶"[k-125]:k;
            if(b&128)std::swap(pen.fg,pen.bg);
            put(c);
            if(b&128)std::swap(pen.fg,pen.bg);
        }
    }
    void place(std::shared_ptr<Image> img,int cols=0,int rows=0,bool advance=true){
        auto& p=grid.pos;
        img->x=physicalX();img->y=p.y;
        img->cols=std::min(cols>0?cols:(img->w+opts.cellWidth-1)/opts.cellWidth,opts.cols-img->x);
        img->rows=std::min(rows>0?rows:(img->h+opts.cellHeight-1)/opts.cellHeight,opts.rows-p.y);
        img->id=0xffffffff;
        size_t total=img->pixels.size();
        auto target=images.end();
        for(auto it=images.begin();it!=images.end();++it){
            if((*it)->id==img->id&&(*it)->x==img->x&&(*it)->y==img->y)target=it;
            else total+=(*it)->pixels.size();
        }
        if(total>1048576||(target==images.end()&&images.size()>=16))return;
        if (!images.empty() && images.front()->rbi) {
            retireScene();
            target=images.end();
        } else if(scene.active())scene.reset();
        if(advance)move(0,p.y+img->rows);
        if(target!=images.end())*target=std::move(img);
        else images.push_back(std::move(img));
    }
    void oscFinish(){
        std::string_view str(control);
        if(str.starts_with("8;")){
            activeLink=0;updatePen();
            auto end=str.find(';',2);
            if(end==str.npos)return;
            auto url=str.substr(end+1);
            if(url.size()>2048||!(url.starts_with("https://")||url.starts_with("http://")))return;
            if(url.size()<=url.find(':')+3)return;
            for(unsigned char c:url)if(c<=32||c>=127||c=='\\'||c=='"')return;
            if(!links)links=std::make_shared<std::vector<std::string>>();
            auto it=std::find(links->begin(),links->end(),url);
            if(it!=links->end())activeLink=uint16_t(1+(it-links->begin()));
            else if(links->size()<1024&&linkBytes+url.size()<=262144){
                if(links.use_count()>1)links=std::make_shared<std::vector<std::string>>(*links);
                links->emplace_back(url);linkBytes+=url.size();activeLink=uint16_t(links->size());
            }
            updatePen();return;
        }
        if(!opts.graphics||!str.starts_with("1337;File="))return;
        str.remove_prefix(10);
        size_t colon=str.find(':');
        if(colon>4096)return;
        auto fields=str.substr(0,colon);
        bool inlined=false;
        int cols=0,rows=0;
        while(!fields.empty()){
            auto delim=fields.find(';');
            auto key=fields.substr(0,delim);
            if(key=="inline=1")inlined=true;
            if(key.starts_with("width=")||key.starts_with("height=")){
                bool hor=key.front()=='w';
                key.remove_prefix(hor?6:7);
                int n;
                if(inline_graphics::number(key,n)){
                    int dim=hor?opts.cols:opts.rows,scale=hor?opts.cellWidth:opts.cellHeight;
                    (hor?cols:rows)=key=="px"?(n+scale-1)/scale:key=="%"?dim*std::min(n,100)/100:n;
                }
            }
            if(delim==fields.npos)break;
            fields.remove_prefix(delim+1);
        }
        if(!inlined)return;
        str.remove_prefix(colon+1);
        std::vector<uint8_t> data;
        while(!str.empty()){
            size_t n=std::min<size_t>(str.size(),4096);
            if(!decode(str.substr(0,n),n==str.size(),data))return;
            str.remove_prefix(n);
        }
        auto img=std::make_shared<Image>();
        if(inline_graphics::png(data,pen.bg,*img))place(img,cols,rows);
    }
    void dcsFinish(){
        if(level==3&&control.starts_with("2$t")){
            restoreTabs(std::string_view(control).substr(3));
        }else if(control.starts_with("$q")){
            std::string val;
            if(control=="$qr")val=std::to_string(grid.top+1)+";"+std::to_string(grid.bottom+1)+"r";
            if(control=="$q\"p"&&level)val=std::to_string(60+level)+(c1Replies&&!national?";0\"p":";1\"p");
            if(control=="$q\"q")val=grid.pos.protect?"1\"q":"0\"q";
            if(control=="$qm"){
                auto& a=grid.pos.style;
                val="0";
                if(a.attr&1)val+=";1";
                if(a.attr&2)val+=";4";
                if(a.attr&4)val+=";3";
                if(a.attr&8)val+=";9";
                if(a.brightBG)val+=";5";
                if(a.reverse)val+=";7";
                if(a.invisible)val+=";8";
                auto col=[&](uint32_t v,int base){
                    if(v<256)val+=";"+std::to_string(base)+";5;"+std::to_string(v);
                    else val+=";"+std::to_string(base)+";2;"+std::to_string((v>>16)&255)+";"+std::to_string((v>>8)&255)+";"+std::to_string(v&255);
                };
                if(a.fg!=defaultFG)col(a.fg,38);
                if(a.bg!=defaultBG)col(a.bg,48);
                val+="m";
            }
            answer(val.empty()?"\033P0$r\033\\":"\033P1$r"+val+"\033\\");
        }else if(opts.graphics||opts.sixel){
            auto img=std::make_shared<Image>();
            if(inline_graphics::sixel(control,pen.bg,palette,*img))place(img,0,0,!sixelFixed);
        }
    }
    void finishMusic(){
        if(!audio||control.empty())return;
        if(musicM&&("BbFfLlSs"sv.find(control[0])!=std::string_view::npos||
            ((control[0]=='n'||control[0]=='N')&&(control.size()==1||control[1]<'0'||control[1]>'9'))))
            control.insert(0,1,'M');
        audio(control);
    }
    void controlByte(uint8_t b) {
        if(opts.rip&&(b=='\r'||b=='\n'||b==12))ripStart=true;
        if(rip&&rip->controlByte(b,pen,modes.newline))return;
        switch(b) {
        case 7: if(bell)bell();break;
        case 8: move(grid.pos.x-1,grid.pos.y);break;
        case 9: tab(1,false);break;
        case 10: case 11: case 12:
            if(opts.cp437&&b==12){home();for(int i=0;i<opts.rows;i++)clearRow(i);clearImages();}
            else {if(modes.newline)grid.pos.x=0;lineFeed();}
            break;
        case 13: move(0,grid.pos.y);break;
        case 14: grid.pos.charset=1;break;
        case 15: grid.pos.charset=0;break;
        case 27:state=State::esc;break;
        }
    }
    void escape(uint8_t b) {
        state=State::ground;
        if(rip){
            if(b=='7'||b=='8')rip->ansi(b=='7'?'s':'u',0,0,pen);
            if(b=='D'||b=='E'||b=='M'){
                if(b=='E')rip->controlByte(13,pen,false);
                rip->indexLine(b=='M',pen);return;
            }
        }
        switch(b) {
        case '[': control.clear();state=State::csi;break;
        case '_': control.clear();state=State::apc;break;
        case ']': case 'P':osc=b==']';control.clear();state=State::message;break;
        case '^': case 'X':osc=false;state=State::ignore;break;
        case '=':modes.appKeypad=true;break;
        case '>':modes.appKeypad=false;break;
        case 'N':singleShift=2;break;
        case 'O':singleShift=3;break;
        case 'n':grid.pos.charset=2;break;
        case 'o':grid.pos.charset=3;break;
        case 'Z':primaryDA();break;
        case '~':grid.pos.high=1;break;
        case '}':grid.pos.high=2;break;
        case '|':grid.pos.high=3;break;
        case '-':case '.':case '/':
            scs96=true;scsPercent=false; charsetTarget=b-'-'+1;state=State::charset;break;
        case ' ':charsetTarget=-3;state=State::charset;break;
        case '(': case ')': case '%': case '#': case '*': case '+':
            scs96=scsPercent=false;
            charsetTarget=b=='#'?-2:b=='%'?-1:b-'(';
            state=State::charset;break;
        case '7':grid.saved=grid.pos;break;
        case '8':restoreCursor();break;
        case 'D':lineFeed();break;
        case 'E':grid.pos.x=0;lineFeed();break;
        case 'M':lineFeed(true);break;
        case 'H':tabs[grid.pos.x]=true;break;
        case 'c':reset();break;
        case 27:state=State::esc;break;
        }
    }
    void feed(std::string_view bytes) {
        const uint8_t* ptr=reinterpret_cast<const uint8_t*>(bytes.data());
        const uint8_t* end=ptr+bytes.size();
        if(opts.legacy==1||opts.legacy==2){
            while(ptr!=end)legacyControl(*ptr++);
            return;
        }
        while(ptr!=end) {
            if(state==State::ripEnd){
                state=State::ground;
                if(ripCR&&*ptr=='\n'){ptr++;continue;}
            }
            if(state==State::bang&&*ptr!='|'){
                state=State::ground;
                if(ripPrefix=='!')put('!');
                else if(opts.cp437)put(ripPrefix==1?U'☺':U'☻');
            }
            if(state==State::ground&&opts.rip&&!ripDisabled&&!utfRemaining&&
               ((*ptr=='!'&&ripStart)||*ptr==1||*ptr==2)){
                ripPrefix=*ptr++;state=State::bang;continue;
            }
            // Copy entire runs of printable ASCII, with no CSI dispatch or
            // width lookup in the hot loop. Repair wide-cell boundaries once.
            if(state==State::ground && !rip && !utfRemaining && *ptr>=32 && *ptr<127 &&
               !grid.insert && !grid.pos.wrapPending && !grid.pos.graphics[grid.pos.charset] && singleShift<0) {
                auto& p=grid.pos;
                auto& row=grid.lines[p.y];
                Cell* cell=row.data.data()+p.x;
                if ((cell->attr&32)&&p.x) cell[-1]=blank();
                const size_t room=std::min<size_t>(end-ptr,row.columns()-p.x);
                size_t i=0;
                bool changed=false;
                for(;i<room && ptr[i]>=32 && ptr[i]<127;i++) {
                    Cell val=pen;val.ch=ptr[i];
                    if(!(cell[i]==val)){cell[i]=val;changed=true;}
                }
                if(opts.rip)ripStart=false;
                p.x+=int(i);ptr+=i;last=ptr[-1];
                if (p.x==row.columns()){p.wrapPending=grid.wrap;p.x--;}
                else if(cell[i].attr&32)cell[i]=blank();
                if(changed)row.revision=++serial;
                continue;
            }
            const uint8_t b=*ptr++;
            if(level&&(state==State::esc||state==State::charset||state==State::csi)){
                if(b==24||b==26){state=State::ground;continue;}
                if(b<32){controlByte(b);continue;}
                if(b==127)continue;
                if(level>=2&&b>=128&&b<160)state=State::ground;
            }
            switch(state) {
            case State::ground:
                if(level>=2&&b==127&&grid.pos.graphics[grid.pos.charset]=='L'){put(U'ÿ');break;}
                if(level==1&&b>=127)break;
                if(level>1&&!utfRemaining&&b>=128){
                    if(b>=160){
                        char g=grid.pos.graphics[grid.pos.high];
                        put(g?decChar(g,b-128,national):b);
                    }else if(b==0x84)lineFeed();
                    else if(b==0x85){grid.pos.x=0;lineFeed();}
                    else if(b==0x88)tabs[grid.pos.x]=true;
                    else if(b==0x8d)lineFeed(true);
                    else if(b==0x8e||b==0x8f)singleShift=b-0x8c;
                    else if(b==0x90||b==0x98||b==0x9b||b==0x9d||b==0x9e||b==0x9f)escape(b-0x40);
                    break;
                }
                if(utfRemaining){
                    if((b&0xc0)==0x80){
                        point=(point<<6)|(b&63);
                        if(--utfRemaining==0)
                            put(point<minimum||point>0x10ffff||(point>=0xd800 && point<=0xdfff)?U'\ufffd':point);
                        break;
                    }
                    utfRemaining=0;put(U'\ufffd');
                }
                if(opts.cp437&&b>0&&b<32&&b!=7&&b!=8&&b!=9&&b!=10&&b!=12&&b!=13&&b!=27)
                    put(U" ☺☻♥♦♣♠•◘○◙♂♀♪♫☼►◄↕‼¶§▬↨↑↓→←∟↔▲▼"[b]);
                else if(b<32) controlByte(b);
                else if(b<127){
                    const char g=grid.pos.graphics[singleShift>=0?std::exchange(singleShift,-1):grid.pos.charset];
                    put(decChar(g,b,national));
                }
                else if(opts.cp437)put(b==127?U'⌂':cp437[b-128]);
                else if(b==127)break;
                else if(b>=0xc2 && b<=0xdf){utfRemaining=1;point=b&31;minimum=128;}
                else if(b>=0xe0 && b<=0xef){utfRemaining=2;point=b&15;minimum=2048;}
                else if(b>=0xf0 && b<=0xf4){utfRemaining=3;point=b&7;minimum=65536;}
                else put(U'\ufffd');
                break;
            case State::esc: escape(b);break;
            case State::charset:
                if(b==27){state=State::esc;break;}
                if(charsetTarget>=0){
                    auto& g=grid.pos.graphics[charsetTarget];
                    if(scsPercent){
                        if(b=='5')g='<';
                        if(b=='6')g='P';
                    }else if(scs96){
                        if(b=='A')g='L';
                    }else if(b=='%'){scsPercent=true;break;}
                    else if(b=='B'||b=='1')g=level&&charsetTarget!=0?'B':0;
                    else if(b=='2')g='0';
                    else if("0A<"sv.find(char(b))!=std::string_view::npos||
                        (level&&"4C5RfQ9KYE6\x60ZH7="sv.find(char(b))!=std::string_view::npos))g=char(b);
                }
                if(charsetTarget==-3&&level>1&&(b=='F'||b=='G'))c1Replies=b=='G';
                if(level&&charsetTarget==-2&&b>='3'&&b<='6')lineSize(b-'0');
                if(charsetTarget==-2&&b=='8'){
                    grid.top=0;grid.bottom=opts.rows-1;
                    Cell c=blank();c.ch='E';
                    for(auto& line:grid.lines){line.sizeCode=5;std::fill(line.data.begin(),line.data.end(),c);line.revision=++serial;}
                    home();
                }
                state=b==27?State::esc:State::ground;
                break;
            case State::csi:
                if(opts.rip&&b=='!'&&(control.empty()||control=="0"||control=="1"||control=="2")){
                    if(control=="1"){ripDisabled=true;rip.reset();}
                    else if(control=="2")ripDisabled=false;
                    else answer("RIPSCRIP015400");
                    state=State::ground;
                }
                else if(b==27)state=State::esc;
                else if(b==24||b==26)state=State::ground;
                else if(b>=0x40 && b<=0x7e) {
                    state=State::ground;
                    if(control.size()<=256)csi(char(b));
                }else if(b>=32 && control.size()<=256)control.push_back(char(b));
                break;
            case State::apc:
                if(level>1){
                    if(b==0x9c){state=State::ground;apc();}
                    else if(b==27)state=State::apcEsc;
                    else if(b==24||b==26)state=State::ground;
                    else if(control.size()<4608)control+=char(b);
                    else {state=State::ignore;osc=false;}
                    break;
                }
                if(b==27)state=State::apcEsc;
                else {
                    // A direct packet carries at most 4096 Base64 bytes.
                    // Appending spans avoids one parser dispatch per byte.
                    auto n=static_cast<size_t>(end-ptr);
                    const auto stop=static_cast<const uint8_t*>(std::memchr(ptr,27,n));
                    if(stop)n=static_cast<size_t>(stop-ptr);
                    bool possibleAudio=control.starts_with("SyncTERM:")||
                        ("SyncTERM:"sv.starts_with(control)&&(control.size()||b=='S'));
                    if(control.size()+n+1>(possibleAudio?2097152:4608)) {
                        if(scene.active() && (control.starts_with("RBI1;") ||
                           ("RBI1;"sv.starts_with(control) && (!control.empty() || b=='R')))) scene.fault(send);
                        replica.cancel();
                        state=State::ignore;osc=false;parts=0;
                    } else {
                        control.append(reinterpret_cast<const char*>(ptr-1),n+1);
                    }
                    ptr+=n;
                }
                break;
            case State::apcEsc:
                if(b=='\\'){state=State::ground;apc();}
                else {
                    replica.cancel();
                    if(scene.active() && control.starts_with("RBI1;")) scene.fault(send);
                    state=b==27?State::ignoreEsc:State::ignore;osc=false;parts=0;
                }
                break;
            case State::bang:
                state=State::ripLine;control.clear();ripContinuation=false;break;
            case State::ripLine:
                if(b=='\r'||b=='\n'){
                    if(ripContinuation)break;
                    size_t endPos=control.size();
                    while(endPos&&control[endPos-1]=='\\')--endPos;
                    if((control.size()-endPos)&1){control.pop_back();ripContinuation=true;}
                    else{
                        if(!rip)rip=std::make_unique<RipCanvas>(opts.ripIcons);
                        rip->run(control);ripStart=true;state=State::ripEnd;ripCR=b=='\r';
                    }
                }else if(control.size()<32768){control+=char(b);ripContinuation=false;}
                else state=State::ripDiscard;
                break;
            case State::ripDiscard:
                if(b=='\r'||b=='\n'){state=State::ripEnd;ripStart=true;ripCR=b=='\r';}
                break;
            case State::music:
                if(b==14){finishMusic();state=State::ground;}
                else if(b==27)state=State::esc;
                else if(control.size()<4096&&"aAbBcCdDeEfFgGlLmMnNoOpPsStT0123456789.-+#<> "sv.find(char(b))!=std::string_view::npos)
                    control+=char(b);
                else state=State::ground;
                break;
            case State::message:
                if(b==27)state=State::messageEsc;
                else if(level>1&&b==0x9c){if(osc)oscFinish();else dcsFinish();state=State::ground;}
                else if(b==24||b==26)state=State::ground;
                else if(osc&&b==7){oscFinish();state=State::ground;}
                else if(control.size()<1048576)control+=char(b);
                else state=State::ignore;
                break;
            case State::messageEsc:
                if(b=='\\'){if(osc)oscFinish();else dcsFinish();state=State::ground;}
                else state=b==27?State::ignoreEsc:State::ignore;
                break;
            case State::ripEnd:break;
            case State::ignore:
                if(b==27)state=State::ignoreEsc;
                else if((osc&&b==7)||(level>1&&(b==0x9c||b==24||b==26)))state=State::ground;
                break;
            case State::ignoreEsc:
                state=b=='\\'?State::ground:b==27?State::ignoreEsc:State::ignore;
                break;
            }
        }
    }
    void snapshot(Frame& f,int historyOffset) const {
        const int off=alternate?0:std::clamp(historyOffset,0,int(history.size()));
        if(f.cols!=opts.cols || f.rows!=opts.rows ||
           f.cells.size()!=size_t(opts.cols*opts.rows)||f.revisions.size()!=size_t(opts.rows)){
            f.cols=opts.cols; f.rows=opts.rows;
            f.cells.resize(size_t(f.cols)*f.rows);
            f.revisions.assign(f.rows,0);
        }
        if(!off && replica.render(f,charWidth))return;
        f.cx=physicalX(); f.cy=grid.pos.y; f.cursor=cursor && !off;
        f.links=links;
        f.regions.clear();
        if(off)f.images.clear();
        else if(rip){f.images={rip->render(f.cols,f.rows,cursor)};f.regions=rip->regions();f.ripPalette=rip->palette();f.cursor=false;}
        else {
            f.images=images;
            if(!images.empty() && images.front()->rbi)f.cursor=false;
        }
        for(int i=0;i<f.rows;i++){
            const auto& line=i<off ? history[history.size()-off+i] : grid.lines[i-off];
            if(line.revision==f.revisions[i])continue;
            Cell* dst=f.cells.data()+i*f.cols;
            const int width=std::min<int>(f.cols,int(line.data.size()));
            if(line.sizeCode!=5&&f.cols>1){
                const int n=std::min(f.cols/2,line.columns());
                const int half=line.sizeCode==3?128:line.sizeCode==4?256:0;
                for(int x=0;x<n;x++){
                    Cell c=line.data[x];
                    c.attr|=half|16;
                    dst[2*x]=c;
                    c.attr=(c.attr&~16)|32;c.ch=U' ';
                    dst[2*x+1]=c;
                }
                std::fill(dst+2*n,dst+f.cols,Cell{});
            }else std::memcpy(dst,line.data.data(),width*sizeof(Cell));
            if(line.sizeCode==5&&line.data.size()!=size_t(f.cols)) {
                std::fill(dst+width,dst+f.cols,Cell{});
                if(dst[f.cols-1].attr&16)dst[f.cols-1]=Cell{};
            }
            if(reverseScreen)for(int j=0;j<f.cols;j++)std::swap(dst[j].fg,dst[j].bg);
            f.revisions[i]=line.revision;
        }
    }
};
Terminal::Terminal(Options options,Sender send):state_(std::make_unique<Impl>(options,std::move(send))) {}
Terminal::Terminal(Terminal&&) noexcept=default;
Terminal& Terminal::operator=(Terminal&&) noexcept=default;
Terminal::~Terminal()=default;
void Terminal::feed(std::string_view bytes){ if(!bytes.empty())state_->feed(bytes); }
void Terminal::resize(int cols,int rows,int cw,int ch){ state_->resize(cols,rows,cw,ch); }
void Terminal::snapshot(Frame& f,int offset) const {state_->snapshot(f,offset);}
int Terminal::historySize() const {return state_->alternate?0:int(state_->history.size());}
Modes Terminal::modes() const {return state_->modes;}
bool Terminal::synchronized() const {return state_->syncUntil!=Clock::time_point{} && Clock::now()<state_->syncUntil;}
void Terminal::setRbiState(std::function<void(const RbiFrame&)> callback){
    state_->scene.observe=std::move(callback);
}
void Terminal::setRbi(std::unique_ptr<rbi::Decoder> decoder){
    state_->retireScene();
    state_->scene.decoder=std::move(decoder);
}
void Terminal::setAudio(Sender callback){state_->audio=std::move(callback);}
void Terminal::resetRip(){state_->rip.reset();}
bool Terminal::activateRip(const RipRegion& action){
    if(!state_->rip)return false;
    std::string data;
    if(!state_->rip->activate(action,data))return false;
    if(action.reset)resetRip();
    if(!data.empty()&&state_->send)state_->send(data);
    return true;
}
void Terminal::deferScenes(){state_->scene.defer=true;}
bool Terminal::presentScene(bool busy){
    return state_->scene.present(state_->send,state_->images,busy);
}
void Terminal::setBell(std::function<void()> callback){state_->bell=std::move(callback);}
} // namespace relay
