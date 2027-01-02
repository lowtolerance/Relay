#include "terminal.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace relay;
struct EmptyEngine final : rbi::Decoder {
    void start(rbi::Bytes) override {}
    void draw(rbi::Bytes,Image&) override {}
    void reset() noexcept override {}
};
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
static std::u32string screen(const Frame& f){
    std::u32string s;
    for(auto& c:f.cells)if(!(c.attr&32))s+=c.ch;
    return s;
}
int main()try{
    std::ifstream in("build/store.txt",std::ios::binary);
    std::vector<std::string> lines;
    for(std::string line;std::getline(in,line);)lines.push_back(line);
    check(lines.size()==13,"Run node tests/store.mjs");
    std::string reply;
    Options opts;opts.cols=100;opts.rows=30;
    Terminal t(opts,[&](auto text){reply+=text;});
    t.setRbi(std::make_unique<EmptyEngine>());
    t.feed("Before\033[>q");
    check(reply.find(" TAFS1")!=reply.npos,"TAFS1 capability");
    reply.clear();
    for(int i=0;i<=2;++i)for(auto c:lines[i])t.feed(std::string_view(&c,1));
    check(reply==lines[3],"view request");
    Frame f;
    t.snapshot(f);
    check(screen(f).starts_with(U"Before"),"ANSI until view received");
    auto changed=lines[4];
    changed.replace(changed.find("NIGHTLINE"),9,"WRONGVIEW");
    t.feed(changed);t.snapshot(f);check(screen(f).starts_with(U"Before"),"bad view ignored");
    t.feed(lines[4]);t.snapshot(f);
    auto has=[&](std::u32string_view s){return screen(f).find(s)!=std::u32string::npos;};
    check(has(U"NIGHTLINE") && has(U"200 online") && has(U"History line 199") && has(U"#main · 1"),"view and multi-part state");
    check(f.cells[0].bg==0x1d2036 && f.cells[0].fg==0xffcb6b && (f.cells[0].attr&1),"span style");
    reply.clear();
    t.feed(lines[5]+lines[6]);t.snapshot(f);
    check(has(U"Ada…") && has(U"01:01") && has(U"hello \"world\" \\ 雪 🌲[2J") && has(U"writing") && f.cursor && f.cx==10,"typed, escaped and wide text");
    auto valid=f.cells;
    t.feed(lines[7]+lines[7]);t.snapshot(f);
    check(reply=="\033_TAFS1;0;[\"r\",1]\033\\" && f.cells==valid,"bad checksum preserves state and asks once");
    t.feed(lines[8]);t.snapshot(f);check(has(U"Good frame"),"snapshot recovery");
    t.feed(lines[9]+lines[10]);t.snapshot(f);check(has(U"Merged")&&has(U"Bea")&&!has(U"Ada…"),"catch-up");
    t.resize(80,25,8,16);t.snapshot(f);check(has(U"writing")&&!has(U"#main · 1"),"responsive view");
    t.feed(lines[11]+lines[12]);t.snapshot(f);check(screen(f).starts_with(U"Before"),"return to ANSI");
    opts.colors=16;reply.clear();Terminal plain(opts,[&](auto s){reply+=s;});
    plain.setRbi(std::make_unique<EmptyEngine>());
    plain.feed("Plain\033[>q"+lines[0]+lines[1]+lines[2]+lines[4]);plain.snapshot(f);
    check(reply.find("TAFS1")==reply.npos && screen(f).starts_with(U"Plain"),"ANSI 16 fallback");
    std::cout<<"PASS TAFS1 negotiation, chat, checksums, catch-up, resize and ANSI fallback\n";
}catch(const std::exception& e){std::cerr<<"FAIL "<<e.what()<<'\n';return 1;}
