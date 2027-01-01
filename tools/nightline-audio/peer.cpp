// Headless local test of the native transport, parser, cache and mixer.
// Accept only a loopback peer and a brand-new one-use login.
#include "terminal.hpp"
#include "sound.hpp"
#include "network.hpp"
#include <chrono>
#include <iostream>
using namespace relay;
int main(int argc,char**argv) {
    if(argc!=4)return 2;
    bool secure=std::string_view(argv[1])=="ssh",verified=false;
    std::string password;
    if(secure&&!std::getline(std::cin,password))return 2;
    Connection c{"127.0.0.1","relay","cterm",std::stoi(argv[2]),secure};
    Options opts;opts.cterm=true;opts.cp437=true;opts.graphics=false;opts.sixel=true;opts.colors=16;
    Synth player;
    using namespace std::chrono;
    auto next=steady_clock::now(), deadline=next+seconds(25);
    int peak=0,completed=0;
    Network* connected=nullptr;
    auto send=[&](std::string_view s){if(!s.empty())connected->send(s);};
    Terminal terminal(opts,send);
    terminal.setAudio([&](auto cmd){
        auto was=player.active();
        auto r=player.play(cmd);
        send(r);
        if(!was&&player.active())next=steady_clock::now()+milliseconds(10);
    });
    Network net(c,{
        [&](auto digest){return verified=digest==argv[3];},
        [&](auto){return verified?password:std::string{};},
        [&](auto packet){terminal.feed(packet);},
        []{},
        [&](){
            auto now=steady_clock::now();
            if(now>deadline){connected->stop();return;}
            while(player.active()&&now>=next){
                next+=milliseconds(10);
                int16_t pcm[882]{};
                player.render(pcm,441);
                for(int s:pcm)peak=std::max(peak,std::abs(s));
                send(player.notifications());
                if(!player.active()&&peak){
                    std::cout<<"PASS transient "<<++completed<<" peak "<<peak<<std::endl;
                    peak=0;
                }
            }
        }
    });
    connected=&net;
    auto reason=net.run();
    if(completed==4&&(!secure||verified))return 0;
    std::cerr<<"Incomplete test: "<<reason<<std::endl;
    return 1;
}
