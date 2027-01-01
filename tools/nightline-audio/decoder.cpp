// Optional local integration test for Relay's real ANSI parser and PCM mixer.
#include "terminal.hpp"
#include "sound.hpp"
#include <iostream>
#include <string>
int main(){
    relay::Synth synth;
    std::string reply;
    relay::Terminal terminal({},[&](auto s){reply+=s;});
    terminal.setAudio([&](auto packet){reply+=synth.play(packet);});
    int count=0;
    std::string text;
    while(std::getline(std::cin,text)){
        if(text.size()%2||text.size()>100000)return 2;
        for(size_t i=0;i<text.size();i+=2){
            char c=char(std::stoi(text.substr(i,2),nullptr,16));
            terminal.feed({&c,1});
        }
        if(synth.active()){
            int peak=0;
            for(int block=0;block<100&&synth.active();++block){
                int16_t pcm[882]{};
                synth.render(pcm,441);
                for(int16_t sample:pcm)peak=std::max(peak,std::abs(int(sample)));
            }
            if(!peak||synth.active())return 3;
            ++count;std::cerr<<"Decoded single transient with PCM peak "<<peak<<"\n";
            reply+=synth.notifications();
        }
        std::cout<<reply<<std::flush;
        reply.clear();
    }
    return count==4?0:4;
}
