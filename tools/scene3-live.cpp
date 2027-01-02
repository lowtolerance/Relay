// SPDX-License-Identifier: MIT
// Plays a live scene host with Relay's own receiver and renderer, without a window: scene3-live port seconds [picture.ppm [inputs.txt]]
// With inputs, one a line as milliseconds and then text where ^ stands for escape, it sends those instead of its own keys.
// It holds a key for a while, then lets go, over and over, and times each press until the picture that shows it is finished.
// The key list turns the stick and the C stick, and rises. The host stamps each picture with the buttons the game last saw.
#include "../src/model.hpp"
#include "../src/rbi_receiver.hpp"
#include "../src/mesh_engine.hpp"
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>
#include <fstream>
#include <iostream>
using namespace relay;
using Clock = std::chrono::steady_clock;
static bool decode(std::string_view in, bool, std::vector<uint8_t>& out, size_t most) {
    uint32_t v = 0; int n = 0;
    for (const char c : in) {
        if (c == '=') break;
        const int k = c >= 'A' && c <= 'Z' ? c-'A' : c >= 'a' && c <= 'z' ? c-'a'+26 : c >= '0' && c <= '9' ? c-'0'+52 : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (k < 0) return false;
        v = v<<6 | uint32_t(k); n += 6;
        if (n >= 8) { n -= 8; if (out.size() >= most) return false; out.push_back(uint8_t(v>>n)); }
    }
    return true;
}
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const int fd = socket(AF_INET,SOCK_STREAM,0); int yes = 1; setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof yes);
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(uint16_t(std::atoi(argv[1]))); inet_pton(AF_INET,"127.0.0.1",&to.sin_addr);
    if (connect(fd,reinterpret_cast<sockaddr*>(&to),sizeof to)) return 3;
    struct Other final : rbi::Decoder { void reset() noexcept override {} void start(rbi::Bytes) override {} void draw(rbi::Bytes, Image&) override {} };
    int64_t heard = 0; std::array<int64_t,2> waves{}; int loud = 0; rbi::Receiver in; in.decoder = rbi::withScenes(std::make_unique<Other>(),[&](const int16_t* q, size_t n, int, int ch) {
        heard += int64_t(n)/ch;
        static int side[2]; // counts waves, so a known tone can be recognized
        for (size_t i = 0; i < n; ++i) { const int v = q[i], k = int(i%2); loud = std::max(loud,std::abs(v)); if (v > 200 && side[k] <= 0) { ++waves[k]; side[k] = 1; } else if (v < -200) side[k] = 0; }
    });
    const Sender send = [&](std::string_view s) { if (write(fd,s.data(),s.size()) < 0) std::exit(4); };
    std::vector<std::shared_ptr<const Image>> images; std::vector<double> gaps, keys; int faults = 0, pictures = 0; size_t bytes = 0;
    const auto begin = Clock::now(); auto shown = begin, pressed = begin, turn = begin+std::chrono::seconds(3); bool down = false, wait = false; int which = 0; size_t first = 0; auto steady = begin;
    struct Key { const char *on, *off; uint32_t bit; } list[] = {{"\033[1;1:1C","\033[1;1:3C",1u<<17},{"\033[104;1:1u","\033[104;1:3u",0},{"\033[115;1:1u","\033[115;1:3u",0x800},{"\033[1;1:1D","\033[1;1:3D",1u<<16}};
    in.observe = [&](const RbiFrame& f) {
        if (f.state.size() != 8) return;
        const auto now = Clock::now(); ++pictures; gaps.push_back(std::chrono::duration<double,std::milli>(now-shown).count()); shown = now;
        uint32_t bits; std::memcpy(&bits,f.state.data()+4,4); if (wait && bits & list[which].bit) { keys.push_back(std::chrono::duration<double,std::milli>(now-pressed).count()); wait = false; }
    };
    std::vector<std::pair<int,std::string>> script;
    if (argc > 4) { std::ifstream f(argv[4]); int ms; std::string t; while (f >> ms >> t) { std::replace(t.begin(),t.end(),'^','\033'); script.push_back({ms,t}); } }
    size_t said = 0;
    std::string text; std::vector<char> b(1<<20);
    while (Clock::now()-begin < std::chrono::seconds(std::atoi(argv[2]))) {
        pollfd p{fd,POLLIN,0}; poll(&p,1,2);
        if (p.revents) { const auto n = read(fd,b.data(),b.size()); if (n <= 0) break; text.append(b.data(),size_t(n)); bytes += size_t(n); }
        for (size_t at; (at = text.find('\033')) != text.npos;) {
            text.erase(0,at); if (text.size() < 2) break;
            if (text[1] == '_') { const auto end = text.find("\033\\",2); if (end == text.npos) break; const auto packet = text.substr(2,end-2); in.receive(packet,[&](std::string_view r) { if (r.find(";N;") != r.npos) ++faults; send(r); },80,25,images,decode); text.erase(0,end+2); continue; }
            const auto end = text.find_first_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ",2); if (end == text.npos) break;
            const auto c = text.substr(0,end+1); text.erase(0,end+1); if (c == "\033[5n") send("\033[0n"); else if (c == "\033[>q") send("\033P>|TAF Relay Native RBI1 SCENE1 SCENE2 SCENE3 SWARM1 SORT1 GAMMA1 FOG1 KEEP1\033\\");
        }
        const auto now = Clock::now();
        if (!first && now > begin+std::chrono::seconds(4)) { first = bytes; steady = now; gaps.clear(); }
        while (said < script.size() && now-begin > std::chrono::milliseconds(script[said].first)) send(script[said++].second);
        if (script.empty() && now > turn) { down = !down; if (down) which = (which+1)%4; send(down ? list[which].on : list[which].off); if (down) { pressed = now; wait = list[which].bit != 0; } turn = now+std::chrono::milliseconds(down ? 900 : 500+(pictures*37)%90); }
    }
    auto at = [](std::vector<double> v, double k) { if (v.empty()) return 0.0; std::sort(v.begin(),v.end()); return v[size_t(k*double(v.size()-1))]; };
    const double s = std::chrono::duration<double>(Clock::now()-steady).count();
    std::cout << pictures << " pictures. After the first four seconds: " << double(gaps.size())/s << " a second, " << double(bytes-first)/1000/s << " KB a second. Gap median " << at(gaps,.5) << " ms, 99% " << at(gaps,.99) << ", most " << at(gaps,1) << ". Key to finished picture: median " << at(keys,.5) << " ms, 95% " << at(keys,.95) << " over " << keys.size() << ". Sound " << double(heard)/48000 << " s, as loud as "<<loud<<" of 32768, "<<double(waves[0])*48000/double(std::max<int64_t>(1,heard))<<" and "<<double(waves[1])*48000/double(std::max<int64_t>(1,heard))<<" waves a second. Faults " << faults << ". Start took " << double(first)/1000 << " KB\n";
    if (argc > 3 && !images.empty()) { const auto& im = *images[0]; std::ofstream o(argv[3],std::ios::binary); o << "P6 " << im.w << ' ' << im.h << " 255\n"; for (auto c : im.pixels) { const char q[] = {char(c>>16),char(c>>8),char(c)}; o.write(q,3); } }
    close(fd);
}
