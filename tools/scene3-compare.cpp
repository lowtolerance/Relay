// SPDX-License-Identifier: MIT
// Draws recorded SCENE3 packets and compares them with the pictures between them: scene3-compare packets.bin [folder]
// Each item is a length and a number, then a packet, or after the number 0xffffffff a picture: tick, width, height and RGBA.
// With a folder, both pictures are written there as PPM files, ours on the left.
#include "../src/model.hpp"
#include "../src/scene3_raster.hpp"
#include <fstream>
#include <iostream>
using namespace relay;
int main(int argc, char** argv) {
    std::ifstream f(argv[1],std::ios::binary);
    mesh3::Scene scene; mesh3::Raster raster(argc > 3 ? unsigned(std::atoi(argv[3])) : 1); Image im;
    std::vector<double> ms, db; uint32_t h[2]; size_t faces = 0; double unpack = 0;
    while (f.read(reinterpret_cast<char*>(h),8)) {
        std::vector<uint8_t> b(h[0]); f.read(reinterpret_cast<char*>(b.data()),h[0]);
        if (h[1] != 0xffffffff) {
            const auto t = std::chrono::steady_clock::now();
            scene.next(b);
            const auto u = std::chrono::steady_clock::now();
            if (!raster.draw(scene,t+std::chrono::seconds(20))) { std::cerr << "Too slow\n"; return 1; }
            raster.show(im);
            ms.push_back(std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count()); unpack += std::chrono::duration<double,std::milli>(u-t).count();
            faces += raster.count();
            continue;
        }
        uint32_t q[3]; std::memcpy(q,b.data(),12); const auto* p = b.data()+12; double sum = 0; std::vector<uint8_t> out;
        for (uint32_t y = 0; y < 480; ++y) for (int side = 0; side < 2; ++side) for (uint32_t x = 0; x < 640; ++x) {
            const auto* want = p+(size_t(y*q[2]/480)*q[1]+x*q[1]/640)*4; const uint32_t c = im.pixels[size_t(y)*640+x]; const uint8_t got[] = {uint8_t(c>>16),uint8_t(c>>8),uint8_t(c)};
            for (int i = 0; i < 3; ++i) { if (!side) sum += double(got[i]-want[i])*(got[i]-want[i]); out.push_back(side ? want[i] : got[i]); }
        }
        db.push_back(10*std::log10(65025/std::max(sum/(640*480*3),1e-9)));
        if (argc > 2) { std::ofstream o(std::string(argv[2])+"/"+std::to_string(q[0])+".ppm",std::ios::binary); o << "P6 1280 480 255\n"; o.write(reinterpret_cast<char*>(out.data()),std::streamsize(out.size())); }
        std::cout << q[0] << ' ' << db.back() << " dB\n";
    }
    auto at = [](std::vector<double> v, double k) { if (v.empty()) return 0.0; std::sort(v.begin(),v.end()); return v[size_t(k*double(v.size()-1))]; };
    std::cout << ms.size() << " scenes, " << faces/std::max<size_t>(1,ms.size()) << " faces each. Drawing takes " << at(ms,.5) << " ms, 95% " << at(ms,.95) << ", of which unpacking " << unpack/double(std::max<size_t>(1,ms.size())) << ". Difference: median " << at(db,.5) << ", least " << at(db,0) << " dB\n";
}
