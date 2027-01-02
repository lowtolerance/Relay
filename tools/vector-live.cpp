// SPDX-License-Identifier: MIT
// Visits a live VECTOR1 host with Relay's own terminal, without a window: vector-live port seconds keys.txt picture.ppm
// Each line of keys is milliseconds and then text, where ^ stands for escape. The word resize makes the window smaller, which ends the picture. Put it on Linux or macOS.
#include "../src/terminal.hpp"
#include "../src/mesh_engine.hpp"
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <unistd.h>
#include <fstream>
#include <iostream>
using namespace relay;
using Clock = std::chrono::steady_clock;
int main(int argc, char** argv) {
    if (argc < 5) return 2;
    const int fd = socket(AF_INET,SOCK_STREAM,0); int yes = 1; setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof yes);
    sockaddr_in to{}; to.sin_family = AF_INET; to.sin_port = htons(uint16_t(std::atoi(argv[1]))); inet_pton(AF_INET,"127.0.0.1",&to.sin_addr);
    if (connect(fd,reinterpret_cast<sockaddr*>(&to),sizeof to)) return 3;
    struct Other final : rbi::Decoder { void reset() noexcept override {} void start(rbi::Bytes) override { throw std::runtime_error("engine"); } void draw(rbi::Bytes, Image&) override {} };
    Options o; o.cols = 100; o.rows = 40;
    int faults = 0, frames = 0, shown = 0; size_t bytes = 0;
    Terminal t(o,[&](std::string_view s) { if (s.find("RBI1;N;") != s.npos) ++faults; if (write(fd,s.data(),s.size()) < 0) std::exit(4); });
    t.setRbi(rbi::withScenes(std::make_unique<Other>())); t.setRbiState([&](const RbiFrame&) { ++frames; }); t.deferScenes();
    std::vector<std::pair<int,std::string>> keys; { std::ifstream f(argv[3]); int ms; std::string s; while (f >> ms && std::getline(f >> std::ws,s)) { std::replace(s.begin(),s.end(),'^','\033'); keys.push_back({ms,s}); } }
    const auto begin = Clock::now(); size_t said = 0; std::vector<char> b(1<<20); double busy = 0;
    while (Clock::now()-begin < std::chrono::seconds(std::atoi(argv[2]))) {
        pollfd p{fd,POLLIN,0}; poll(&p,1,2);
        const auto from = Clock::now();
        if (p.revents) { const auto n = read(fd,b.data(),b.size()); if (n <= 0) break; bytes += size_t(n); t.feed({b.data(),size_t(n)}); }
        pollfd more{fd,POLLIN,0}; if (t.presentScene(poll(&more,1,0) > 0)) ++shown;
        busy += std::chrono::duration<double>(Clock::now()-from).count();
        while (said < keys.size() && Clock::now()-begin > std::chrono::milliseconds(keys[said].first)) { const auto& s = keys[said++].second; if (s == "resize") t.resize(90,30,8,16); else if (write(fd,s.data(),s.size()) < 0) return 4; }
    }
    t.presentScene(false);
    Frame f; t.snapshot(f);
    std::cout << frames << " packets, " << shown << " pictures shown, " << faults << " faults, " << double(bytes)/1024 << " KB in all, busy " << busy/std::max(1e-9,std::chrono::duration<double>(Clock::now()-begin).count())*100 << "% of the time\n";
    for (const auto& i : f.images) std::cout << "Picture " << i->w << " x " << i->h << " at " << i->x << ',' << i->y << ", " << i->cols << " x " << i->rows << " cells\n";
    for (int y = 0; y < f.rows; ++y) { std::string s; for (int x = 0; x < f.cols; ++x) { const auto c = f.cells[size_t(y*f.cols+x)].ch; s += c > 31 && c < 127 ? char(c) : ' '; } while (!s.empty() && s.back() == ' ') s.pop_back(); if (!s.empty()) std::cout << s << '\n'; }
    if (!f.images.empty()) { const auto& im = *f.images[0]; std::ofstream out(argv[4],std::ios::binary); out << "P6 " << im.w << ' ' << im.h << " 255\n"; for (auto c : im.pixels) { const char q[] = {char(c>>16),char(c>>8),char(c)}; out.write(q,3); } }
    close(fd);
}
