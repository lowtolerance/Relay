#pragma once
#include <cctype>
#include "music.hpp"
#include <random>
#include <cstdlib>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <memory>
#include <vector>
#include <bit>
#include <map>
#include <charconv>
#include <openssl/evp.h>
namespace relay {
// Per-call sample engine. Remote commands can never name local files.
class Synth {
    static constexpr int rate = 44100;
    static constexpr double tau = 6.283185307179586;
    struct Sample {
        float l = 0, r = 0;
    };
    struct Patch {
        int frames = 0, gate = 0, shape = 0;
        double hz = 0;
        std::shared_ptr<const std::vector<Sample>> pcm;
    };
    struct Voice {
        Patch patch;
        int at = 0, fadeIn = 0, fadeOut = 0;
        float l = 1, r = 1;
        bool loop = false, cross = false;
        int stopAt = 0;
        std::shared_ptr<const std::vector<uint8_t>> track;
        bool midi=false;
    };
    struct Channel {
        std::deque<Voice> list;
        bool notify = false;
        float l = 1, r = 1;
    };
    std::array<Patch, 256> patches{};
    std::array<Channel, 17> channels{};
    std::map<std::string,std::vector<uint8_t>,std::less<>> cache;
    size_t stored = 0;
    uint32_t pendingReports = 0;
    std::unique_ptr<MusicPlayer> foreground, background;
    struct Selection { std::string name; int kind; };
    std::vector<Selection> ambient;
    std::vector<size_t> order;
    size_t position=0, current=SIZE_MAX;
    int mode=0;
    std::minstd_rand random{1977};
    int octave = 4, tempo = 120, length = 4, articulation = 7;
    static double number(std::string_view s, double def = 0) {
        if (s.empty() || s.size() > 24)
            return def;
        std::string copy(s);
        char *end = nullptr;
        double v = std::strtod(copy.c_str(), &end);
        return end == copy.c_str() + s.size() && std::isfinite(v) ? std::clamp(v, -1.e6, 1.e6) : def;
    }
    static int duration(std::string_view s, double hz = 0) {
        double f = rate / 1000.;
        if (s.ends_with("ms"))
            s.remove_suffix(2);
        else if (s.ends_with("f")) {
            f = 1;
            s.remove_suffix(1);
        } else if (s.ends_with("p")) {
            f = hz > 0 ? rate / hz : 0;
            s.remove_suffix(1);
        }
        return int(std::clamp(number(s) * f, 0., rate * 30.));
    }
    static float level(std::string_view s, float def = 1) {
        if (s.empty())
            return def;
        if (s.ends_with("dB") || s.ends_with("db") || s.ends_with("DB") || s.ends_with("Db"))
            return float(std::pow(10., std::clamp(number(s.substr(0, s.size() - 2)), -60., 0.) / 20.));
        return float(std::clamp(number(s) / 100., 0., 1.));
    }
    static std::vector<uint8_t> base64(std::string_view in) {
        if (in.empty() || in.size() > 1048576 || in.size() % 4 == 1)
            return {};
        static constexpr auto values = []{
            std::array<unsigned,256> a{};
            a.fill(255);
            constexpr std::string_view letters =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            for(unsigned i=0;i<64;i++) a[unsigned(letters[i])]=i;
            return a;
        }();
        std::vector<uint8_t> out;
        out.reserve(in.size()*3/4);
        unsigned acc=0,bits=0,pad=0;
        for(unsigned char c:in){
            if(c=='='){if(++pad>2)return {};continue;}
            unsigned v=values[c];
            if(v>63 || pad)return {};
            acc=(acc<<6)|v;
            bits+=6;
            if(bits>=8){bits-=8;out.push_back(uint8_t(acc>>bits));}
        }
        if((pad && (bits!=2*pad || in.size()%4)) || bits==6 || (acc&((1u<<bits)-1)))return {};
        return out;
    }
    static bool keyOK(std::string_view name){
        if(name.empty() || name.size()>128 || name.front()=='/' ||
           name.find("..")!=name.npos || name.find("//")!=name.npos)return false;
        for(unsigned char c:name)
            if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
                 c=='_'||c=='-'||c=='.'||c=='/'||c==' '))return false;
        return true;
    }
    // In-memory namespace only. Each append has independent base64 padding.
    void store(std::string_view s){
        if(!s.starts_with("S;") && !s.starts_with("A;"))return;
        bool append=s[0]=='A';
        s.remove_prefix(2);
        auto delim=s.find(';');
        auto name=s.substr(0,delim);
        if(delim==s.npos||!keyOK(name))return;
        auto found=cache.find(name);
        if(found==cache.end() && (append||cache.size()>=64))return;
        auto chunk=base64(s.substr(delim+1));
        size_t prev=found==cache.end()?0:found->second.size();
        size_t used=stored-(append?0:prev);
        if(chunk.empty()||used+chunk.size()>8*1024*1024||
           (append?prev:0)+chunk.size()>2*1024*1024)return;
        auto& entry=cache[std::string(name)];
        stored=used+chunk.size();
        if(append)entry.insert(entry.end(),chunk.begin(),chunk.end());
        else entry=std::move(chunk);
    }
    // Exact-name query only. Never list local paths or reflect unvalidated input.
    std::string listing(std::string_view name) const {
        auto it=cache.find(name);
        if(it==cache.end())return emptyListing();
        const auto& bytes=it->second;
        unsigned char digest[EVP_MAX_MD_SIZE]{};
        unsigned size=0;
        if(EVP_Digest(bytes.data(),bytes.size(),digest,&size,EVP_md5(),nullptr)!=1||size!=16)
            return emptyListing();
        constexpr char hex[]="0123456789abcdef";
        std::string line="\033_SyncTERM:C;L\n"+it->first+'\t';
        for(unsigned i=0;i<size;++i){
            line+=hex[digest[i]>>4];
            line+=hex[digest[i]&15];
        }
        return line+"\033\\";
    }
    static Patch wave(const std::vector<uint8_t>& d) {
        auto u16=[&](size_t n){return unsigned(d[n])+(unsigned(d[n+1])<<8);};
        auto u32=[&](size_t n){return u16(n)+(u16(n+2)<<16);};
        if(d.size()<44||u32(0)!=0x46464952||u32(8)!=0x45564157||
           u32(4)>d.size()-8)return {};
        size_t end=8+u32(4);
        unsigned format=0,ch=0,sr=0,depth=0,align=0;
        for(size_t i=12;i+8<=end;){
            unsigned name=u32(i),n=u32(i+4);
            i+=8;
            if(n>end-i)return {};
            if(name==0x20746d66 && n>=16){
                format=u16(i);ch=u16(i+2);sr=u32(i+4);align=u16(i+12);depth=u16(i+14);
            }
            if(name==0x61746164){
                if((ch!=1 && ch!=2)||sr<4000||sr>192000||
                   !((format==1&&(depth==8||depth==16||depth==24||depth==32))||
                     (format==3&&depth==32))||align!=depth/8*ch||!n||n%align)return {};
                size_t samples=n/align;
                uint64_t count=uint64_t(samples)*rate/sr;
                if(!count||count>rate*30)return {};
                auto pcm=std::make_shared<std::vector<Sample>>(size_t(count));
                auto sample=[&](size_t x){
                    if(format==3){
                        auto f=std::bit_cast<float>(u32(x));
                        return std::isfinite(f)?std::clamp(f,-1.f,1.f):0.f;
                    }
                    switch(depth){
                    case 8:return (int(d[x])-128)/128.f;
                    case 16:return int16_t(u16(x))/32768.f;
                    case 24:return int32_t((u16(x)<<8)|(uint32_t(d[x+2])<<24))/2147483648.f;
                    default:return int32_t(u32(x))/2147483648.f;
                    }
                };
                for(size_t t=0;t<count;++t){
                    auto f=uint64_t(t)*sr;
                    size_t x=i+size_t(f/rate)*align;
                    size_t y=x+align<i+n?x+align:x;
                    float w=float(f%rate)/rate;
                    auto get=[&](size_t offset){
                        return sample(x+offset)*(1-w)+sample(y+offset)*w;
                    };
                    (*pcm)[t]={get(0),get((ch-1)*(depth/8))};
                }
                return Patch{int(count),int(count),0,0,pcm};
            }
            i+=n+(n&1);
        }
        return {};
    }
    bool canStore(int frames) const {
        size_t sum = frames;
        for (auto &p : patches)
            if (p.pcm)
                sum += p.frames;
        for (auto &c : channels)
            for (auto &v : c.list)
                if (v.patch.pcm)
                    sum += v.patch.frames;
        return sum <= 4 * 1024 * 1024;
    }
    void stopped(int ch) {
        auto& channel=channels[ch];
        if(channel.notify){
            channel.notify=false;
            pendingReports|=1u<<ch;
        }
    }
    static int id(std::string_view s){
        unsigned n=0;
        if(s.starts_with("0x")||s.starts_with("0X")){
            s.remove_prefix(2);
            auto result=std::from_chars(s.data(),s.data()+s.size(),n,16);
            return result.ec==std::errc{}&&result.ptr==s.data()+s.size()&&n<=65535?int(n):-1;
        }
        if(s.empty())return -1;
        auto result=std::from_chars(s.data(),s.data()+s.size(),n);
        return result.ec==std::errc{}&&result.ptr==s.data()+s.size()&&n<=65535?int(n):-1;
    }
    bool source(Voice& v, std::string_view name, int kind){
        auto it=cache.find(name);
        if(it==cache.end())return false;
        const auto& bytes=it->second;
        if(!kind){
            v.patch=wave(bytes);
            return v.patch.pcm&&canStore(v.patch.frames);
        }
        std::string_view data(reinterpret_cast<const char*>(bytes.data()),bytes.size());
        v.midi=kind==1;
        if(!MusicPlayer::recognized(data,v.midi))return false;
        size_t sum=bytes.size();
        for(int ch:{0,16})for(auto& x:channels[ch].list)if(x.track)sum+=x.track->size();
        if(sum>8*1024*1024)return false;
        v.track=std::make_shared<const std::vector<uint8_t>>(bytes);
        v.patch.frames=44100*60*30;
        return true;
    }
    bool beginTrack(Voice& v, std::unique_ptr<MusicPlayer>& player){
        if(!v.track)return true;
        player=std::make_unique<MusicPlayer>();
        auto& data=*v.track;
        if(!player->open({reinterpret_cast<const char*>(data.data()),data.size()},v.midi)){
            player.reset();return false;
        }
        return true;
    }
    void advance(){
        current=SIZE_MAX;
        auto& q=channels[16].list;
        if(!mode || ambient.empty() || !q.empty())return;
        if(order.size()!=ambient.size()){
            order.clear();position=0;
            for(size_t i=0;i<ambient.size();++i)order.push_back(i);
        }
        for(size_t n=0;n<order.size();++n){
            if(!position && mode==2)std::shuffle(order.begin(),order.end(),random);
            auto idx=order[position];position=(position+1)%order.size();
            Voice v;
            if(source(v,ambient[idx].name,ambient[idx].kind)&&beginTrack(v,background)){
                current=idx;q.push_back(std::move(v));return;
            }
        }
        mode=0;
    }
    void apc(std::string_view s) {
        auto part = [&]() {
            auto n = s.find(';');
            auto v = s.substr(0, n);
            s = n == s.npos ? std::string_view{} : s.substr(n + 1);
            return v;
        };
        auto op = part();
        if(op=="QueueMIDI"||op=="QueueModule"){
            auto& q=channels[0].list;
            Voice v;
            if(q.size()>=128||!source(v,s,op=="QueueMIDI"?1:2))return;
            if(q.empty()&&!beginTrack(v,foreground))return;
            q.push_back(std::move(v));return;
        }
        if(op=="AmbientMIDI"||op=="AmbientModule"||op=="AmbientPCM"){
            if(ambient.size()>=64||!keyOK(s))return;
            ambient.push_back({std::string(s),op=="AmbientMIDI"?1:op=="AmbientModule"?2:0});
            if(channels[16].list.empty())advance();
            else if(mode==1){order.push_back(ambient.size()-1);position=(current+1)%ambient.size();}
            return;
        }
        if(op=="AmbientSequence"||op=="AmbientShuffle"){
            mode=op=="AmbientSequence"?1:2;
            order.clear();
            for(size_t i=0;i<ambient.size();++i)order.push_back(i);
            position=current==SIZE_MAX||mode==2||order.empty()?0:(current+1)%order.size();
            if(channels[16].list.empty())advance();
            return;
        }
        if(op=="AmbientSkip"||op=="AmbientRemove"){
            int fade=0;
            if(s.starts_with("O="))fade=duration(part().substr(2));
            auto& q=channels[16].list;
            if(op=="AmbientRemove"){
                size_t idx=current;
                if(!s.empty()&&(current>=ambient.size()||ambient[current].name!=s)){
                    idx=0;while(idx<ambient.size()&&ambient[idx].name!=s)++idx;
                }
                if(idx>=ambient.size())return;
                ambient.erase(ambient.begin()+idx);
                order.clear();
                for(size_t i=0;i<ambient.size();++i)order.push_back(i);
                if(idx!=current){
                    if(current!=SIZE_MAX&&idx<current)--current;
                    position=(current==SIZE_MAX||ambient.empty())?0:(current+1)%ambient.size();
                    return;
                }
                current=SIZE_MAX;position=idx<ambient.size()?idx:0;
            }
            if(!q.empty()&&fade>0){
                auto& v=q.front();v.stopAt=std::min(v.at+fade,v.patch.frames);
                v.fadeOut=v.stopAt-v.at;
            }else{q.clear();background.reset();advance();}
            return;
        }
        int slot = -1, dest = -1, ch = -1;
        bool left=false,right=false;
        std::string_view shape, tm, blob;
        double hz = 0;
        Voice v;
        for (int k = 0; !s.empty() && k < 24; k++) {
            auto a = part();
            auto x = a.find('=');
            if ((op == "LoadBlob" || op == "Load") && slot >= 0) {
                blob = a;
                break;
            }
            auto key = a.substr(0, x), arg = x == a.npos ? std::string_view{} : a.substr(x + 1);
            if (key == "S")
                slot = id(arg);
            else if (key == "D")
                dest = id(arg);
            else if (key == "C")
                ch = id(arg);
            else if (key == "W")
                shape = arg;
            else if (key == "F")
                hz = std::clamp(number(arg), 0., 20000.);
            else if (key == "T")
                tm = arg;
            else if (key == "I")
                v.fadeIn = duration(arg);
            else if (key == "O")
                v.fadeOut = duration(arg);
            else if (key == "L")
                v.loop = true;
            else if (key == "X")
                v.cross = true;
            else if (key == "V") {
                left=right=true;v.l=v.r=level(arg);
            } else if (key == "VL") {
                left=true;v.l=level(arg);
            } else if (key == "VR") {
                right=true;v.r=level(arg);
            }
        }
        if (ch >= 0 && ch <= 16) {
            auto &c = channels[ch];
            if (op == "Flush") {
                if(ch==16){ambient.clear();order.clear();mode=0;current=SIZE_MAX;position=0;}
                if(!c.list.empty()) {
                    if(v.fadeOut>0){
                        while(c.list.size()>1)c.list.pop_back();
                        auto& head=c.list.front();
                        head.loop=false;
                        head.stopAt=std::min(head.patch.frames,head.at+v.fadeOut);
                        head.fadeOut=head.stopAt-head.at;
                    }else{
                        c.list.clear();
                        if(!ch)foreground.reset();
                        if(ch==16)background.reset();
                        stopped(ch);
                    }
                }
                return;
            }
            if (op == "Volume") {
                if(left)c.l=v.l;
                if(right)c.r=v.r;
                return;
            }
            if(op=="Update"&&ch<16){
                c.notify=true;
                return;
            }
        }
        if (slot < 0 || slot > 255)
            return;
        auto &p = patches[slot];
        if (op == "Synth") {
            int n = duration(tm, hz);
            int kind = shape=="SQ"?1:shape=="SAW"?2:shape=="SINE_HARM"?4:shape=="SINE_SAW"?5:
                       shape=="SINE_SAW_CHORD"?6:shape=="SINE_SAW_HARM"?7:0;
            p = Patch{n, n, kind, shape == "SILENCE" ? 0 : hz, {}};
        } else if (op == "LoadBlob" || op=="Load") {
            p={};
            if(op=="LoadBlob"){
                auto q=wave(base64(blob));
                if(q.pcm && canStore(q.frames))p=std::move(q);
            }else if(auto f=cache.find(blob);f!=cache.end()){
                auto q=wave(f->second);
                if(q.pcm && canStore(q.frames))p=std::move(q);
            }
        } else if (op == "Copy" && dest >= 0 && dest < 256 && (!p.pcm || canStore(p.frames)))
            patches[dest] = p;
        else if (op == "Queue" && ch >= 2 && ch <= 15 && p.frames > 0) {
            auto &list = channels[ch].list;
            if (list.size() >= 32)
                return;
            if (!list.empty()){
                auto& prev=list.back();
                prev.loop=false;
                if(v.cross && v.fadeIn>0)prev.fadeOut=v.fadeIn;
            }
            v.patch = p;
            p = {};
            list.push_back(v);
        }
    }

  public:
    static std::string emptyListing(){return "\033_SyncTERM:C;L\n\033\\";}
    static std::string report(int n,bool running=false){
        return "\033[=7;"+std::to_string(n)+(running?";1n":";0n");
    }
    static std::string query(std::string_view s,bool enabled){
        if(s=="libsndfile")return report(100,enabled);
        if(s=="midi")return report(102,enabled);
        if(s=="module")return report(103,enabled);
        if(!s.starts_with("libsndfileFormat;"))return {};
        s.remove_prefix(std::string_view("libsndfileFormat;").size());
        auto p=s.find(';');
        if(p==s.npos)return {};
        int major=id(s.substr(0,p)),minor=id(s.substr(p+1));
        if(major<0||minor<0)return {};
        bool available=enabled&&major==1&&minor>=2&&minor<=6;
        return "\033[=7;101;"+std::to_string(major)+";"+std::to_string(minor)+(available?";1n":";0n");
    }
    std::string notifications(){
        std::string result;
        for(int i=0;i<16;i++)if(pendingReports&(1u<<i))result+=report(i);
        pendingReports=0;
        return result;
    }
    std::string play(std::string_view s, bool fm = false) {
        if(s=="\a"){
            // A short local bell for a received BEL. No remote patch slots used.
            auto& q=channels[1].list;
            if(q.empty()){
                Voice beep;beep.patch={2646,2646,0,815.0,{}};beep.fadeIn=80;beep.fadeOut=1600;
                beep.l=beep.r=.42f;q.push_back(beep);
            }
            return {};
        }
        if(s.starts_with("SyncTERM:Q;"))return query(s.substr(11),true);
        if(s.starts_with("SyncTERM:C;L;"))return listing(s.substr(13));
        if(s.starts_with("SyncTERM:C;")){store(s.substr(11));return {};}
        if(s=="=7"){
            std::string out="\033[=7";
            for(size_t j=0;j<channels.size();j++)
                if(!channels[j].list.empty())out+=";"+std::to_string(j)+";1";
            return out+"n";
        }
        if(s.starts_with("=7;")){
            int n=id(s.substr(3));
            if(n>=0&&n<=16)return report(n,!channels[n].list.empty());
            if(n>=100&&n<=103)return report(n,n!=101);
            return {};
        }
        if (s.starts_with("SyncTERM:A;")) {
            apc(s.substr(11));
            return notifications();
        }
        if (s.size() > 4096 || s.find_first_not_of("aAbBcCdDeEfFgGlLmMnNoOpPsStT0123456789.-+#<> ")!=s.npos)
            return {};
        auto peek = [&]() { return s.empty() ? 0 : std::toupper((unsigned char)s.front()); };
        auto num = [&](int def) {
            int n = 0;
            bool any = false;
            while (peek() >= '0' && peek() <= '9') {
                any = true;
                n = std::min(10000, 10 * n + peek() - '0');
                s.remove_prefix(1);
            }
            return any ? n : def;
        };
        auto &q = channels[0].list;
        while (!s.empty() && q.size() < 256) {
            int c = peek();
            s.remove_prefix(1);
            if (c == 'O')
                octave = std::clamp(num(4), 0, 6);
            else if (c == 'T')
                tempo = std::clamp(num(120), 32, 255);
            else if (c == 'L')
                length = std::clamp(num(4), 1, 64);
            else if (c == '<')
                octave = std::max(0, octave - 1);
            else if (c == '>')
                octave = std::min(6, octave + 1);
            else if (c == 'M' && !s.empty()) {
                auto m = peek();
                s.remove_prefix(1);
                if (m == 'S')
                    articulation = 6;
                if (m == 'L')
                    articulation = 8;
                if (m == 'N')
                    articulation = 7;
            } else if ((c >= 'A' && c <= 'G') || c == 'P' || c == 'N') {
                constexpr int semis[] = {9, 11, 0, 2, 4, 5, 7};
                int note=c=='N'?num(-1):c=='P'?-1:octave*12+semis[c-'A'];
                int len=length;bool dotted=false;
                for(;;){
                    if(peek()=='+'||peek()=='#'||peek()=='-'){
                        if(c!='P')note+=peek()=='-'?-1:1;
                        s.remove_prefix(1);
                    }else if(peek()=='.'){dotted=true;s.remove_prefix(1);}
                    else if(peek()>='0'&&peek()<='9')len=std::clamp(num(length),1,64);
                    else break;
                }
                int frames=rate*240/(tempo*len);
                if(dotted)frames+=frames/2;
                q.push_back({Patch{frames,frames*articulation/8,fm?3:2,
                    note<0||note>83?0.:440.*std::exp2((note-57)/12.),{}}});
            }
        }
        return {};
    }
    bool active() const {
        for (auto &c : channels)
            if (!c.list.empty())
                return true;
        return false;
    }
    void render(int16_t *output, int n) {
        for (int i = 0; i < n; i++) {
            Sample mix;
            for (size_t channel=0;channel<channels.size();++channel) {
                auto& c=channels[channel];
                if(c.list.empty())continue;
                auto mixVoice=[&](Voice& v){
                auto &p = v.patch;
                int t = v.at;
                Sample a;
                if(v.track){
                    auto& player=channel?background:foreground;
                    if(!player&&!beginTrack(v,player))return true;
                    if(!player->read(a.l,a.r))return true;
                    if(player->ended())v.stopAt=t+1;
                }else if (p.pcm)
                    a = (*p.pcm)[t];
                else if (t < p.gate && p.hz > 0) {
                    double x = t * p.hz / rate;
                    a.l = a.r =
                        float(p.shape == 1   ? (x - std::floor(x) < .5 ? .55 : -.55)
                              : p.shape == 2 ? 2 * (x - std::floor(x)) - 1
                              : p.shape == 3
                                  ? std::sin(tau * x + 2 * std::sin(2 * tau * x) * std::exp(-6. * t / rate))
                                  : std::sin(tau * x));
                }
                if(p.shape>=4&&p.hz>0){
                    double x=t*p.hz/rate, y=std::sin(tau*x);
                    double saw=2*(x-std::floor(x))-1;
                    if(p.shape==4)y=.7*y+.3*std::sin(2*tau*x);
                    else if(p.shape==5)y=.5*y+.5*saw;
                    else if(p.shape==6)y=.4*y+.2*std::sin(1.25*tau*x)+.2*std::sin(1.5*tau*x)+.2*saw;
                    else y=.5*y+.25*saw+.25*std::sin(2*tau*x);
                    a.l=a.r=float(y);
                }
                float g = 1;
                int end=v.stopAt?v.stopAt:p.frames;
                if (v.fadeIn)
                    g = std::min(g, float(t) / v.fadeIn);
                if (v.fadeOut)
                    g = std::min(g, float(end - t) / v.fadeOut);
                mix.l += a.l * g * c.l * v.l;
                mix.r += a.r * g * c.r * v.r;
                if(++v.at<end)return false;
                if(v.loop){v.at=0;return false;}
                return true;
                };
                auto& head=c.list.front();
                bool both=c.list.size()>1 && c.list[1].cross && c.list[1].fadeIn>0 &&
                    head.patch.frames-head.at<=c.list[1].fadeIn;
                bool headDone=mixVoice(head);
                if(both && mixVoice(c.list[1]))c.list.erase(c.list.begin()+1);
                if(headDone){
                    if(channel==0)foreground.reset();
                    if(channel==16)background.reset();
                    c.list.pop_front();
                    if(channel==16)advance();
                    if(c.list.empty())stopped(int(channel));
                }
            }
            *output++ = int16_t(std::clamp(mix.l * 5500, -32000.f, 32000.f));
            *output++ = int16_t(std::clamp(mix.r * 5500, -32000.f, 32000.f));
        }
    }
};
} // namespace relay
