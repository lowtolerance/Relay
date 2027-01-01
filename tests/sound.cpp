#include "../src/sound.hpp"
#include "../src/terminal.hpp"
#include <cassert>
#include <iostream>
int main() {
    relay::Synth mixer;
    relay::Terminal t({80, 25});
    unsigned calls = 0;
    t.setAudio([&](std::string_view s) {
        ++calls;
        mixer.play(s);
    });
    int16_t data[882] = {};
    auto energy = [&]() {
        int sum = 0;
        for (int x : data)
            sum += std::abs(x);
        return sum;
    };
    t.feed("\033_SyncTERM:A;Synth;S=7;F=660;W=SQ;T=20\033\\");
    t.feed("\033_SyncTERM:A;Copy;S=7;D=6\033\\");
    t.feed("\033_SyncTERM:A;Queue;C=3;S=7;L\033\\");
    assert(calls == 3 && mixer.active());
    mixer.render(data, 441);
    assert(energy() > 0);
    t.feed("\033_SyncTERM:A;Flush;C=3\033\\");
    assert(!mixer.active());
    mixer.render(data, 441);
    assert(!energy());
    t.feed("\033[|P4\016");
    assert(mixer.active());
    mixer.render(data, 441);
    assert(!energy());
    mixer.play("SyncTERM:A;Flush;C=0");
    mixer.play("SyncTERM:A;LoadBlob;S=5;QUJD");
    mixer.play("SyncTERM:A;Queue;C=2;S=5");
    assert(!mixer.active());
    std::cout << "PASS audio parser, mixer, loop, flush and malformed samples\n";
    // Procedural amplitude steps exercise decoding without using a song.
    auto pcm=[](int depth,int format=1){
        std::string w="RIFF";
        auto put=[&](unsigned value,int count){for(int i=0;i<count;i++)w+=char(value>>(8*i));};
        unsigned step=depth/8;
        put(36+32*step,4);w+="WAVEfmt ";put(16,4);put(format,2);put(1,2);
        put(22050,4);put(22050*step,4);put(step,2);put(depth,2);w+="data";put(32*step,4);
        for(int i=0;i<32;i++){
            unsigned x=depth==8?128:0;
            if(i==0)x=depth==8?192:format==3?0x3f000000u:1u<<(depth-2);
            put(x,step);
        }
        return w;
    };
    auto b64=[](std::string_view v){
        std::string out;
        constexpr char a[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        unsigned bits=0,acc=0;
        for(unsigned char c:v){
            acc=(acc<<8)|c;bits+=8;
            while(bits>=6){bits-=6;out+=a[(acc>>bits)&63];}
        }
        if(bits)out+=a[(acc<<(6-bits))&63];
        while(out.size()%4)out+='=';
        return out;
    };
    auto load=[&](const std::string& wave){
        mixer.play("SyncTERM:A;LoadBlob;S=2;"+b64(wave));
        mixer.play("SyncTERM:A;Queue;C=2;S=2");
    };
    for(int depth:{8,16,24,32,0}){
        auto wave=depth==0?pcm(32,3):pcm(depth);
        load(wave);
        assert(mixer.play("=7;2")=="\033[=7;2;1n");
        assert(mixer.play("=7")=="\033[=7;2;1n");
        mixer.play("SyncTERM:A;Update;C=2");
        mixer.render(data,64);
        assert(data[0]==2750 && data[1]==2750 && data[2]==1375 && data[4]==0);
        assert(!mixer.active());
        assert(mixer.notifications()=="\033[=7;2;0n"&&mixer.notifications().empty());
        wave.pop_back();load(wave);assert(!mixer.active());
    }
    assert(mixer.play("SyncTERM:C;L;pulse")=="\033_SyncTERM:C;L\n\033\\");
    mixer.play("SyncTERM:C;S;pulse;YQ==");
    mixer.play("SyncTERM:C;A;pulse;YmM=");
    assert(mixer.play("SyncTERM:C;L;pulse")=="\033_SyncTERM:C;L\npulse\t900150983cd24fb0d6963f7d28e17f72\033\\");
    assert(mixer.play("SyncTERM:C;L;*")==relay::Synth::emptyListing());
    auto wav=pcm(16);
    auto put=[&](std::string key){
        mixer.play("SyncTERM:C;S;"+key+";"+b64(wav.substr(0,25)));
        mixer.play("SyncTERM:C;A;"+key+";"+b64(wav.substr(25)));
        mixer.play("SyncTERM:A;Load;S=5;"+key);
        mixer.play("SyncTERM:A;Queue;C=5;S=5;VL=0");
    };
    put("../x");assert(!mixer.active());
    put("C:\\foo.wav");assert(!mixer.active());
    put("sounds/pulse.wav");assert(mixer.active());
    mixer.render(data,64);assert(data[0]==0&&data[1]==2750);
    mixer.play("SyncTERM:A;Queue;C=5;S=5");assert(!mixer.active());
    assert(mixer.play("SyncTERM:Q;libsndfile")=="\033[=7;100;1n");
    assert(mixer.play("SyncTERM:Q;libsndfileFormat;0x1;0x5")=="\033[=7;101;1;5;1n");
    assert(mixer.play("SyncTERM:Q;libsndfileFormat;32;100")=="\033[=7;101;32;100;0n");
    assert(mixer.play("SyncTERM:Q;midi")=="\033[=7;102;1n");
    assert(mixer.play("SyncTERM:Q;module")=="\033[=7;103;1n");
    assert(mixer.play("=7;999999999999999").empty());
    assert(mixer.play("=7")=="\033[=7n");
    mixer.play("SyncTERM:A;Synth;S=9;W=SQ;F=850;T=32f");
    mixer.play("SyncTERM:A;Copy;S=9;D=8");
    mixer.play("SyncTERM:A;Queue;C=4;S=9");
    mixer.play("SyncTERM:A;Queue;C=4;S=8;X;I=8f");
    mixer.render(data,55);assert(mixer.active());
    mixer.render(data,1);assert(!mixer.active());
    mixer.play("SyncTERM:A;Synth;S=9;W=SQ;F=850;T=32f");
    mixer.play("SyncTERM:A;Queue;C=4;S=9;L");
    mixer.play("SyncTERM:A;Flush;C=4;O=8f");
    mixer.render(data,8);assert(!mixer.active()&&std::abs(data[0])>std::abs(data[14]));
    mixer.play("L64 T255 N0..");
    mixer.render(data,441);assert(energy()>0&&mixer.active());
    mixer.render(data,441);mixer.render(data,90);assert(!mixer.active());
    std::cout<<"PASS PCM/float WAV, cache chunks, reports, crossfade, fade stop, ANSI pulse timing\n";

    std::string mod(1084+1024+512,0);
    mod[42]=1;mod[45]=64;mod[49]=1;mod[950]=1;
    mod.replace(1080,4,"M.K.");
    // Single noise transient and a pattern break.
    mod[1084]=1;mod[1085]=char(172);mod[1086]=0x1d;
    for(int i=0;i<512;++i)mod[2108+i]=char((i*137)%251-125);
    std::string mid;
    for(int c:{77,84,104,100,0,0,0,6,0,0,0,1,0,100,77,84,114,107,0,0,0,12,
               0,0x99,38,112,24,0x89,38,0,0,255,47,0})mid+=char(c);
    auto enqueue=[&](const std::string& key,const std::string& track,const std::string& command){
        mixer.play("SyncTERM:C;S;"+key+";"+b64(track));
        mixer.play("SyncTERM:A;"+command+";"+key);
    };
    auto playOut=[&](){
        int high=0;
        for(int i=0;i<80&&mixer.active();++i){mixer.render(data,441);high=std::max(high,energy());}
        assert(high>0&&!mixer.active());
    };
    enqueue("a.mod",mod,"QueueModule");assert(mixer.active());playOut();
    enqueue("b.mid",mid,"QueueMIDI");assert(mixer.active());playOut();
    mixer.play("SyncTERM:A;QueueMIDI;b.mid");
    mixer.play("SyncTERM:A;QueueModule;a.mod");
    mixer.play("SyncTERM:A;Update;C=0");
    assert(mixer.play("=7;0")=="\033[=7;0;1n");playOut();
    assert(mixer.notifications()=="\033[=7;0;0n");
    mixer.play("SyncTERM:A;AmbientSequence");
    mixer.play("SyncTERM:A;AmbientMIDI;b.mid");
    mixer.play("SyncTERM:A;AmbientModule;a.mod");
    assert(mixer.play("=7;16")=="\033[=7;16;1n");
    mixer.play("SyncTERM:A;AmbientSkip");mixer.render(data,441);assert(energy()>0);
    mixer.play("SyncTERM:A;AmbientRemove;a.mod");
    mixer.play("SyncTERM:A;AmbientShuffle");
    mixer.play("SyncTERM:A;Flush;C=16;O=8f");
    mixer.render(data,8);assert(!mixer.active());
    mixer.play("SyncTERM:A;QueueMIDI;../b.mid");assert(!mixer.active());
    enqueue("bad.mid","MThd","QueueMIDI");assert(!mixer.active());
    enqueue("bad.mod","IMPM","QueueModule");assert(!mixer.active());
    std::cout<<"PASS tracker and MIDI PCM, FIFO, playlist mode, skip, remove, flush and invalid cache entries\n";
}
