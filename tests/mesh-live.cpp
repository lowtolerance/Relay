// Plays a live scene host for a while and measures it: mesh-live port seconds [picture]
// With a picture name, the sound goes to picture.wav.
// MESH_KEYS holds start:KEY:length steps in milliseconds, as in TAF-Retro's
// training.json. MESH_SHOTS holds times to save picture-TIME.ppm.
// Lag runs from sending a key to having a decoded picture made with that key
// down. It leaves out the keyboard, the window and the monitor.
#include "terminal.hpp"
#include "network.hpp"
#include "rbi_engine.hpp"
#include "mesh_engine.hpp"
#include <csignal>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <sstream>
using namespace relay;
using Clock = std::chrono::steady_clock;
namespace {
struct Step { double at; std::string send; unsigned pad; bool down; };
std::vector<Step> script(const char* text) {
    // The bits are the ones the host's controls use.
    static const std::map<std::string,std::pair<std::string,unsigned>> keys{
        {"ENTER",{"13;1:!u",8}},{"Z",{"122;1:!u",1}},{"X",{"120;1:!u",256}},
        {"UP",{"1;1:!A",16}},{"DOWN",{"1;1:!B",32}},{"RIGHT",{"1;1:!C",128}},{"LEFT",{"1;1:!D",64}}};
    std::vector<Step> out;
    std::stringstream in(text ? text : "");
    for (std::string one; std::getline(in,one,',');) {
        std::stringstream part(one);
        std::string at, key, length;
        std::getline(part,at,':'); std::getline(part,key,':'); std::getline(part,length);
        const auto& [code,pad] = keys.at(key);
        for (bool down : {true,false}) {
            auto wire = "\033["+code;
            wire.replace(wire.find('!'),1,down ? "1" : "3");
            out.push_back({std::stod(at)+(down ? 0 : std::stod(length)),wire,pad,down});
        }
    }
    std::stable_sort(out.begin(),out.end(),[](auto& a, auto& b) { return a.at < b.at; });
    return out;
}
void save(const std::string& name, const Image& im) {
    std::ofstream o(name,std::ios::binary);
    o << "P6 " << im.w << ' ' << im.h << " 255\n";
    for (auto c : im.pixels) { const char q[] = {char(c>>16),char(c>>8),char(c)}; o.write(q,3); }
}
}
int main(int argc, char** argv) try {
#ifndef _WIN32
    std::signal(SIGPIPE,SIG_IGN);
#endif
    if (argc < 3) return 2;
    Connection link{"127.0.0.1","fixture","xterm-kitty",std::stoi(argv[1]),false};
    link.raw = true;
    const double seconds = std::stod(argv[2]);
    std::ifstream file("rbi/engine.js",std::ios::binary);
    std::string code{std::istreambuf_iterator<char>(file),{}};
    Network* worker{};
    Terminal term({},[&](std::string_view s) { worker->send(s); });
    // Plays into a clock, holding what Relay's player would hold.
    std::vector<int16_t> sound;
    double until = 0, silent = 0, slack = 1e9;
    size_t holes = 0;
    Clock::time_point heard;
    const auto play = [&](const int16_t* p, size_t n, int, int) {
        if (!n) return;
        const auto now = Clock::now();
        if (sound.empty()) heard = now;
        const double t = std::chrono::duration<double>(now-heard).count();
        if (t > until) { if (!sound.empty()) { ++holes; silent += t-until; } until = t; }
        else if (t > 1) slack = std::min(slack,until-t);
        until += double(n)/96000;
        sound.insert(sound.end(),p,p+n);
    };
    term.setRbi(rbi::withScenes(rbi::decoder(code),play));
    Frame view;
    std::shared_ptr<const Image> last;
    std::vector<double> lag, gap, work;
    size_t bytes = 0, scenes = 0, pressed = 0, resets = 0;
    uint32_t sequence = 0, session = 0;
    Clock::time_point begin, sent, seen, act;
    bool down = false, wait = false;
    unsigned want = 1;
    const auto steps = script(std::getenv("MESH_KEYS"));
    std::vector<double> shots;
    { std::stringstream in(std::getenv("MESH_SHOTS") ? std::getenv("MESH_SHOTS") : ""); for (std::string v; std::getline(in,v,',');) shots.push_back(std::stod(v)); }
    size_t step = 0, shot = 0;
    auto ms = [](auto d) { return std::chrono::duration<double,std::milli>(d).count(); };
    term.setRbiState([&](const RbiFrame& f) {
        const auto now = Clock::now();
        if (!scenes++) { begin = act = now; } else gap.push_back(ms(now-seen));
        seen = now;
        if (session && f.session != session) ++resets;
        else if (sequence && f.sequence != sequence+1) throw std::runtime_error("sequence");
        session = f.session; sequence = f.sequence;
        const bool held = f.state.size() == 8 && ((f.state[4] | unsigned(f.state[5])<<8) & want);
        if (wait && down && held) { lag.push_back(ms(now-sent)); wait = false; }
    });
    Network net(link,{
        {},{},
        [&](std::string_view b) {
            bytes += b.size();
            const auto from = Clock::now();
            const auto before = scenes;
            term.feed(b);
            if (scenes == before+1) work.push_back(ms(Clock::now()-from));
            term.snapshot(view);
            if (!view.images.empty()) last = view.images.front();
            if (!scenes) return;
            const auto now = Clock::now();
            if (ms(now-begin) > seconds*1000) { worker->stop(); return; }
            if (argc > 3 && last && shot < shots.size() && ms(now-begin) >= shots[shot])
                save(argv[3]+("-"+std::to_string(int(shots[shot++])))+".ppm",*last);
            if (!steps.empty()) {
                for (; step < steps.size() && ms(now-begin) >= steps[step].at; ++step) {
                    const auto& s = steps[step];
                    worker->send(s.send);
                    if (s.down) { ++pressed; wait = down = true; want = s.pad; sent = now; }
                }
                return;
            }
            // Walk around, and press or release A at uneven times.
            if (ms(now-act) > 230+(pressed*37)%90) {
                down = !down;
                worker->send(down ? "\033[122;1:1u" : "\033[122;1:3u");
                worker->send(pressed%8 < 5 ? "\033[1;1:1A" : "\033[1;1:1C");
                if (down) { ++pressed; wait = true; sent = now; }
                act = now;
            }
        },
        {},{},
    });
    worker = &net;
    const auto status = net.run();
    if (scenes < 10) { std::cerr << "FAIL " << scenes << " scenes. " << status << '\n'; return 1; }
    auto at = [](std::vector<double>& v, double p) { std::sort(v.begin(),v.end()); return v.empty() ? 0 : v[size_t((v.size()-1)*p)]; };
    const double time = ms(seen-begin)/1000;
    std::cout << scenes << " scenes in " << time << " s, " << (scenes-1)/time << " a second, " << bytes/time/1000 << " KB a second, " << resets << " resets\n"
              << "Decode and draw: median " << at(work,.5) << " ms, 99% " << at(work,.99) << " ms\n"
              << "Time between pictures: median " << at(gap,.5) << " ms, 99% " << at(gap,.99) << " ms\n"
              << "Key to picture: median " << at(lag,.5) << " ms, 95% " << at(lag,.95) << " ms, " << lag.size() << " of " << pressed << " presses\n"
              << "Sound: " << double(sound.size())/96000 << " s, ran dry " << holes << " times for " << silent*1000 << " ms, least held " << (slack > 1e8 ? 0 : slack*1000) << " ms\n";
    if (argc > 3 && !sound.empty()) {
        std::ofstream o(argv[3]+std::string(".wav"),std::ios::binary);
        auto put = [&](uint32_t v, int n) { while (n--) { o.put(char(v)); v >>= 8; } };
        const auto size = uint32_t(sound.size()*2);
        o << "RIFF"; put(size+36,4); o << "WAVEfmt "; put(16,4); put(1,2); put(2,2); put(48000,4); put(192000,4); put(4,2); put(16,2); o << "data"; put(size,4);
        o.write(reinterpret_cast<const char*>(sound.data()),size);
    }
    if (argc > 3 && last) save(argv[3]+std::string(".ppm"),*last);
} catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
