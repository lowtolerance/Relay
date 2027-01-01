#pragma once
#include <cstdint>
#include <array>
#include <string>
#include <string_view>
#include <functional>
#include <vector>
#include <memory>
namespace relay {
struct Cell {
    char32_t ch=U' ';
    uint32_t fg=0xDDDDDD,bg=0; // 0x00RRGGBB
    uint16_t attr=0; // 1 bold 2 underline 4 italic 8 strike 16 wide 32 wide continuation
    uint16_t link=0; // one-based index into Frame::links
    char32_t mark[2]{}; // nonspacing marks following ch
    bool operator==(const Cell&) const = default;
};
struct Indexed;
struct RbiFrame {
    uint32_t session{}, sequence{};
    bool snapshot{};
    std::vector<uint8_t> state; // Viewer-safe opaque data, never executed or written to recordings.
};
struct Image {
    uint32_t id=0;
    int x=0,y=0,cols=0,rows=0,w=0,h=0;
    std::shared_ptr<const Indexed> indexed;
    std::vector<uint32_t> pixels; // top-down opaque BGRA 0xFFRRGGBB
    std::shared_ptr<const RbiFrame> rbi;
};
class RipIcons;
struct RipIcon;
struct RipInput {
    std::string name,question,value;
    int width=60;
    bool required=false;
    bool operator==(const RipInput&)const=default;
};
struct RipRegion {
    int left=0,top=0,right=0,bottom=0,key=0;
    bool enter=false,reset=false,invert=false;
    std::string command;
    std::vector<RipInput> inputs{};
    uint64_t id=0;
    int kind=0,group=0; // 1 radio, 2 checkbox, 3 template choice
    bool checked=false;
    std::shared_ptr<const RipIcon> hot{};
    int hotX=0,hotY=0;
    bool operator==(const RipRegion&)const=default;
};
struct Frame {
    int cols=80,rows=25,cx=0,cy=0;
    bool cursor=true;
    std::vector<Cell> cells;
    std::vector<std::shared_ptr<const Image>> images;
    std::shared_ptr<const std::vector<std::string>> links;
    std::vector<uint64_t> revisions; // per-row monotonically increasing nonzero change stamp
    uint32_t rbiText=0;  // Session of a picture whose host can send the text behind it, or 0.
    uint32_t rbiTexts=0; // How many times it has. A later frame may already be showing.
    std::vector<RipRegion> regions;
    std::array<uint32_t,16> ripPalette{};
};
inline const RipRegion* ripClick(const Frame& f,int x,int y,int width,int height){
    if(x<0||y<0||x>=width||y>=height)return nullptr;
    x=int(int64_t(x)*640/width);y=int(int64_t(y)*350/height);
    for(auto it=f.regions.rbegin();it!=f.regions.rend();++it)
        if(x>=it->left&&y>=it->top&&x<=it->right&&y<=it->bottom)return &*it;
    return nullptr;
}
inline const RipRegion* ripKey(const Frame& f,int ascii){
    if((ascii<32&&ascii!=13)||ascii>126)return nullptr;
    auto upper=[](int c){return c>='a'&&c<='z'?c-32:c;};
    for(auto it=f.regions.rbegin();it!=f.regions.rend();++it)
        if((ascii==13&&it->enter)||upper(ascii)==upper(it->key))return &*it;
    return nullptr;
}
struct Modes {
    bool appCursor=false,bracketed=false,focus=false,sgr=false,pixel=false;
    int mouse=0; // 0,1000,1002,1003
    int kitty=0;
    bool appKeypad=false, newline=false;
};
struct Options {
    int cols=80,rows=25,cellWidth=10,cellHeight=20;
    bool cp437=false,graphics=true;
    int colors=24; // 24 truecolor, 256 indexed, 16 classic
    int legacy=0; // 1 Commodore PETSCII, 2 Atari ATASCII
    bool rip=false;
    int dec=0; // 1 VT100, 2 VT220, 3 VT320
    bool petText=false; // start in lower/uppercase rather than upper/graphics
    bool sixel=false; // allow Sixel on an otherwise text profile
    bool cterm=false; // explicit CTerm protocol identification
    std::shared_ptr<RipIcons> ripIcons{};
};
using Sender=std::function<void(std::string_view)>;
}

