// Loopback client used by tests/network.mjs. No caller data, no real board.
#include "network.hpp"
#include "terminal.hpp"
#include <chrono>
#include <iostream>
#include <thread>
#include <atomic>
using namespace std::chrono_literals;
using namespace relay;

int main(int argc,char** argv) {
    if(argc!=4)return 2;
    const std::string mode=argv[1], expected=argv[3];
    const bool ssh=!mode.ends_with("telnet"), pixels=mode.starts_with("pixels-");
    Network* worker=nullptr;
    Options opts; opts.cellWidth=8; opts.cellHeight=16;
    Terminal term(opts,[&](std::string_view out){worker->send(out);});
    Frame frame;
    Connection c{"127.0.0.1","relay","xterm-kitty",std::stoi(argv[2]),ssh};
    std::string data;
    bool ready=false,verified=false,password=false,done=false;
    int idle=0,stage=0;
    Network net(c,{
        [&](std::string fp){verified=fp==expected;return verified;},
        [&](std::string){password=verified;return std::string("relay");},
        [&](std::string_view bytes){
            if(!ready || data.size()>1000000){net.stop();return;}
            if(pixels) {
                term.feed(bytes);
                if(term.synchronized()) return;
                term.snapshot(frame);
                if(stage==0 && !frame.images.empty()) {
                    const auto& img=*frame.images[0];
                    if(img.x!=4 || img.y!=3 || img.w!=256 || img.h!=128 ||
                       img.cols!=48 || img.rows!=12 || img.pixels.size()!=32768) {
                        net.stop();return;
                    }
                    for(uint32_t i=0;i<img.pixels.size();++i){
                        const uint32_t v=0xff000000u | ((i>>11)*255/31<<16) |
                            (((i>>5)&63)*255/63<<8) | ((i&31)*255/31);
                        if(img.pixels[i]!=v){net.stop();return;}
                    }
                    ++stage;
                    net.send("x");
                }
                if(stage==1 && frame.images.empty()){
                    std::u32string text;
                    for(auto cell:frame.cells) text+=cell.ch;
                    if(text.find(U"Echo: x")!=text.npos) {done=true;net.stop();}
                }
                return;
            }
            data.append(bytes);
            if(stage==0&&data.find("FRAME-1")!=std::string::npos) {
                ++stage;
                net.resize(100,32,800,512);
            }
            if(stage==1&&data.find("FRAME-2")!=std::string::npos){
                ++stage;
                net.send(std::string_view("A\xff\0B",4));
            }
            if(stage==2&&data.find(std::string_view("G\xff\0T",4))!=std::string::npos){
                done=true;net.stop();
            }
        },
        [&]{ready=true;},
        [&]{++idle;}
    });
    worker=&net;
    net.resize(80,25,640,400);
    std::atomic<bool> exited=false;
    std::thread timer([&]{for(int i=0;i<250&&!exited;i++)std::this_thread::sleep_for(40ms); net.stop();});
    const auto status=net.run();
    exited=true;timer.join();
    bool pass=mode=="reject"?!ready&&!verified&&!password&&status=="SSH host key not accepted.":
        done&&ready&&idle&&(!ssh||(verified&&password));
    std::cout<<mode<<" "<<(pass?"pass":"FAIL")<<" idle="<<idle<<" stage="<<stage<<" status="<<status<<"\n";
    return pass?0:1;
}
