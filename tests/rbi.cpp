#include "terminal.hpp"
#include "rbi_engine.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
using namespace relay;
namespace {
std::string contents(const char *name) {
    std::ifstream f(name, std::ios::binary);
    if (!f) throw std::runtime_error(name);
    return {std::istreambuf_iterator<char>(f), {}};
}
void check(bool ok, const char *reason) {
    if(!ok) throw std::runtime_error(reason);
}
}
int main() try {
    std::ifstream in("build/rbi-cases.txt", std::ios::binary);
    std::vector<std::string> cases;
    for (std::string s; std::getline(in,s);) cases.push_back(std::move(s));
    check(cases.size()==19,"run node tests/rbi-cases.mjs");
    auto code = contents("rbi/engine.js");
    std::string reply;
    auto send = [&](std::string_view s){reply+=s;};
    const std::string probe="\033[>q", ack="\033_RBI1;A;42;0\033\\", nack="\033_RBI1;N;42;";
    Frame f;
    for(int mode=0; mode<3; ++mode) {
        Options opts;
        if(mode==0)opts.graphics=false;
        if(mode==1)opts.colors=16;
        Terminal limited(opts,send);
        if(mode!=2)limited.setRbi(rbi::decoder(code));
        reply.clear();
        limited.feed(probe+cases[0]+cases[1]+"ok");
        limited.snapshot(f);
        check(reply.find("RBI1")==std::string::npos && f.images.empty() && f.cells[0].ch=='o',"fallback");
    }
    std::vector<RbiFrame> states;
    size_t audio=0,stops=0;
    Terminal t({},send);
    t.setRbi(rbi::decoder(code,[&](const int16_t* data,size_t count,int rate,int sides){
        if (!data) { ++stops; return; }
        check(rate==48000&&sides==2&&count==1600,"PCM format");
        audio+=count;
    }));
    t.setRbiState([&](const RbiFrame& state){states.push_back(state);});
    auto feed=[&](std::string_view data){
        reply.clear();
        for (char c:data)t.feed({&c,1});
        t.snapshot(f);
    };
    feed(probe);
    check(reply.find("IDX1 RBI1")!=std::string::npos,"probe");
    feed(cases[0]);
    check(reply==ack && f.images.empty(),"setup receipt");
    feed(cases[1]);
    check(f.images.size()==1 && !f.cursor && audio==1600 && states.size()==1,"first frame");
    auto first=f.images.front();
    check(first->rbi->session==42 && first->rbi->sequence==1 && first->rbi->snapshot &&
          first->rbi->state==std::vector<uint8_t>({3,0,255,27}),"snapshot");
    feed(cases[12]);
    check(reply.starts_with("\033_RBI1;N;43;") && f.images.front()==first,"foreign session");
    feed(cases[2]+cases[3]);
    check(audio==4800 && states.size()==3 && !states[1].snapshot &&
          states[1].state==std::vector<uint8_t>({9,7}) && states[2].state.empty(),"coalesced delta");
    check(f.images[0]->rbi->sequence==3 && first->rbi->sequence==1,"immutable state");
    feed(cases[4]);
    check(f.images.empty()&&f.cursor&&stops,"clean end");
    for (auto i:{6,7,13}) {
        feed(cases[i]);
        check(reply.starts_with(nack)&&f.images.empty(),"reject unsupported setup");
    }
    for (auto i:{3,1,5,8,11}) {
        feed(cases[0]);
        check(reply==ack,"fresh setup");
        if(i==11) feed(cases[10]);
        else if(i!=8) feed(cases[1]);
        if(i==5) feed(cases[2]);
        const auto old=f.images;
        const auto accepted=states.size();
        feed(cases[i]);
        check(reply.starts_with(nack) && f.images==old && states.size()==accepted,"gap, duplicate, CRC, deflate or chunk order");
        feed(cases[2]);
        check(reply.starts_with(nack) && f.images==old && states.size()==accepted,"unsynchronized");
    }
    // The text behind a picture can change without ending the picture.
    feed(probe);
    check(reply.find(" VIEW1")!=std::string::npos,"view token");
    feed(cases[17]+cases[18]);
    check(reply.empty() && !f.rbiText && !f.rbiTexts,"view messages without a picture");
    feed(cases[0]+cases[1]);
    check(!f.rbiText && !f.rbiTexts,"ordinary host");
    feed(cases[17]);
    check(reply.empty() && f.rbiText==42 && !f.rbiTexts,"host announces text");
    feed("\033[1;1HText\033[2;1H\033[K"+cases[18]);
    check(f.images.size()==1 && f.rbiTexts==1 && f.cells[0].ch=='T' && f.cells[3].ch=='t',"text arrives behind the picture");
    feed(cases[2]);
    check(f.images.at(0)->rbi->sequence==2 && f.rbiText==42 && f.rbiTexts==1,"a new frame keeps the count");
    feed(cases[4]);
    check(!f.rbiText && f.images.empty(),"picture ends");
    feed(cases[15]);
    check(reply==ack,"large picture");
    feed(cases[16]);
    check(reply.starts_with(nack),"picture over the limit");
    feed(cases[0]+cases[9]);
    check(reply==ack && f.images.at(0)->rbi->state.size()==65536,"64 KiB state across APCs");
    t.resize(100,32,8,16);
    feed(cases[2]);
    check(f.images.empty()&&reply.starts_with(nack),"resize");
    feed(cases[0]+cases[1]+"\033[2J"+cases[2]);
    check(f.images.empty()&&reply.find(nack)!=std::string::npos,"clear");
    feed(cases[0]+cases[1]+"\033c"+cases[2]);
    check(f.images.empty()&&reply.find(nack)!=std::string::npos,"reset");
    feed(cases[0]+cases[1]+"\033_Ga=T,f=24,s=1,v=1,c=1,r=1,i=4,q=2;AQID\033\\"+cases[2]);
    check(f.images.size()==1 && !f.images[0]->rbi && f.images[0]->pixels[0]==0xff010203 &&
          reply.find(nack)!=std::string::npos,"Kitty fallback");
    feed(cases[0]+cases[1]);
    t.setRbi(nullptr);
    feed(probe);
    check(f.images.empty()&&reply.find("RBI1")==std::string::npos,"withdrawal");
    std::ifstream opus("build/rbi-opus.txt", std::ios::binary);
    std::string setup, packet;
    check(bool(std::getline(opus,setup)) && bool(std::getline(opus,packet)), "run node tests/rbi-opus.mjs");
    size_t silent = 0;
    t.setRbi(rbi::decoder(code, [&](const int16_t *p,size_t count,int rate,int channels){
        if (!count) return;
        check(rate==48000 && channels==2 && std::all_of(p,p+count,[](auto v){return v==0;}),"Opus silence");
        silent += count;
    }));
    feed(setup+packet);
    check(reply==ack && silent==1920 && f.images.size()==1 &&
          f.images[0]->pixels==std::vector<uint32_t>(64,0xff123456),"Opus clip and stream");
    std::cout<<"PASS independent Opus clip and stream, 960 stereo frames\n";
    std::cout<<"PASS RBI identification, fallback, PCM, state, corrupt packets, reset, recovery and withdrawal\n";
} catch(const std::exception& e) {
    std::cerr<<"FAIL "<<e.what()<<'\n';
    return 1;
}
