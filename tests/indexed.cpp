// Independent wire fixtures for the Relay IDX1 terminal decoder.
#include "../src/terminal.hpp"
#include "../src/indexed.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

using namespace relay;
using Bytes = std::vector<uint8_t>;
constexpr int palette = 768, area = 320 * 200, vectors = 20 * 13 * 2;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("line " + std::to_string(__LINE__) + " failed: " #x); } while(false)

static Bytes compressPacket(const Bytes& input) {
    uLongf size = compressBound(input.size());
    Bytes bytes(size);
    CHECK(compress2(bytes.data(), &size, input.data(), input.size(), 1) == Z_OK);
    bytes.resize(size);
    return bytes;
}

static std::string encode(const Bytes& input) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result;
    for (size_t i = 0; i < input.size(); i += 3) {
        unsigned x = unsigned(input[i]) << 16;
        if (i+1 < input.size()) x |= unsigned(input[i+1]) << 8;
        if (i+2 < input.size()) x |= input[i+2];
        result += alphabet[x >> 18];
        result += alphabet[(x >> 12) & 63];
        result += i+1 < input.size() ? alphabet[(x >> 6) & 63] : '=';
        result += i+2 < input.size() ? alphabet[x & 63] : '=';
    }
    return result;
}

static std::string wire(const Bytes& compressed, unsigned id=731,
                        std::string header="f=1001,o=z,s=320,v=200,c=70,r=22") {
    std::string data = encode(compressed), packet;
    for (size_t i = 0; i < data.size(); i += 4096) {
        packet += "\033_G";
        if (!i) packet += "a=T,i=" + std::to_string(id) + ",C=1," + header + ",";
        packet += i+4096 < data.size() ? "q=2,m=1;" : "q=2,m=0;";
        packet += data.substr(i,4096) + "\033\\";
    }
    return packet;
}

static Bytes keyFrame() {
    Bytes key(1+palette+area);
    for (int i=0; i<256; ++i) {
        key[1+3*i] = i;
        key[2+3*i] = 255-i;
        key[3+3*i] = i^91;
    }
    uint32_t value = 1;
    for (int i=0; i<area; ++i) {
        value = value * 1664525u + 1013904223u;
        key[1+palette+i] = value >> 24;
    }
    return key;
}

static void checkPixels(const Image& image, const Bytes& expected, int seq) {
    CHECK(image.indexed && image.indexed->seq==seq);
    CHECK(image.w==320 && image.h==200 && image.pixels.size()==area);
    CHECK(image.indexed->data==expected);
    for (int i=0; i<area; ++i) {
        const int p = 3*expected[palette+i];
        CHECK(image.pixels[i] == (0xff000000u | expected[p]<<16 | expected[p+1]<<8 | expected[p+2]));
    }
}

static void acceptedFrames() {
    Terminal t({});
    const auto key = keyFrame();
    Bytes expected(key.begin()+1,key.end());
    const auto full = wire(compressPacket(key));
    CHECK(full.size()>4096);
    Frame f;
    t.feed("\033[2;4H");
    // Even a complete payload is invisible until its closing escape arrives.
    for (size_t i=0; i+1<full.size(); ++i) t.feed(std::string_view(full.data()+i,1));
    t.snapshot(f); CHECK(f.images.empty());
    t.feed(std::string_view(full.data()+full.size()-1,1));
    t.snapshot(f);
    CHECK(f.images.size()==1);
    const auto held = f.images.front();
    CHECK(held->x==3 && held->y==1 && held->cols==70 && held->rows==22);
    checkPixels(*held,expected,0);
    auto accept = [&](const Bytes& payload) {
        t.feed(wire(compressPacket(payload)));
        auto prev = f.images.front();
        t.snapshot(f); CHECK(f.images.size()==1 && f.images.front()!=prev);
        checkPixels(*f.images.front(),expected,payload[0]);
    };
    accept({1,0});
    Bytes colors(2+palette);
    colors[0]=2; colors[1]=1;
    for(int i=0;i<palette;++i) colors[2+i]=expected[i]=uint8_t(255-expected[i]);
    accept(colors);

    Bytes moved(2+vectors+area);
    moved[0]=3; moved[1]=2;
    // Swap two adjacent tiles, referencing only the last accepted image.
    moved[2]=16; moved[4]=240; moved[5]=255;
    for(int y=0;y<16;++y) for(int x=0;x<16;++x)
        std::swap(expected[palette+320*y+x],expected[palette+320*y+x+16]);
    // Last tile has eight rows and a signed -32768 raw sentinel.
    moved[2+vectors-1]=128;
    for(int y=192;y<200;++y) for(int x=304;x<320;++x)
        moved[2+vectors+320*y+x]=expected[palette+320*y+x]=uint8_t(x+y);
    accept(moved);

    Bytes combined(2+palette+vectors+area);
    combined[0]=4; combined[1]=3;
    for(int i=0;i<palette;++i) combined[2+i]=expected[i]=key[1+i];
    // Exercise the full 0..255 range of predicted values and output symbols.
    for(int i=0;i<area;++i) {
        const int old=expected[palette+i], next=i%256;
        combined[2+palette+vectors+i]=uint8_t(next==old?0:next<old?next+1:next);
        expected[palette+i]=uint8_t(next);
    }
    accept(combined);
    checkPixels(*held,Bytes(key.begin()+1,key.end()),0);
    for(uint8_t i=5;i<=29;++i)accept({i,0});
    auto last=f.images.front();
    t.feed(wire(compressPacket({30,0}))); t.snapshot(f);
    CHECK(f.images.front()==last);
    expected.assign(key.begin()+1,key.end());
    accept(key);
    std::cout<<"PASS fragmented key, immutable references, palette, motion, raw edge, residuals and rollover\n";
}

static void rejectedFrames() {
    Terminal t({});
    Frame f;
    auto key=keyFrame();
    const auto z=compressPacket(key);
    const auto delta=wire(compressPacket({1,0}));
    t.feed(delta); t.snapshot(f); CHECK(f.images.empty());
    t.feed(wire(z)); t.snapshot(f); CHECK(f.images.size()==1);
    auto held=f.images.front();
    auto reject=[&](const std::string& packet){
        t.feed(packet); t.snapshot(f);
        CHECK(f.images.size()==1 && f.images.front()==held);
    };
    reject(wire(z,0));
    reject(wire(z,731,"f=1001,o=z,s=319,v=200,c=70,r=22"));
    reject(wire(z,731,"f=1001,s=320,v=200,c=70,r=22"));
    reject(wire(z,731,"f=1001,o=z,s=320,v=200,c=81,r=22"));
    reject(wire(compressPacket({1,0}),732));
    for(const Bytes& bad:std::vector<Bytes>{{1},{1,1},{1,2},{1,3},{1,4},{1,0,0},{2,0},{0,0}})
        reject(wire(compressPacket(bad)));
    auto corrupt=z; corrupt.pop_back(); reject(wire(corrupt));
    corrupt=z; corrupt.push_back(42); reject(wire(corrupt));
    reject(wire(compressPacket(Bytes(3+palette+vectors+area))));
    key.pop_back(); reject(wire(compressPacket(key)));
    Bytes motion(2+vectors+area); motion[0]=1;motion[1]=2;
    motion[2]=motion[3]=255; // first tile would read before the image
    reject(wire(compressPacket(motion)));
    motion[2]=motion[3]=0;
    motion[2+vectors-2]=1; // last tile would read past the image
    reject(wire(compressPacket(motion)));
    auto pristine=keyFrame(); checkPixels(*held,Bytes(pristine.begin()+1,pristine.end()),0);
    t.feed(delta); t.snapshot(f); CHECK(f.images.front()->indexed->seq==1);
    held=f.images.front(); reject(delta); // stale replay
    std::cout<<"PASS dimensions, size limits, reference identity, sequence, invalid deflate and bounds\n";
}

static void retirement() {
    Terminal t({});
    Frame f;
    const auto full=wire(compressPacket(keyFrame()));
    const auto delta=wire(compressPacket({1,0}));
    for(auto s:{"\033_Ga=d,d=I,i=731,q=2;\033\\","\033[2J","\033c","resize"}) {
        t.feed(full); t.snapshot(f); CHECK(f.images.size()==1);
        if(std::string_view(s)=="resize")t.resize(100,35,8,16); else t.feed(s);
        t.feed(delta); t.snapshot(f); CHECK(f.images.empty());
    }
    t.feed(full); t.feed("\033_Ga=T,i=731,f=24,s=1,v=1,c=1,r=1,q=2;/wAA\033\\");
    t.feed(delta); t.snapshot(f);
    CHECK(f.images.size()==1 && !f.images[0]->indexed && f.images[0]->pixels[0]==0xffff0000u);
    t.feed(full); t.feed(delta); t.snapshot(f); CHECK(f.images[0]->indexed->seq==1);
    Terminal plain({80,25,8,16,false,false,24});
    plain.feed(full); plain.snapshot(f); CHECK(f.images.empty());
    std::cout<<"PASS delete, clear, reset, resize, RGB replacement, key recovery and text-only mode\n";
}

int main() try { acceptedFrames(); rejectedFrames(); retirement(); }
catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
