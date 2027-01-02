// Feed raw length-prefixed fixtures produced by tests/scene-profile.mjs.
// Compile with the same optimization, threading and FP flags as the app.
#include "mesh_raster.hpp"
#include "scene3_raster.hpp"
#include <iostream>
#include <fstream>
using namespace relay;
using Clock = std::chrono::steady_clock;
static double ms(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double,std::milli>(b-a).count();
}
int main() {
    const auto cores = std::thread::hardware_concurrency();
    const auto helpers = std::min(3u,cores > 1 ? cores-1 : 0u);
    std::cout << "version,frame,bytes,decode_ms,raster_ms,copy_ms,crc32\n";
    for (int v = 1; v <= 3; ++v) {
        std::ifstream input("build/scene"+std::to_string(v)+".raw",std::ios::binary);
        int scale = v == 1 ? 2 : 1;
        mesh3d::Scene a(v == 2 ? 2 : 1);
        mesh3d::Raster r(640/scale,480/scale,scale,v == 3 ? 0 : helpers);
        mesh3::Scene b;
        mesh3::Raster raster(v == 3 ? helpers : 0);
        for (int i = 1; i <= 120; ++i) {
            uint32_t n{};
            if (!input.read(reinterpret_cast<char*>(&n),4) || !n || n > 4194304) return 2;
            std::vector<uint8_t> bytes(n);
            if (!input.read(reinterpret_cast<char*>(bytes.data()),n)) return 3;
            Image img;
            auto start = Clock::now(), limit = start+std::chrono::seconds(3);
            if (v == 3) b.next(bytes); else a.next(bytes);
            auto decoded = Clock::now();
            if (!(v == 3 ? raster.draw(b,limit) : r.draw(a,limit))) return 4;
            auto drawn = Clock::now();
            if (v == 3) raster.show(img); else r.show(a.gamma,img);
            auto copied = Clock::now();
            auto crc = crc32(0,reinterpret_cast<Bytef*>(img.pixels.data()),uInt(img.pixels.size()*4));
            std::cout << v << ',' << i << ',' << n << ',' << ms(start,decoded) << ',' << ms(decoded,drawn)
                      << ',' << ms(drawn,copied) << ',' << crc << '\n';
        }
    }
}
