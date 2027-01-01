// c++ -std=c++20 -O2 tests/emulation.cpp src/terminal.cpp -lz -o emulation
#include "../src/terminal.hpp"
#include <iostream>
#include <stdexcept>
#include <random>
#include <tuple>
using namespace relay;
using namespace std::literals;
#define CHECK(x) do{if(!(x))throw std::runtime_error("line "+std::to_string(__LINE__)+": " #x);}while(0)
static void fragment(Terminal& term,std::string_view data){
    for(char c:data)term.feed({&c,1});
}
static void textTest(){
    Terminal t({8,3});
    Frame f;
    fragment(t,"e\xcc\x81\xcc\xa7\xcc\x89漢\xcc\x81");t.snapshot(f);
    CHECK(f.cx==3&&f.cells[0].mark[0]==0x301&&f.cells[0].mark[1]==0x327&&f.cells[1].mark[0]==0x301);
    t.feed("\033[8GA\xcc\x81");t.snapshot(f);
    CHECK(f.cx==7&&f.cells[7].mark[0]==0x301);
    fragment(t,"\033c\033]8;id=x;https://example.org/\033\\ABC\033]8;;\007.");
    t.snapshot(f);CHECK(f.links&&f.links->size()==1&&f.links->at(0)=="https://example.org/");
    CHECK(f.cells[0].link==1&&f.cells[2].link==1&&!f.cells[3].link);
    auto saved=f.links;
    t.feed("\033]8;;http://test.invalid\007D\033]8;;file:///etc/passwd\007E");t.snapshot(f);
    CHECK(saved->size()==1&&f.links->size()==2&&f.cells[4].link==2&&!f.cells[5].link);
    t.feed("\033[?5h");auto old=f.cells[1];t.snapshot(f);CHECK(old.bg==f.cells[1].fg&&old.fg==f.cells[1].bg);
    t.feed("\033c");t.snapshot(f);CHECK(!f.links&&!f.cells.front().link);
    std::cout<<"PASS combining, wide glyphs, immutable OSC 8 URLs and reverse screen\n";
}
static void decTest(){
    std::string tx;
    Options opts{12,4};opts.dec=3;
    Terminal t(opts,[&](std::string_view s){tx+=s;});Frame f;
    fragment(t,"\033[c");CHECK(tx.starts_with("\033[?63;"));tx.clear();
    t.feed("\033[62;1\"p\033Z");CHECK(tx.starts_with("\033[?62;"));tx.clear();
    fragment(t,"\2332;2H\033*0\033Nq#\033(A#\033(B#\205\033=\033[20h");
    t.snapshot(f);
    CHECK(f.cy==2&&f.cx==0&&f.cells[13].ch==U'─'&&f.cells[14].ch=='#'&&f.cells[15].ch==U'£'&&f.cells[16].ch=='#');
    CHECK(t.modes().appKeypad&&t.modes().newline);
    t.feed("\033[1\"qK\033[0\"qX\033[?2K");t.snapshot(f);
    CHECK(f.cells[24].ch=='K'&&f.cells[25].ch==' ');
    t.feed("\033[2;3r\220$qr\234");CHECK(tx=="\033P1$r2;3r\033\\");
    t.feed("\033#8");t.snapshot(f);for(auto &c:f.cells)CHECK(c.ch=='E');
    t.feed("\033[!p");CHECK(!t.modes().appKeypad&&!t.modes().newline);
    std::cout<<"PASS VT220/320 C1, shifts, DECSCL, DECSCA, selective erase, DECRQSS, DECALN and soft reset\n";
}
static void lineTest(){
    std::string tx;
    Options opts{10,4};opts.dec=1;
    Terminal t(opts,[&](std::string_view s){tx+=s;});Frame f;
    fragment(t,"abcdefghi\033#6\033[6n");
    t.snapshot(f);
    CHECK(tx=="\033[1;5R"&&f.cx==8&&f.cells[8].ch=='e'&&f.cells[8].attr==16&&f.cells[9].attr==32);
    t.feed("\033#5");t.snapshot(f);CHECK(f.cells[4].ch=='e'&&f.cells[5].ch==' '&&f.cx==4);
    fragment(t,"\033[2J\033[H\033#3HELLO\033E\033#4HELLO!\033[6n");
    t.snapshot(f);
    CHECK(f.cells[0].attr==(128|16)&&f.cells[10].attr==(256|16)&&f.cells[18].ch=='O');
    CHECK(f.cy==2&&f.cx==1&&f.cells[20].ch=='!'&&tx.ends_with("\033[3;2R"));
    t.feed("\033[1;3H\033[P\033[@T");t.snapshot(f);
    CHECK(f.cells[4].ch=='T'&&f.cells[6].ch=='L'&&f.cells[8].ch=='O');
    t.feed("\033[4;10H\033D");t.snapshot(f);
    CHECK((f.cells[0].attr&256)&&!f.cells[30].attr&&t.historySize()==1);
    t.snapshot(f,1);CHECK(f.cells[0].attr&128);
    t.feed("\033[4;10H\0337\033#6\0338\033[PZ");t.snapshot(f);
    CHECK(f.cx==8&&f.cells[38].ch=='Z');
    t.resize(3,4,8,16);t.feed("\0338\033[5@\tY");t.snapshot(f);
    CHECK(f.cx==0&&f.cells[9].ch=='Y'&&f.cells[10].attr==32&&!f.cells[11].attr);
    t.resize(1,4,8,16);t.feed("\0338\033#3Z");t.snapshot(f);
    CHECK(f.cx==0&&f.cells[3].ch=='Z');
    t.feed("\033[2J");t.resize(10,4,8,16);t.snapshot(f);
    for(auto& c:f.cells)CHECK(!c.attr&&c.ch==' ');
    std::cout<<"PASS DEC double-size editing, CPR, wrap, scrollback, resize and erasure\n";
}
static void designationTest(){
    Options opts{32,4};opts.dec=3;Frame f;std::string tx;
    Terminal t(opts,[&](std::string_view s){tx+=s;});
    fragment(t,"\033[?42h\033[?42$p\033(A#\033(4@\033(C]\033(R@\033(Q^\033(K~\033(Y~"
               "\033(E[\033(%6}\033(Z\\\033(H@\033(=_\033(B#");
    t.snapshot(f);
    CHECK(tx=="\033[?42;1$y");
    int i=0;for(char32_t ch:U"£¾ÅàîßìÆõÑÉè#"sv)CHECK(f.cells[i++].ch==ch);
    fragment(t,"\033[?42l\033(0q\0337\033(BX\0338x\033(B\033*%5\033Nw\033}\327\033-A\033~\327"
               "\033+0\033|\361\033+B\361\033[2;1H\033_K\234!");
    t.snapshot(f);
    for(char32_t ch:U"─│œŒ×─q"sv)CHECK(f.cells[i++].ch==ch);
    CHECK(f.cells[32].ch=='!');
    std::cout<<"PASS 12 Latin NRC sets, graphics, supplemental characters, GL/GR and 8-bit ST\n";
}
static void reportsTest(){
    Options opts{20,5};opts.dec=3;Frame f;std::string tx;
    Terminal t(opts,[&](std::string_view s){tx+=s;});
    fragment(t,"\033[2;4r\033[?6h\033[99;9H\033[2E\033[?6n\033[99F\033[6n\033[1\"q\033P$q\"q\033\\");
    CHECK(tx=="\033[?3;1R\033[1;1R\033P1$r1\"q\033\\");tx.clear();
    fragment(t,"\033 G\033[5n\033P$q\"p\033\\\033 F\033[5n");
    CHECK(tx=="\2330n\2201$r63;0\"p\234\033[0n");tx.clear();
    fragment(t,"\033[2$w\033P2$t3/7/18\033\\\033P2$t4/0\033\\\033[2$w\r\t\t\033[6n");
    CHECK(tx=="\033P2$u9/17\033\\\033P2$u3/7/18\033\\\033[1;7R");tx.clear();
    fragment(t,"\033[62;2\"p\033[5n\033[61;1\"p\033[5n\033[c");
    CHECK(tx=="\2330n\033[0n\033[?1;2c");
    t.feed("\033[?6h\033[4;\0075H\033[1;1\030X");t.snapshot(f);
    CHECK(f.cy==3&&f.cells[64].ch=='X');
    std::cout<<"PASS origin-relative status, C1 transmit mode, tab report/restore, embedded control and cancel\n";
}
static void legacyTest(){
    Options o{40,25};o.legacy=1;
    Terminal pet(o);Frame f;
    fragment(pet,"\223\005ABC\034\022\241\222\016A\301\r\216\141\243\341");
    pet.snapshot(f);CHECK(f.cells[0].ch=='A'&&f.cells[0].fg==0xffffff);
    CHECK(f.cells[3].bg==0x883932&&f.cells[3].ch==U'▌');
    CHECK(f.cells[4].ch=='a'&&f.cells[5].ch=='A'&&f.cells[40].ch==U'♠');
    CHECK(f.cells[41].ch==U'▔'&&f.cells[42].ch==U'▌');
    o.legacy=2;Terminal at(o);
    fragment(at,"\175ABC\233\301A\033\034\000"sv);
    at.snapshot(f);CHECK(f.cells[0].ch=='A'&&f.cells[40].fg==f.cells[41].bg&&f.cells[40].ch=='A');
    CHECK(f.cells[42].ch==U'↑'&&f.cells[43].ch==U'♥');
    std::cout<<"PASS PETSCII and ATASCII controls, high bit, alternate case and escaped graphics\n";
}
static void graphicsTest(){
    Terminal t({80,25,8,16});Frame f;
    fragment(t,"\033P0;0;0q\"1;1;4;6#1;2;100;0;0!4~$#2;2;0;100;0@\033\\");
    t.snapshot(f);
    CHECK(f.images.size()==1&&f.images[0]->w==4&&f.images[0]->h==6);
    CHECK(f.images[0]->pixels[0]==0xff00ff00&&f.images[0]->pixels[1]==0xffff0000);
    t.feed("\033[2J\033Pq!999999~\033\\\033Pq#999;2;0;0;0@\033\\");t.snapshot(f);CHECK(f.images.empty());
    std::string packet="\033]1337;File=inline=1;width=4;height=2:iVBORw0KGgoAAAANSUhEUgAAAAIAAAABCAYAAAD0In+KAAAADklEQVR4nGP4z8DwHwQBEPgD/U6VwW8AAAAASUVORK5CYII=\007";
    fragment(t,packet);t.snapshot(f);
    CHECK(f.images.size()==1&&f.images[0]->cols==4&&f.images[0]->rows==2);
    CHECK(f.images[0]->pixels[0]==0xffff0000&&f.images[0]->pixels[1]==0xff00ff00);
    packet[packet.size()-6]='A';t.feed("\033[2J"+packet);t.snapshot(f);CHECK(f.images.empty());
    Options o;o.rip=true;
    Terminal rip(o);
    fragment(rip,"!|*|c04|L00000400|S0102|B0A0A0F0F\r\n");rip.snapshot(f);
    CHECK(f.images.size()==1&&f.images[0]->w==640&&f.images[0]->pixels[4]==0xffaa0000);
    auto img=f.images[0];CHECK(img->pixels[10*640+10]==0xff00aa00);
    rip.feed("!|c01|X0400\r\n");rip.snapshot(f);CHECK(img->pixels[4]==0xffaa0000&&f.images[0]->pixels[4]==0xff0000aa);
    rip.feed("\033[2J");rip.snapshot(f);CHECK(f.images.empty());
    std::cout<<"PASS fragmented Sixel and iTerm2 PNG, malformed payloads and immutable RIP raster\n";
}
static void ripTest(){
    Options opts{80,43,8,8,true,true,16};opts.rip=true;
    Frame f;std::string tx;
    Terminal t(opts,[&](std::string_view data){tx+=data;});
    auto pixel=[&](int x,int y){return f.images[0]->pixels[640*y+x];};
    fragment(t,"Literal !|*\r\n");t.snapshot(f);CHECK(f.images.empty());
    fragment(t,"\033[0!\033[1!!|*\r\n\033[2!!|*|S0102|B0000HR9P|w0101020210|e\r\n");
    t.snapshot(f);CHECK(tx=="RIPSCRIP015400"&&f.images.size()==1&&!f.cursor);tx.clear();
    CHECK(pixel(7,7)==0xff00aa00&&pixel(8,8)==0xff000000&&pixel(24,24)==0xff00aa00);
    auto before=f.images[0];
    fragment(t,"\033[41m  \033[44m  \033[6n");t.snapshot(f);
    CHECK(tx=="\033[2;2R"&&pixel(8,8)==0xffaa0000&&pixel(16,16)==0xff0000aa);
    CHECK(before->pixels[640*8+8]==0xff000000);tx.clear();
    fragment(t,"\033[43m \033[6n");t.snapshot(f);
    CHECK(tx=="\033[2;2R"&&pixel(8,8)==0xff0000aa&&pixel(8,16)==0xffaa5500);tx.clear();
    fragment(t,"\001|w0101020200\r\n\033[41m   \033[6n");t.snapshot(f);
    CHECK(tx=="\033[2;2R"&&pixel(8,8)==0xff0000aa&&pixel(16,16)==0xffaa0000);tx.clear();
    fragment(t,"\002|H|g0101|>\r\n\033[6n");t.snapshot(f);
    CHECK(tx=="\033[2;2R"&&pixel(8,16)==0xffaa5500&&pixel(16,16)==0xff000000);tx.clear();
    fragment(t,"\033[45m\033[2J\033[H\033[97mA");t.snapshot(f);
    CHECK(pixel(8,16)==0xffaa00aa&&pixel(7,8)==0xff00aa00);
    bool ink=false;
    for(int y=8;y<16;++y)for(int x=8;x<16;++x)ink|=pixel(x,y)==0xffffffff;
    CHECK(ink);
    fragment(t,"\001|w0000000000\r\n\033[42m\033[2Jhidden");t.snapshot(f);
    CHECK(pixel(8,16)==0xffaa00aa);
    // Every supported cell size, including the bottom-right screen edge.
    for(auto [location,size,w,h]:{std::tuple{"2716",0,8,8},std::tuple{"2I16",1,7,8},
            std::tuple{"270O",2,8,14},std::tuple{"2I0O",3,7,14},std::tuple{"130O",4,16,14}}){
        std::string last(location);
        fragment(t,"\001|*|w"+last+last+"1"+std::to_string(size)+"\r\n\033[42mX\033[41m ");
        t.snapshot(f);CHECK(pixel(640/w*w-1,350/h*h-1)==0xffaa0000);
    }
    fragment(t,"\001|*|1D00200CITY,6:?City?London|1M00000009090000000go $CITY$^M\r\n");
    t.snapshot(f);CHECK(f.regions.size()==1&&tx.empty()&&f.regions[0].inputs.size()==1);
    auto action=f.regions[0];action.inputs[0].value="Paris";
    CHECK(t.activateRip(action)&&tx=="go Paris\r");tx.clear();
    fragment(t,"!|1K|1M00000009090100000a\\\r\nb^m\r\n");t.snapshot(f);
    CHECK(!t.activateRip(action)&&tx.empty());
    CHECK(t.activateRip(f.regions[0])&&tx=="ab\r");t.snapshot(f);
    CHECK(f.images.empty()&&f.regions.empty());
    tx.clear();
    t.feed("!|"+std::string(33000,'X')+"\033[0!\001|*\r\n");t.snapshot(f);
    CHECK(tx.empty()&&f.images.empty());
    t.feed("!|1M00000009090000000a\\\\\r\n");t.snapshot(f);
    CHECK(f.regions.size()==1&&f.regions[0].command=="a\\");
    std::cout<<"PASS mixed RIP/ANSI, overlap, cell geometry, scrolling, clipping, control prefixes and deliberate submit\n";
}
static void audioTest(){
    Terminal t({});std::vector<std::string> packets;
    t.setAudio([&](std::string_view s){packets.emplace_back(s);});
    fragment(t,"\033[|T120\016\033[NMST110\016\033[=2M\033[MF\016\033[=0M\033[M");
    CHECK(packets.size()==3&&packets[0]=="T120"&&packets[1]=="MST110"&&packets[2]=="MF");
    std::string p="SyncTERM:A;Flush;C=2";
    fragment(t,"\033_"+p+"\033\\");CHECK(packets.size()==4&&packets[3]==p);
    t.feed("\033_S");t.feed("yncTERM:A;"+std::string(8000,'Q')+"\033\\");CHECK(packets.back().size()==8011);
    std::cout<<"PASS CTerm music mode selection, default Delete Line and audio APC framing\n";
}
int main(){textTest();decTest();lineTest();designationTest();reportsTest();legacyTest();graphicsTest();ripTest();audioTest();}
