// Swarms and hidden triangles. Run node tests/swarm3.mjs first. Build with -fsanitize=address,undefined where that is available.
#include "model.hpp"
#include "scene3_raster.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
using namespace relay;
using Data = std::vector<uint8_t>;
namespace {
void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
Data unpack(const Data& in, const Data& past) {
    z_stream z{}; inflateInit2(&z,-MAX_WBITS);
    if (!past.empty()) inflateSetDictionary(&z,past.data(),uInt(past.size()));
    Data out(4u<<20);
    z.next_in = const_cast<Bytef*>(in.data()); z.avail_in = uInt(in.size()); z.next_out = out.data(); z.avail_out = uInt(out.size());
    check(inflate(&z,Z_FINISH) == Z_STREAM_END,"fixture"); out.resize(z.total_out); inflateEnd(&z); return out;
}
auto soon(int ms) { return std::chrono::steady_clock::now()+std::chrono::milliseconds(ms); }
// Two wide triangles ten away, over gray, and a swarm of one dot in front when asked.
mesh3::Scene simple(std::vector<uint32_t> hide, bool dot) {
    mesh3::Scene s; s.back = 0x808080ff;
    mesh3::Style y; mesh3::Step t{}; t.color[0] = t.color[1] = t.color[2] = 15; t.color[3] = 10; t.alpha[0] = t.alpha[1] = t.alpha[2] = 7; t.alpha[3] = 5; t.rgb.clamp = t.a.clamp = 1; t.map = -1; t.litSwap = t.mapSwap = 0xe4; y.steps = {t}; y.cmp = 3; y.write = true; y.box = {0,0,640,480}; s.styles.emplace(0u,y);
    mesh3::Eye e; e.p = {1,0,0,0,0,1,0,0,0,0,-.01f,-1,0,0,-1.01f,0}; e.view = {320,-240,320,240,1,1}; s.eyes.emplace(0u,e);
    mesh3d::Matrix n{}; n[0] = n[5] = n[10] = n[15] = 1; n[14] = -10; s.nodes = {n};
    mesh3::Mesh m; m.n = 4; m.has = mesh3::COLOR; m.scale = 1; m.pos = {{-5,-5,0},{5,-5,0},{5,5,0},{-5,5,0}}; m.color[0].assign(4,{200,0,0,255}); m.tris = {0,1,2,0,2,3}; m.box(); s.meshes.emplace(0u,m);
    mesh3::Draw d; d.nodes = 1; d.tex.fill(-1); d.hide = std::move(hide); s.draws = {d};
    if (dot) {
        mesh3::Mesh w; w.n = 3; w.has = mesh3::COLOR | mesh3::NODES | mesh3::COORDS; w.scale = 1; w.swarm = std::make_shared<mesh3::Swarm>(); w.swarm->sides = {0,.1f,0,0,0,0, 0,0,0,.1f,0,0}; // a tenth of the distance to the right, and up
        w.pos.assign(3,{0,0,5}); w.color[0].assign(3,{0,200,0,255}); w.node = {0,1,2}; w.coord[0].assign(3,{0,0}); w.tris = {0,1,2}; w.box(); s.meshes.emplace(1u,w); d.mesh = 1; d.hide.clear(); s.draws.push_back(d);
    }
    return s;
}
uint32_t at(const mesh3::Scene& s, int x, int y) { mesh3::Raster r(0); Image im; check(r.draw(s,soon(5000)),"time"); r.show(im); return im.pixels[size_t(y)*640+x] & 0xffffff; }
}
int main() try {
    std::ifstream f("build/swarm3.bin",std::ios::binary); check(bool(f),"run node tests/swarm3.mjs first");
    const std::string file{std::istreambuf_iterator<char>(f),{}};
    const char* p = file.data(); const char* const end = p+file.size();
    auto word = [&] { uint32_t v; check(end-p >= 4,"fixture"); std::memcpy(&v,p,4); p += 4; return v; };
    auto wide = [&] { int64_t v; check(end-p >= 8,"fixture"); std::memcpy(&v,p,8); p += 8; return v; };
    std::vector<Data> raw; Data past; mesh3::Scene scene; mesh3::Raster big(1); size_t dots = 0;
    while (p != end) {
        const auto n = word(); const Data packet(p,p+n); p += n;
        raw.push_back(unpack(packet,past)); past.insert(past.end(),raw.back().begin(),raw.back().end()); if (past.size() > 32768) past.erase(past.begin(),past.end()-32768);
        scene.next(packet);
        for (auto hosts = word(); hosts--;) {
            const auto& m = scene.meshes.at(word()); const auto count = word(); size_t live = 0; for (const auto& d : m.swarm->dots) live += d.live;
            check(live == count && m.tris.size() == count*3,"how many dots");
            for (uint32_t i = 0; i < count; ++i, ++dots) {
                const auto slot = word(), color = word(); const auto& d = m.swarm->dots[slot]; check(d.live,"which dots");
                for (int c = 0; c < 3; ++c) { check(d.at[c] == wide(),"places"); } for (int c = 0; c < 3; ++c) check(d.speed[c] == wide(),"speeds");
                const auto& q = m.color[0][i*3]; check((uint32_t(q[0])<<24 | uint32_t(q[1])<<16 | uint32_t(q[2])<<8 | q[3]) == color,"colors");
                for (int c = 0; c < 3; ++c) check(m.pos[i*3+2][c] == int32_t(d.at[c] >> 8),"corners");
            }
        }
        const auto hidden = word(); check(scene.draws[0].hide.size() == hidden,"hidden"); for (auto v : scene.draws[0].hide) check(v == word(),"hidden triangles");
        check(big.draw(scene,soon(20000)),"drawing");
    }
    std::cout << "PASS " << raw.size() << " scenes and " << dots << " dots match JavaScript exactly\n";

    std::mt19937 random(3); size_t tried = 0, kept = 0; mesh3::Raster canvas(0); mesh3::Scene now;
    for (const auto& good : raw) {
        for (int i = 0; i < 100; ++i) {
            auto b = good;
            for (int j = 1+int(random()%4); j--;) { const auto where = std::ptrdiff_t(random()%b.size()); switch (random()%4) { case 0: b[size_t(where)] = uint8_t(random()); break; case 1: b[size_t(where)] ^= uint8_t(1u<<random()%8); break; case 2: b.insert(b.begin()+where,uint8_t(random()%2 ? 255 : random())); break; default: if (b.size() > 1) b.erase(b.begin()+where); } }
            auto copy = now; ++tried;
            try { copy.apply(b); } catch (const std::runtime_error&) { continue; }
            // What got through must stay sound while it moves by itself.
            ++kept; const Data nothing{0,0,0,0,0,0,0,3,0,0,0}; for (int k = 0; k < 3; ++k) copy.apply(nothing);
            if (kept%5 == 0) canvas.draw(copy,soon(60));
        }
        now.apply(good);
    }
    for (const auto& [id,m] : scene.meshes) if (m.swarm) for (size_t i = 0; i < m.swarm->dots.size(); ++i) check(m.swarm->dots[i].at == now.meshes.at(id).swarm->dots[i].at,"a broken copy changed the original");
    std::cout << "PASS " << tried << " broken packets, " << tried-kept << " refused and the rest moved and drawn safely\n";

    check(at(simple({},false),400,200) == 0xc80000 && at(simple({},false),250,150) == 0xc80000,"both triangles");
    check(at(simple({0,1},false),420,300) == 0x808080 && at(simple({0,1},false),250,150) == 0xc80000,"first hidden");
    check(at(simple({1,1},false),420,300) == 0xc80000 && at(simple({1,1},false),250,150) == 0x808080,"second hidden");
    // The dot is five away, so its sides are half a unit: 32 pixels across and 24 up from the middle.
    const auto one = simple({},true);
    check(at(one,324,236) == 0x00c800 && at(one,348,239) == 0x00c800 && at(one,321,219) == 0x00c800,"the dot"); check(at(one,354,238) == 0xc80000 && at(one,316,236) == 0xc80000 && at(one,321,213) == 0xc80000 && at(one,324,244) == 0xc80000,"around the dot");
    std::cout << "PASS hidden triangles and a dot's sides\n";
} catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
