#include "../src/midi.hpp"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

namespace {
using namespace std;
using relay::MidiPlayer;
string bytes(initializer_list<unsigned> b) {
    string s;
    for(auto i:b)s.push_back(char(i));
    return s;
}
string be(unsigned x, int n) {
    string s;
    while(n--)s.push_back(char(x>>(n*8)));
    return s;
}
string var(unsigned n) {
    string s(1,char(n&127));
    while((n>>=7))s.insert(s.begin(),char(128|(n&127)));
    return s;
}
string smf(vector<string> tracks, unsigned div=100, unsigned type=0) {
    string s="MThd"+be(6,4)+be(type,2)+be(unsigned(tracks.size()),2)+be(div,2);
    for(auto &t:tracks)s+="MTrk"+be(unsigned(t.size()),4)+t;
    return s;
}
string finish(unsigned dt) {return var(dt)+bytes({255,47,0});}
using Samples=vector<int16_t>;
Samples render(MidiPlayer &p) {
    size_t n=p.frames();
    Samples a(2*n+2,31111);
    assert(p.active());
    assert(p.render(a.data(),n+1)==n);
    assert(!p.active()&&a[2*n]==31111&&a[2*n+1]==31111);
    assert(p.render(a.data(),10)==0);
    a.resize(n*2);
    return a;
}
Samples run(string track) {
    MidiPlayer p;assert(p.open(smf({track})));
    return render(p);
}
int64_t energy(const Samples &a, int ch, size_t start=0,size_t until=~size_t(0)) {
    int64_t sum=0;
    for(size_t i=start;i<min(until,a.size()/2);++i)sum+=abs(a[2*i+ch]);
    return sum;
}
int crossings(const Samples &a,size_t start,size_t end) {
    int k=0;
    for(size_t i=start+1;i<end;++i)if(a[2*i-2]<=0&&a[2*i]>0)++k;
    return k;
}
}
int main() {
    // Each test uses one isolated test pulse, silence or simultaneous copies.
    MidiPlayer p;
    int16_t frame[2]={};
    assert(!p.active()&&!p.frames()&&p.render(frame,1)==0);
    auto pulse=bytes({0,0x90,69,100});
    auto t=pulse+bytes({12,69,0})+finish(54); // running status, zero velocity
    auto raw=smf({t});
    assert(p.open(raw)&&p.frames()==14553);
    assert(p.render(nullptr,33)==0&&p.render(frame,0)==0);
    auto samples=render(p);
    assert(energy(samples,0)>10000&&energy(samples,0)==energy(samples,1));
    assert(!energy(samples,0,14100));
    p.rewind();
    Samples pieces(samples.size());
    for(size_t i=0;p.active();)i+=2*p.render(pieces.data()+i,min(size_t(173),(pieces.size()-i)/2));
    assert(samples==pieces);
    // Two conductor segments plus muted metadata and a skipped SysEx.
    auto conductor=bytes({0,255,81,3,7,161,32,50,255,81,3,3,208,144})+finish(50);
    auto track=bytes({0,255,1,2,'T','X',0,240,2,0,247,50,144,69,90})+finish(50);
    assert(p.open(smf({conductor,track},100,1))&&p.frames()==16537);
    samples=render(p);
    assert(!energy(samples,0,0,11025)&&energy(samples,1,11025)>0);
    assert(p.open(smf({finish(1000)},0xe728))&&p.frames()==44100);
    assert(p.open(smf({finish(30000)},0xe301))&&p.frames()==44144100);
    string ticks;
    for(int i=0;i<1000;++i)ticks+=bytes({1,255,1,0});
    assert(p.open(smf({ticks+finish(0)},1000))&&p.frames()==22050);

    auto left=run(bytes({0,176,10,0})+pulse+finish(18));
    auto right=run(bytes({0,176,10,127})+pulse+finish(18));
    assert(energy(left,0)==energy(right,1)&&!energy(left,1)&&!energy(right,0));
    assert(!energy(run(bytes({0,176,7,0})+pulse+finish(18)),0));
    assert(!energy(run(bytes({0,176,11,0})+pulse+finish(18)),1));
    auto cut=run(pulse+bytes({10,176,120,0})+finish(20));
    assert(energy(cut,0)>0&&!energy(cut,1,2205));
    auto sustain=run(bytes({0,176,64,127})+pulse+bytes({10,128,69,0,55,176,64,0})+finish(65));
    assert(energy(sustain,1,12000,14000)>0&&!energy(sustain,0,27500));
    auto bent=run(bytes({0,192,72})+pulse+bytes({50,224,127,127})+finish(50));
    assert(crossings(bent,0,11025)==110&&crossings(bent,11025,22050)>=122);
    auto drum=bytes({0,153,42,114})+finish(60);
    auto percussion=run(drum);
    assert(percussion==run(drum)&&energy(percussion,0)>0&&!energy(percussion,0,11000));
    for(unsigned i=0;i<128;i+=8)assert(energy(run(bytes({0,192,i})+pulse+finish(15)),0)>0);
    string stack;
    for(int i=0;i<40;++i)stack+=pulse;
    samples=run(stack+finish(3));
    for(int16_t x:samples)assert(abs(int(x))<=32000);

    auto reject=[&](string s){
        assert(!p.open(s)&&!p.active()&&p.frames()==0);
        p.rewind();assert(p.render(frame,1)==0);
    };
    for(size_t n=0;n<raw.size();++n)reject(raw.substr(0,n));
    reject(raw+"!");
    reject(smf({t},100,2));reject(smf({t,t}));reject(smf({}));reject(smf({t},0));
    reject(smf({t},0xe700));reject(smf({t},0xea01));reject(smf({finish(0)}));
    reject(smf(vector<string>(65,t),100,1));
    reject(smf({pulse}));reject(smf({finish(1)+pulse}));
    reject(smf({bytes({0,255,81,3,0,0,0})+finish(12)}));
    reject(smf({bytes({0,255,81,3,255,255,255})+finish(0xfffffff)},1));
    reject(smf({bytes({0,0xf0,127,0})+finish(1)}));
    reject(smf({bytes({0,0x80,255,0})+finish(1)}));
    reject(smf({bytes({0,12,100})+finish(1)}));
    reject(smf({bytes({128,128,128,128,1})+pulse+finish(1)}));
    reject(smf({bytes({0,0xf1})+finish(1)}));
    reject(string(2*1024*1024+1,'X'));
    string overload;
    for(int i=0;i<513;++i)overload+=pulse;
    reject(smf({overload+finish(1)}));
    assert(p.open(raw));
    std::cout<<"PASS MIDI timing, pulse rendering, controllers, drums, limits and malformed files\n";
}
