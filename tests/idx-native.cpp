#include "network.hpp"
#include "terminal.hpp"
#include "indexed.hpp"
#include <iostream>
#include <chrono>
#include <thread>
#include <atomic>
#include <csignal>
using namespace relay;
using namespace std::chrono_literals;
int main(int argc,char** argv){
#ifndef _WIN32
    std::signal(SIGPIPE,SIG_IGN);
#endif
    if(argc!=5)return 2;
    std::string mode=argv[1];
    Connection c{argv[2],"fixture","xterm-kitty",std::stoi(argv[3]),mode=="ssh"};
    if(mode=="ws"||mode=="wss"){c.wsPath="/idx";c.secureWs=mode=="wss";}
    Network* worker=nullptr;
    Terminal term({},[&](auto s){worker->send(s);});
    Frame f;
    int frames=0;
    bool ready=false;
    auto started=std::chrono::steady_clock::now();
    Network net(c,{
        [&](std::string fp){return fp==argv[4];},
        {},
        [&](std::string_view s){
            if(!ready)throw std::runtime_error("data before upgrade");
            term.feed(s);term.snapshot(f);
            if(f.images.empty())return;
            auto& im=*f.images.front();
            if(!im.indexed||im.indexed->seq!=frames%30)return;
            for(int i=0;i<64000;i++){
                int v=(i*37+(i/320)*11+frames*7)%256;
                uint32_t color=0xff000000u|((v^frames)<<16)|((255-v)<<8)|v;
                if(im.pixels.at(i)!=color)throw std::runtime_error("pixel mismatch");
            }
            worker->send("ACK"+std::to_string(frames)+"!");
            if(++frames==32)worker->stop();
        },
        [&](){ready=true;}
    });
    worker=&net;
    std::jthread watchdog([&](std::stop_token stop){
        for(int i=0;i<450&&!stop.stop_requested();i++)std::this_thread::sleep_for(100ms);
        if(!stop.stop_requested())net.stop();
    });
    auto status=net.run();watchdog.request_stop();
    std::cout<<mode<<" "<<frames<<" frames "<<std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now()-started).count()<<" ms "<<(frames==32?"PASS":status)<<std::endl;
    return frames==32?0:1;
}
