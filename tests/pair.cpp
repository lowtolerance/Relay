// Run only via pair.mjs in a fresh temporary directory.
#include "network.hpp"
#include "transfers.hpp"
#include <atomic>
#include <iostream>
#include <thread>
#include <iterator>

using namespace relay;
using namespace std::chrono_literals;
namespace fs=std::filesystem;

int main(int argc,char** argv) try {
    if(argc!=5)return 2;
    bool ssh=std::string(argv[1])=="ssh";
    int protocol=std::stoi(argv[2]);
    if(protocol<0||protocol>4)return 2;
    auto p=Protocol(protocol);
    Connection settings{"127.0.0.1","relay","xterm-kitty",std::stoi(argv[3]),ssh};
    std::string expected=argv[4];
    std::string payload;
    for(int i=0;i<8192;++i)payload+=char(i*117);
    if(!fs::create_directory("recv")||fs::exists("PAIR.BIN"))return 3;
    {std::ofstream f("PAIR.BIN",std::ios::binary);f<<payload;}
    if(p==Protocol::Zmodem){
        std::ofstream f("recv/PAIR.BIN.part",std::ios::binary);f<<payload.substr(0,1193);
    }
    std::atomic<int> finished{0};
    std::atomic<bool> failed{false};
    auto endpoint=[&](bool upload){
        Transfer engine;
        bool trusted=false,ready=false,done=false;
        Network net(settings,{
            [&](std::string fingerprint){return trusted=fingerprint==expected;},
            [&](std::string){return trusted?std::string("relay"):std::string();},
            [&](std::string_view data){if(engine.active())engine.feed(data);},
            [&]{
                ready=true;
                engine.send=[&](std::string_view data){net.send(data);};
                if(upload)engine.upload(p,{"PAIR.BIN"});
                else engine.download(p,"recv",true);
            },
            [&]{
                if(!ready)return;
                engine.tick(net.writable());
                if(!done&&!engine.active()){
                    done=true;
                    if(!engine.success()||engine.completed()!=1||(ssh&&!trusted))failed=true;
                    ++finished;
                }
                if(finished==2||failed.load())net.stop();
            }
        });
        auto reason=net.run();
        if(!done||!engine.success()){
            std::cerr<<(upload?"sender ":"receiver ")<<engine.status()<<" "<<reason<<"\n";
            failed=true;
        }
    };
    std::thread a(endpoint,true),b(endpoint,false);
    a.join();b.join();
    if(failed.load()||finished!=2)return 4;
    std::ifstream f(p==Protocol::Xmodem?"recv/download.bin":"recv/PAIR.BIN",std::ios::binary);
    std::string actual{std::istreambuf_iterator<char>(f),{}};
    if(actual!=payload||fs::exists("recv/PAIR.BIN.part"))return 5;
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 6;}
