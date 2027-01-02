// SCENE1 and SCENE2 scenes beside the same ones as SCENE3. Run node tests/plain.mjs first.
// Colors across a face, and the blend between four texels, follow different conventions, so close is as good as it gets.
#include "model.hpp"
#include "mesh_raster.hpp"
#include "scene3_raster.hpp"
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
using namespace relay;
static std::vector<uint8_t> take(std::ifstream& f) { uint32_t n = 0; if (!f.read(reinterpret_cast<char*>(&n),4)) return {}; std::vector<uint8_t> b(n); f.read(reinterpret_cast<char*>(b.data()),n); return b; }
static double alike(const Image& a, const Image& b) { double e = 0; for (size_t i = 0; i < a.pixels.size(); ++i) for (int c = 0; c < 24; c += 8) { const int d = int(a.pixels[i]>>c&255)-int(b.pixels[i]>>c&255); e += d*d; } return 10*std::log10(65025/(e/double(a.pixels.size()*3)+1e-6)); }
int main() try {
    const auto late = std::chrono::steady_clock::now()+std::chrono::hours(1);
    for (int version = 1; version < 3; ++version) {
        std::ifstream f("build/plain"+std::to_string(version)+".bin",std::ios::binary);
        mesh3d::Scene old(version); mesh3::Scene now; mesh3d::Raster a(version == 1 ? 320 : 640,version == 1 ? 240 : 480,version == 1 ? 2 : 1,1); mesh3::Raster b(1); std::vector<double> db, loose; Image x, y;
        for (;;) {
            const auto p = take(f), q = take(f); if (p.empty() || q.empty()) break;
            old.next(p); now.next(q);
            if (!a.draw(old,late) || !b.draw(now,late)) throw std::runtime_error("drawing");
            a.show(old.gamma,x); b.show(y); db.push_back(alike(x,y));
            auto rough = now; bool any = false; for (auto& [id,s] : rough.styles) { any = any || s.sort; s.sort = false; }
            if (any) { b.draw(rough,late); b.show(y); loose.push_back(alike(x,y)); }
        }
        if (db.size() != 120) throw std::runtime_error("fixture");
        std::sort(db.begin(),db.end()); std::sort(loose.begin(),loose.end());
        std::cout << "version " << version << ": median " << db[60] << " dB, least " << db[0]; if (!loose.empty()) std::cout << ", and " << loose[loose.size()/2] << " if nothing is sorted"; std::cout << '\n';
        if (db[60] < (version == 1 ? 25 : 30) || (!loose.empty() && loose[loose.size()/2] > db[60]-1)) throw std::runtime_error("too different");
    }
    std::cout << "PASS SCENE1 and SCENE2 scenes look the same as SCENE3\n";
} catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
