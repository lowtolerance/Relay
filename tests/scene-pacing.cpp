// Run node tests/scene-profile.mjs first.
#include "terminal.hpp"
#include "mesh_engine.hpp"
#include <fstream>
#include <iostream>
using namespace relay;
struct Other final : rbi::Decoder {
    void start(rbi::Bytes) override { throw std::runtime_error("unexpected setup"); }
    void draw(rbi::Bytes,Image&) override { throw std::runtime_error("unexpected draw"); }
    void reset() noexcept override {}
};
void check(bool ok, const char* name) { if (!ok) throw std::runtime_error(name); }
int main() try {
    std::string reply;
    Terminal t({},[&](std::string_view part) {reply+=part;});
    t.setRbi(rbi::withScenes(std::make_unique<Other>()));
    t.deferScenes();
    unsigned updates = 0;
    t.setRbiState([&](const RbiFrame& f) {
        check(f.snapshot && f.state.size()==1 && f.state[0]==f.sequence,"opaque state");
        ++updates;
    });
    Frame f;
    for(int v=1;v<=3;++v) {
        std::ifstream in("build/scene"+std::to_string(v)+".wire",std::ios::binary);
        std::vector<std::string> wire;
        for(std::string line;std::getline(in,line);) wire.push_back(std::move(line));
        check(wire.size()==121,"fixtures");
        reply.clear(); t.feed(wire[0]);
        check(reply.find("RBI1;A;")!=reply.npos,"setup");
        updates=0;
        if(v!=3) {
            t.feed(wire[1]); t.snapshot(f);
            check(!t.presentScene(false)&&f.images.size()==1&&f.images[0]->rbi->sequence==1,"persistent color stays eager");
            continue;
        }
        for(int i=1;i<=120;++i) t.feed(wire[i]);
        t.snapshot(f);
        check(f.images.empty() && updates==120,"all updates before raster");
        check(t.presentScene(false)&&!t.presentScene(false),"one presentation on drain");
        t.snapshot(f);
        check(f.images.size()==1&&f.images[0]->rbi->sequence==120,"newest metadata");
        const auto& pixels=f.images[0]->pixels;
        check(crc32(0,reinterpret_cast<const Bytef*>(pixels.data()),uInt(pixels.size()*4))==3053826744u,"SCENE3 reference");
        t.feed(wire[0]+wire[1]);
        std::this_thread::sleep_for(std::chrono::milliseconds(8));
        check(t.presentScene(true),"continuous input deadline");
        t.feed(wire[2]+wire[4]);
        check(!t.presentScene(false)&&reply.find("RBI1;N;3;2")!=reply.npos,"gap cancels pending");
        t.feed(wire[0]+wire[1]+wire[0]);
        check(!t.presentScene(false),"new setup cancels pending");
        t.feed(wire[1]+"\033_RBI1;E;3\033\\");
        check(!t.presentScene(false),"end cancels pending");
    }
    std::cout<<"PASS eager v1/v2, 120 ordered v3 updates, newest CRC, deadline, gap, reset, end\n";
} catch(const std::exception& e) { std::cerr<<e.what()<<'\n';return 1; }
