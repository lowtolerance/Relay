#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include <zlib.h>

namespace relay {
// A stream refers only to an existing image with the same ID and sequence.
// Every image owns its reference. Deletion, resize and reset retire it with
// the visible image, and a bad delta cannot corrupt an accepted frame.
struct Indexed {
    static constexpr int wire_format=1001;
    static constexpr int width=320, height=200, count=width*height;
    static constexpr int palette=768, vectors=((width+15)/16)*((height+15)/16)*2;
    std::vector<uint8_t> data;
    int seq=-1;

    bool unpack(const std::vector<uint8_t>& compressed, std::vector<uint8_t>& scratch,
                const Indexed* prev) {
        scratch.resize(2+palette+vectors+count);
        uLongf size=static_cast<uLongf>(scratch.size());
        uLong src=static_cast<uLong>(compressed.size());
        if(uncompress2(scratch.data(),&size,compressed.data(),&src)!=Z_OK ||
           src!=compressed.size() || size<2)return false;
        seq=scratch[0];
        if(!seq){
            if(size!=1+palette+count)return false;
            data.assign(scratch.begin()+1,scratch.begin()+size);
            return true;
        }
        unsigned flags=scratch[1];
        if(seq>29 || !prev || seq!=prev->seq+1 || flags>3 ||
           size!=2u+((flags&1)?palette:0)+((flags&2)?vectors+count:0))return false;
        data=prev->data;
        auto p=scratch.data()+2;
        if(flags&1){std::copy_n(p,palette,data.begin());p+=palette;}
        if(!(flags&2))return true;
        auto residual=p+vectors;
        int k=0;
        for(int y=0;y<height;y+=16)for(int x=0;x<width;x+=16,k+=2){
            const int d=static_cast<int16_t>(p[k]|(p[k+1]<<8));
            const int start=x+y*width, rows=std::min(height-y,16);
            const bool raw=d==-32768;
            if(!raw&&(start+d<0||start+(rows-1)*width+16+d>count))return false;
            for(int row=0;row<rows;row++)for(int i=start+row*width;i<start+row*width+16;i++){
                int v=residual[i];
                if(!raw){
                    int predicted=prev->data[palette+i+d];
                    v=v==0?predicted:v-(v<=predicted);
                }
                data[palette+i]=static_cast<uint8_t>(v);
            }
        }
        return true;
    }
    void expand(std::vector<uint32_t>& pixels) const {
        uint32_t lut[256];
        for(int i=0;i<256;i++)lut[i]=0xff000000u|(data[3*i]<<16)|(data[3*i+1]<<8)|data[3*i+2];
        for(int i=0;i<count;i++)pixels[i]=lut[data[palette+i]];
    }
};
}
