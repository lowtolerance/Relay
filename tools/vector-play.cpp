// SPDX-License-Identifier: MIT
// Plays recorded VECTOR1 packets through Relay's decoder and times it: vector-play packets.bin [picture.ppm [which]]
// The file holds a little-endian length before each packet. Carrier's measure.mjs --packets writes them.
#include "../src/mesh_engine.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
using namespace relay;
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    std::ifstream f(argv[1],std::ios::binary); const std::string file{std::istreambuf_iterator<char>(f),{}};
    struct Other final : rbi::Decoder { void reset() noexcept override {} void start(rbi::Bytes) override {} void draw(rbi::Bytes, Image&) override {} };
    auto d = rbi::withScenes(std::make_unique<Other>()); const std::string_view setup = R"({"setup":{"vector":1}})"; d->start({reinterpret_cast<const uint8_t*>(setup.data()),setup.size()});
    std::vector<double> ms; const size_t which = argc > 3 ? std::stoul(argv[3]) : SIZE_MAX; Image im;
    auto save = [&] { std::ofstream o(argv[2],std::ios::binary); o << "P6 " << im.w << ' ' << im.h << " 255\n"; for (auto c : im.pixels) { const char q[] = {char(c>>16),char(c>>8),char(c)}; o.write(q,3); } };
    for (size_t at = 0; at+4 <= file.size();) {
        uint32_t n; std::memcpy(&n,file.data()+at,4); at += 4; if (n > file.size()-at) return 3;
        const auto from = std::chrono::steady_clock::now(); d->draw({reinterpret_cast<const uint8_t*>(file.data())+at,n},im);
        ms.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-from).count()); at += n;
        if (argc > 2 && ms.size() == which+1) save();
    }
    if (argc > 2 && which == SIZE_MAX) save();
    double sum = 0; for (auto v : ms) sum += v; std::sort(ms.begin(),ms.end());
    std::cout << ms.size() << " pictures, " << im.w << " x " << im.h << ". Milliseconds: mean " << sum/double(ms.size()) << ", median " << ms[ms.size()/2] << ", 99% " << ms[ms.size()*99/100] << ", most " << ms.back() << '\n';
}
