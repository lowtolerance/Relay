#pragma once
#include "retro_fonts.hpp"
#include <algorithm>
#include <cmath>
#include <vector>

namespace relay::retro {
struct Mask {
    const uint8_t *row=nullptr;
    int height=0;
    bool sample(int x,int y,int w,int h) const {
        int sx=(2*x+1)*4/w, sy=(2*y+1)*height/(2*h);
        return (row[sy] & (128u>>sx))!=0;
    }
};
template<int N,size_t Count> Mask find(const Glyph<N> (&table)[Count],char32_t ch){
    const auto p=std::lower_bound(table,table+Count,ch,
        [](const auto& g,char32_t value){return g.code<value;});
    if(p==table+Count||p->code!=ch)return {};
    return {p->row,N};
}
inline Mask lookup(int face,char32_t ch){
    switch(face){
        case 1:return find(vga,ch);
        case 2:return find(ega,ch);
        case 3:return find(commodore,ch);
        case 4:return find(topaz,ch);
        case 5:return find(atari,ch);
        default:return {};
    }
}
inline float decay(uint64_t elapsedMs){
    return elapsedMs>=240?0.f:std::exp(-float(elapsedMs)/46.f);
}
// CPU fallback for the CRT pass. The original and its history stay separate
// so that neither an in-place blur nor brightness feedback changes the glow.
inline void phosphor(std::vector<uint32_t>& screen, std::vector<uint32_t>& previous,
                     std::vector<uint32_t>& scratch,int w,int h,unsigned effects,float held){
    if(!effects)return;
    if(previous.size()!=screen.size())held=0;
    if(effects&2)scratch=screen;
    for(int y=0;y<h;y++)for(int x=0;x<w;x++){
        const int i=y*w+x;
        unsigned bgr=0xff000000;
        for(int shift=0;shift<24;shift+=8){
            float c=float((screen[i]>>shift)&255);
            if(effects&2){
                auto glow=[&](int n){
                    const float a=float((scratch[n]>>shift)&255);
                    return a*a;
                };
                const float bleed=glow(x?i-1:i)+glow(x+1<w?i+1:i)
                                 +glow(y?i-w:i)+glow(y+1<h?i+w:i);
                c+=bleed*(0.055f/255.f)*(1.f-c/255.f);
            }
            if((effects&1)&&(y&1))c*=.78f;
            if((effects&4)&&held>0)c=std::max(c,held*((previous[i]>>shift)&255));
            bgr|=uint32_t(c+.5f)<<shift;
        }
        screen[i]=bgr;
    }
    if(effects&4)previous=screen;
}
} // namespace relay::retro
