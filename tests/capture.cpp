#include "../src/capture.hpp"
#include <cassert>
#include <iostream>
#include <random>
#ifdef _WIN32
#include <filesystem>
#include <fstream>
#endif

using namespace relay;
using namespace std;

static void textFormats() {
    Frame f;
    f.cols=5;f.rows=2;f.cells.resize(10);
    f.cells[0].ch=U'╔';
    f.cells[0].fg=0xa0b0c0;
    f.cells[0].bg=0x010203;
    f.cells[0].attr=15;
    f.cells[1].ch=U'e';f.cells[1].mark[0]=0x301;
    f.cells[2].ch=0x1f34f;f.cells[2].attr=16;
    f.cells[3].ch=U'!';f.cells[3].attr=32;
    f.cells[5].ch=U'A';f.cells[5].link=1;
    f.links=make_shared<vector<string>>(vector<string>{"hidden-link"});
    assert(capture::text(f,false)=="╔e\xcc\x81\xf0\x9f\x8d\x8f\r\nA");
    string ansi=capture::text(f,true);
    assert(ansi.starts_with("\033[0;1;4;3;9;38;2;160;176;192;48;2;1;2;3m╔"));
    assert(ansi.ends_with("\033[0m")&&ansi.find("hidden-link")==string::npos);
    auto img=make_shared<Image>();
    img->x=0;img->y=1;img->w=img->h=img->cols=img->rows=1;
    img->pixels={0xff123456};
    f.images.push_back(img);
    assert(capture::text(f,false).ends_with("\r\n"));
    assert(capture::text(f,true).find('A')==string::npos);
    f.images.clear();
    f.rows=1;
    for(auto ch:{0,7,10,13,27,127,0x9b,0x9d,0x202e,0xdabc,0x110000}) {
        f.cells[0].ch=char32_t(ch);
        f.cells[1].mark[0]=char32_t(ch);
        assert(capture::text(f,false).starts_with("\xef\xbf\xbd"));
        string out=capture::text(f,true);
        // Every output escape is a locally generated SGR only.
        for(size_t i=0;i<out.size();++i)if(out[i]==27) {
            assert(out[++i]=='[');
            while(++i<out.size() && ((out[i]>='0'&&out[i]<='9')||out[i]==';')){}
            assert(i<out.size()&&out[i]=='m');
        }
    }
    f.rows=INT32_MAX;
    assert(capture::text(f,true).empty());
    cout<<"PASS UTF-8, ANSI truecolor, wide cells, hidden content and control filtering\n";
}

static void decode(const string &s,const vector<uint32_t> &source,unsigned width,unsigned height) {
    auto be=[&](size_t i) {
        assert(i+4<=s.size());
        uint32_t x=0;for(int k=0;k<4;++k)x=x*256+uint8_t(s[i+k]);return x;
    };
    assert(s.starts_with("\x89PNG\r\n\x1a\n"));
    string packed;
    bool ended=false;
    for(size_t i=8;i<s.size();) {
        unsigned n=be(i);i+=4;
        assert(i+n+8<=s.size()&&!ended);
        assert(crc32(0,reinterpret_cast<const Bytef*>(s.data()+i),n+4)==be(i+4+n));
        if(i==12) {
            assert(s.substr(i,4)=="IHDR"&&n==13&&be(i+4)==width&&be(i+8)==height);
            assert(s.substr(i+12,5)==string("\x08\x02\0\0\0",5));
        } else if(s.substr(i,4)=="IDAT")packed+=s.substr(i+4,n);
        else {assert(s.substr(i,4)=="IEND"&&!n);ended=true;}
        i+=n+8;
    }
    assert(ended);
    vector<uint8_t> raw((width*3+1)*height);
    uLongf count=uLongf(raw.size());
    assert(uncompress(raw.data(),&count,reinterpret_cast<const Bytef*>(packed.data()),uLong(packed.size()))==Z_OK);
    assert(count==raw.size());
    size_t at=0;
    for(unsigned y=0;y<height;++y){
        assert(raw[at++]==1);
        for(unsigned x=0;x<width;++x)for(unsigned k=0;k<3;++k){
            if(x)raw[at]+=raw[at-3];
            assert(raw[at++]==uint8_t(source[y*width+x]>>(16-8*k)));
        }
    }
}
static void pngFormat(){
    vector<uint32_t> p={0x12ff0000,0xff00ff00,0xff0000ff,0xffffffff};
    decode(capture::png(p,2,2),p,2,2);
    assert(capture::png(p,1,1).empty()&&capture::png(p,-1,1).empty());
    assert(capture::png({},16384,16384).empty());
    mt19937 random(778);
    p.resize(511*379);
    for(auto &c:p)c=random();
    decode(capture::png(p,511,379),p,511,379);
    cout<<"PASS PNG dimensions, CRCs, multi-chunk deflate and exact RGB pixels\n";
}
#ifdef _WIN32
static void graphics() {
    auto h=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,32,16,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    assert(h);
    for(bool offscreen:{true,false}){
        Renderer r(h,offscreen);
        Frame f;f.cols=4;f.rows=1;f.cursor=false;f.cells.resize(4);
        for(auto &c:f.cells)c.bg=0x335577;
        auto i=make_shared<Image>();i->x=1;i->y=0;i->cols=2;i->rows=1;
        i->w=2;i->h=1;i->pixels={0xff331100,0xff227744};
        f.images.push_back(i);
        vector<uint32_t> pixels;
        assert(r.capture(f,8,16,pixels)&&pixels.size()==512);
        assert((pixels[0]&0xffffff)==0x335577);
        assert((pixels[10]&0xffffff)==0x331100&&(pixels[21]&0xffffff)==0x227744);
        decode(capture::png(pixels,32,16),pixels,32,16);
        wcout<<L"PASS hidden surface "<<r.name()<<endl;
    }
    DestroyWindow(h);
    auto root=filesystem::temp_directory_path()/(L"Relay-capture-"+to_wstring(random_device{}()));
    assert(filesystem::create_directory(root));
    auto file=root/L"screen.txt";
    assert(capture::publish(file.wstring(),"initial",false));
    assert(!capture::publish(file.wstring(),"rejected",false));
    auto read=[&](){ifstream in(file,ios::binary);string s;getline(in,s);return s;};
    assert(read()=="initial");
    assert(capture::publish(file.wstring(),"confirmed",true));
    assert(read()=="confirmed");
    assert(filesystem::remove(file)&&filesystem::remove(root));
    cout<<"PASS save with and without replacement\n";
}
#endif
int main() {
    textFormats();
    pngFormat();
#ifdef _WIN32
    graphics();
#endif
}
