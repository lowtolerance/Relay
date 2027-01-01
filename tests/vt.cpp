// Build: g++ -O3 -std=c++20 tests/vt.cpp src/terminal.cpp -lz -o build/test-vt
// Run: build/test-vt assets/bitmap.taf (regenerate packets via tests/workloads.mjs)
#include "../src/terminal.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace relay;
using namespace std::literals;
#define CHECK(x) do { if (!(x)) throw std::runtime_error("line "+std::to_string(__LINE__)+" failed: " #x); } while(false)

static std::string apc(std::string_view p) {
    return "\033_G"+std::string(p)+"\033\\";
}
static void fragmented(Terminal& t,std::string_view bytes) {
    for(char ch:bytes)t.feed(std::string_view(&ch,1));
}
static void modesTest() {
    std::string replies;
    Terminal t({80,25,9,17},[&](std::string_view s){replies+=s;});
    const std::string da="\033[?62;4;22c";
    fragmented(t,"\033[c\033[>0q\033[16t\033[?u\033[?1004$p\033[?1006$p\033[?1016$p\033[?2004$p\033[?2026$p"+
               apc("i=2147483646,s=1,v=1,a=q,t=d,f=24;AAAA")+"\033[c");
    CHECK(replies==da+"\033P>|TAF Relay Native IDX1\033\\\033[6;17;9t\033[?0u\033[?1004;2$y\033[?1006;2$y"
          "\033[?1016;2$y\033[?2004;2$y\033[?2026;2$y"+apc("i=2147483646;OK")+da);
    t.feed("\033[?1006h\033[?1016h\033[?1003h\033[?1004h\033[?2004h\033[?1h\033[>31u\033[?2026h");
    auto m=t.modes();
    CHECK(m.sgr && m.pixel && m.focus && m.bracketed && m.appCursor && m.kitty==31 && m.mouse==1003);
    CHECK(t.synchronized());
    t.feed("\033[?2026l\033[>3u\033[=16;2u");
    CHECK(t.modes().kitty==19 && !t.synchronized());
    t.feed("\033[<u");CHECK(t.modes().kitty==31);
    t.feed("\033[<u\033[?1006l\033[?1016l\033[?1003l\033[?1004l\033[?2004l\033[?1l");
    m=t.modes();
    CHECK(!m.sgr && !m.pixel && !m.focus && !m.bracketed && !m.appCursor && !m.kitty && !m.mouse);
    t.feed("\033[>1u\033[>2u\033[>3u\033[<2u");CHECK(t.modes().kitty==1);
    t.feed("\033[<42u");CHECK(t.modes().kitty==0);
    replies.clear();
    t.feed("\033[4;12H\033[6n\033[5n");
    CHECK(replies=="\033[4;12R\033[0n");
    Terminal classic({80,25,8,16,true,false,16},[&](std::string_view){CHECK(false);});
    classic.feed(apc("i=1,s=1,v=1,a=q,t=d,f=24;AAAA"));
    std::cout<<"PASS discovery, ordered Kitty probe, DECRQM, keyboard, focus and mouse modes\n";
}
static void ansiTest() {
    Terminal t({8,3});
    Frame f;
    t.feed("\033[?25l\033[1;4;38;2;9;133;44;48;5;160mX\033[0m\033[91;46mB");
    t.snapshot(f);
    CHECK(!f.cursor && f.cx==2 && f.cy==0 && f.cells[0].fg==0x09852c && f.cells[0].bg==0xd70000);
    CHECK(f.cells[0].attr==3 && f.cells[1].fg==0xff5555 && f.cells[1].bg==0x00aaaa);
    auto before=f.revisions;
    t.feed("\033[2;2H\033[0;38:2::1:2:3mDE");t.snapshot(f);
    CHECK(f.cells[9].fg==0x010203);
    CHECK(f.revisions[0]==before[0] && f.revisions[1]!=before[1] && f.revisions[2]==before[2]);
    before=f.revisions;
    t.feed("\033[2;2HDE");t.snapshot(f);CHECK(f.revisions==before);
    t.feed("\033[2;2H\033[2@FG\033[1P");t.snapshot(f);
    CHECK(f.cells[9].ch=='F' && f.cells[10].ch=='G' && f.cells[11].ch=='E');
    t.feed("\033[2K\033[2;8HW");t.snapshot(f);CHECK(f.cells[9].ch==' '&&f.cells[15].ch=='W'&&f.cy==1);
    t.feed("x");t.snapshot(f);CHECK(f.cy==2 && f.cx==1 && f.cells[16].ch=='x');
    t.feed("\033[?7l\033[1;8HXYZ");t.snapshot(f);CHECK(f.cells[7].ch=='Z' && f.cy==0);
    t.feed("\033[?1049hALT\033[?25h");t.snapshot(f);CHECK(f.cells[0].ch=='A'&&f.cursor);
    t.feed("\033[?1049l");t.snapshot(f);CHECK(f.cells[0].ch=='X'&&f.cells[7].ch=='Z'&&f.cx==7);
    fragmented(t,"\033c\033(0lqk\033(B\033[2;1H漢R▀");
    t.snapshot(f);
    CHECK(f.cells[0].ch==U'┌'&&f.cells[1].ch==U'─'&&f.cells[2].ch==U'┐');
    CHECK(f.cells[8].attr==16 && f.cells[9].attr==32 && f.cells[10].ch=='R' && f.cells[11].ch==U'▀');
    t.feed("\033[2;2HQ");t.snapshot(f);CHECK(f.cells[8].ch==' '&&f.cells[9].ch=='Q');
    t.feed("\033[2;1H\xf0\x9f\033[0mA");t.snapshot(f);CHECK(f.cells[8].ch==0xfffd && f.cells[9].ch=='A');
    int bells=0;t.setBell([&]{++bells;});
    fragmented(t,"\033c\033]52;c;ZFBw\007\033Pignored\033\\OK\007");t.snapshot(f);
    CHECK(f.cx==2 && f.cells[1].ch=='K'&&bells==1);
    Terminal classic({8,3,8,16,true,false,16});
    classic.feed("\033[31;1m\xda\xc4\xbf\xdb\xdf");classic.snapshot(f);
    CHECK(f.cells[0].ch==U'┌'&&f.cells[1].ch==U'─'&&f.cells[2].ch==U'┐'&&f.cells[3].ch==U'█'&&f.cells[4].ch==U'▀');
    CHECK(f.cells[0].fg==0xff5555);
    std::cout<<"PASS UTF-8, CP437, color, cursor, alternate screen, wrapping, revisions and OSC isolation\n";
}
static void historyTest() {
    Terminal t({5,3});Frame f;
    t.feed("one\r\ntwo\r\nthree\r\nfour");t.snapshot(f);
    CHECK(t.historySize()==1 && f.cells[0].ch=='t' && f.cells[10].ch=='f');
    t.snapshot(f,1);CHECK(f.cells[0].ch=='o'&& !f.cursor);
    t.resize(12,4,12,22);t.snapshot(f,1);CHECK(f.cells[0].ch=='o' && f.cells[5].ch==' ');
    t.feed("\033[?1049h");CHECK(t.historySize()==0);
    t.feed("\033[?1049l");CHECK(t.historySize()==1);
    t.feed("\033[3J");CHECK(!t.historySize());
    t.feed("\033c1\033[2;1H2\033[3;1H3\033[4;1H4\033[2;3r\033[3;1H\n");t.snapshot(f);
    CHECK(f.cells[0].ch=='1'&&f.cells[12].ch=='3'&&f.cells[24].ch==' '&&f.cells[36].ch=='4'&&!t.historySize());
    t.feed("\033c");
    for(int i=0;i<10000;i++)t.feed("line\r\n");
    CHECK(t.historySize()==8192);
    t.feed("\033c1\r\n2\r\n3\r\n4\r\n5");CHECK(t.historySize()==1);
    std::cout<<"PASS bounded scrollback, resize, regions and reset\n";
}
static void imageTest() {
    Terminal t({});Frame f;
    const auto one=apc("a=T,i=11,f=24,c=2,r=3,s=2,v=1,m=1,q=2;/wAA")+apc("q=2,m=0;AP8A");
    fragmented(t,"X\0337\033[3;5H"+one+"\0338Y");t.snapshot(f);
    CHECK(f.images.size()==1 && f.cx==2 && f.cells[1].ch=='Y');
    auto held=f.images.front();
    CHECK(held->pixels[0]==0xffff0000 && held->pixels[1]==0xff00ff00 && held->x==4 && held->y==2);
    t.feed(apc("a=T,i=11,f=24,c=1,r=1,s=1,v=1,q=2;AQID"));t.snapshot(f);
    CHECK(f.images.size()==1 && f.images.front()->pixels.front()==0xff010203 && held->pixels[0]==0xffff0000);
    t.feed(apc("a=d,d=I,q=2,i=11;"));t.snapshot(f);CHECK(f.images.empty());
    const auto malformed=apc("a=T,i=1,f=24,c=1,r=1,s=1,v=1,q=2;AB=C")+
        apc("a=T,i=1,f=24,c=1,r=1,s=65536,v=65536,q=2;AAAA")+
        apc("a=T,i=1,t=f,f=24,c=1,r=1,s=1,v=1,q=2;AAAA")+
        apc("a=T,i=1,f=24,c=1,r=1,s=1,v=1,o=z,q=2;AAAA")+
        apc(std::string(80000,'x'));
    t.feed(malformed);t.snapshot(f);CHECK(f.images.empty());
    t.feed(one);t.resize(90,50,10,20);t.snapshot(f);CHECK(f.images.empty());
    t.feed(one+"\033[2J");t.snapshot(f);CHECK(f.images.empty());
    std::cout<<"PASS fragmented RGB, save/restore placement, immutable replacement, bounds and deletion\n";
}
static void replay(const char* path) {
    std::ifstream file(path,std::ios::binary);
    const std::string payload{std::istreambuf_iterator<char>(file),{}};
    CHECK(!payload.empty());
    Terminal t({120,40,8,16});Frame f;
    for(size_t i=0;i<payload.size();i+=137)
        t.feed(std::string_view(payload).substr(i,137));
    t.snapshot(f);
    CHECK(f.images.size()==1 && f.images[0]->id==731 && f.images[0]->w==320 && f.images[0]->h==200);
    for(unsigned i=0;i<64000;i++) {
        unsigned x=i%320,y=i/320;
        unsigned p=(((x^y)&248)<<8)|(((y*7)&252)<<3)|(((x*3)&255)>>3);
        uint32_t expect=0xff000000u|((p>>11)*255/31<<16)|(((p>>5)&63)*255/63<<8)|((p&31)*255/31);
        CHECK(f.images[0]->pixels[i]==expect);
    }
    std::cout<<"PASS real TAF RGB565 frame, 64000 pixels verified, "<<payload.size()
             <<" wire bytes delivered in 137-byte chunks\n";
}
int main(int argc,char** argv) {
    modesTest();ansiTest();historyTest();imageTest();
    if(argc==2)replay(argv[1]);
}

