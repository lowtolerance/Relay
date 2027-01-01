#pragma once
#include "model.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <zlib.h>

namespace relay::inline_graphics {
// In-memory PNG subset for OSC 1337. No URI, filesystem or external codec
// access. The inflated size follows directly from the validated IHDR.
inline bool png(const std::vector<uint8_t>& bytes, uint32_t background, Image& out) {
    auto word=[](const uint8_t* v)->uint32_t {
        return (uint32_t(v[0])<<24)|(v[1]<<16)|(v[2]<<8)|v[3];
    };
    if(bytes.size()<57 || std::memcmp(bytes.data(),"\211PNG\r\n\032\n",8))return false;
    uint32_t w=0,h=0;
    int format=0,channels=0;
    std::vector<uint8_t> packed,colors,alpha;
    bool done=false;
    for(size_t pos=8;pos+12<=bytes.size();){
        auto tag=bytes.data()+pos+4;
        auto p=tag+4;
        size_t n=word(tag-4);
        if(n>bytes.size()-pos-12 || crc32(0,tag,uInt(4+n))!=word(p+n))return false;
        if(!std::memcmp(tag,"IHDR",4)){
            if(pos!=8||n!=13)return false;
            w=word(p);h=word(p+4);
            if(!w||!h||w>4096||h>4096||w*h>524288||p[8]!=8||p[10]||p[11]||p[12])return false;
            format=p[9];
            switch(format){
                case 0:case 3:channels=1;break;
                case 2:channels=3;break;
                case 4:channels=2;break;
                case 6:channels=4;break;
                default:return false;
            }
        }else if(!w)return false;
        else if(!std::memcmp(tag,"PLTE",4)){
            if(n>768||n%3)return false;
            colors.assign(p,p+n);
        }else if(!std::memcmp(tag,"tRNS",4)){
            if(n>256)return false;
            alpha.assign(p,p+n);
        }else if(!std::memcmp(tag,"IDAT",4))packed.insert(packed.end(),p,p+n);
        else if(!std::memcmp(tag,"IEND",4)){done=!n;break;}
        else if(!(tag[0]&32))return false; // unknown critical chunk
        pos+=12+n;
    }
    if(!done||packed.empty())return false;
    const uint32_t stride=1+w*channels;
    std::vector<uint8_t> buf(stride*h);
    uLongf len=uLongf(buf.size());
    if(uncompress(buf.data(),&len,packed.data(),uLong(packed.size()))!=Z_OK||len!=buf.size())return false;
    out.w=int(w);out.h=int(h);out.pixels.resize(w*h);
    for(unsigned y=0;y<h;y++){
        auto p=buf.data()+y*stride;
        int filter=*p++;
        if(filter>4)return false;
        for(int x=0;x<int(stride)-1;x++){
            auto q=p+x;
            const int a=x>=channels?q[-channels]:0,b=y?q[-int(stride)]:0,
                      c=y&&x>=channels?q[-int(stride)-channels]:0;
            if(filter==1)*q+=a;
            if(filter==2)*q+=b;
            if(filter==3)*q+=(a+b)/2;
            if(filter==4){
                int da=std::abs(b-c),db=std::abs(a-c),dc=std::abs(a+b-2*c);
                *q+=da<=db&&da<=dc?a:db<=dc?b:c;
            }
        }
        for(unsigned x=0;x<w;x++,p+=channels){
            int r=*p,g=r,b=r,a=255;
            if(format==3){
                if(3u*r+2>=colors.size())return false;
                if(*p<alpha.size())a=alpha[*p];
                auto q=colors.data()+3*r;
                r=q[0];g=q[1];b=q[2];
            }else if(format==0&&alpha.size()==2&&!alpha[0]&&alpha[1]==*p)a=0;
            else if(format==4)a=p[1];
            else if(format==2||format==6){
                g=p[1];b=p[2];
                if(format==6)a=p[3];
                else if(alpha.size()==6&&!alpha[0]&&!alpha[2]&&!alpha[4]&&
                        alpha[1]==r&&alpha[3]==g&&alpha[5]==b)a=0;
            }
            auto blend=[&](int v,int shift){
                return ((v*a+((background>>shift)&255)*(255-a)+127)/255)<<shift;
            };
            out.pixels[y*w+x]=0xff000000|blend(r,16)|blend(g,8)|blend(b,0);
        }
    }
    return true;
}

inline uint32_t hls(int h,int l,int s){
    // The DEC hue wheel starts at blue.
    auto rgb=[&](int offset){
        double light=l/100.0, k=std::fmod(((h+240)%360)/30.0+offset,12.0);
        double v=light-std::min(light,1-light)*(s/100.0)*std::max(-1.0,std::min({1.0,k-3,9-k}));
        return uint32_t(std::clamp(int(std::lround(v*255)),0,255));
    };
    return (rgb(0)<<16)|(rgb(8)<<8)|rgb(4);
}

inline bool number(std::string_view& s,int& n){
    n=0;
    if(s.empty()||s.front()<'0'||s.front()>'9')return false;
    while(!s.empty()&&s.front()>='0'&&s.front()<='9'){
        if(n>9999)return false;
        n=n*10+s.front()-'0';s.remove_prefix(1);
    }
    return true;
}

// Sixel uses six vertical pixels per byte. A sizing pass fixes stride and
// bounds before painting, including repeated columns and overlaid planes.
inline bool sixel(std::string_view payload, uint32_t bg, const std::array<uint32_t,256>& initial, Image& out) {
    auto q=payload.find('q');
    if(q>32||payload.substr(0,q).find_first_not_of("0123456789;")!=std::string_view::npos)return false;
    payload.remove_prefix(q+1);
    int w=0,h=0;
    for(int pass=0;pass<2;pass++){
        auto s=payload;
        auto palette=initial;
        int x=0,y=0,color=7,work=0;
        while(!s.empty()){
            char code=s.front();s.remove_prefix(1);
            if(code=='$'){x=0;continue;}
            if(code=='-'){x=0;y+=6;if(y>4101)return false;continue;}
            if(code=='#'||code=='"'){
                int v[5]{},n=0;
                do {
                    if(n==5||!number(s,v[n++]))return false;
                    if(s.empty()||s.front()!=';')break;
                    s.remove_prefix(1);
                }while(true);
                if(code=='"'){
                    if(n>=4){w=std::max(w,v[2]);h=std::max(h,v[3]);}
                }else{
                    color=v[0];
                    if(color>255)return false;
                    if(n==5){
                        if(v[2]>(v[1]==1?360:100)||v[3]>100||v[4]>100)return false;
                        auto pct=[](int k){return (k*255+50)/100;};
                        if(v[1]==2)palette[color]=(pct(v[2])<<16)|(pct(v[3])<<8)|pct(v[4]);
                        else if(v[1]==1)palette[color]=hls(v[2],v[3],v[4]);
                        else return false;
                    }else if(n!=1)return false;
                }
                continue;
            }
            int count=1;
            if(code=='!'){
                if(!number(s,count)||!count||s.empty())return false;
                code=s.front();s.remove_prefix(1);
            }
            if(code=='\r'||code=='\n'||code=='\t'||code==' ')continue;
            if(code<'?'||code>'~'||count>4096-x||(work+=count)>2097152)return false;
            int bits=code-'?';
            if(pass){
                for(int r=0;r<6 && y+r<out.h;r++)if(bits&(1<<r))
                    std::fill_n(out.pixels.begin()+(y+r)*out.w+x,count,0xff000000u|palette[color]);
            }else{
                w=std::max(w,x+count);
                int lines=6;
                while(lines>1 && !(bits&(1<<(lines-1))))lines--;
                h=std::max(h,y+lines);
            }
            x+=count;
        }
        if(!pass){
            if(!w||!h||w>4096||h>4096||w*h>524288)return false;
            out.w=w;out.h=h;out.pixels.assign(w*h,0xff000000u|bg);
        }
    }
    return true;
}
}
