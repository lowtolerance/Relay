// Version 3 scenes. Run node tests/scene3.mjs first. Build with -fsanitize=address,undefined where that is available.
#include "mesh_engine.hpp"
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
    Data out(1u<<20);
    z.next_in = const_cast<Bytef*>(in.data()); z.avail_in = uInt(in.size()); z.next_out = out.data(); z.avail_out = uInt(out.size());
    check(inflate(&z,Z_FINISH) == Z_STREAM_END,"fixture"); out.resize(z.total_out); inflateEnd(&z); return out;
}
auto soon(int ms) { return std::chrono::steady_clock::now()+std::chrono::milliseconds(ms); }
using mesh3::Scene; using mesh3::Style; using mesh3::Draw;
enum { Cp, Ap, C0, A0, C1, A1, C2, A2, Tex, TexA, Lit, LitA, One, Half, Fixed, None };
// One square ten away and facing the eye, over gray. Its color is the corner color unless the test changes that.
Scene square(std::array<uint8_t,4> color, const std::function<void(Style&, Draw&, mesh3::Mesh&, Scene&)>& change) {
    Scene s; s.back = 0x808080ff;
    mesh3::Mesh m; m.n = 4; m.has = mesh3::NORMAL | mesh3::COLOR; m.scale = 1; m.pos = {{-5,-5,0},{5,-5,0},{5,5,0},{-5,5,0}}; m.normal.assign(4,{0,0,127}); m.color[0].assign(4,color); m.tris = {0,1,2,0,2,3}; m.box();
    Style y; mesh3::Step t{}; t.color[0] = t.color[1] = t.color[2] = None; t.color[3] = Lit; t.alpha[0] = t.alpha[1] = t.alpha[2] = 7; t.alpha[3] = 5; t.rgb.clamp = t.a.clamp = 1; t.map = -1; t.litSwap = t.mapSwap = 0xe4; y.steps = {t}; y.cmp = 3; y.write = true; y.box = {0,0,640,480};
    mesh3::Eye e; e.p = {1,0,0,0,0,1,0,0,0,0,-.01f,-1,0,0,-1.01f,0}; e.view = {320,-240,320,240,1,1}; s.eyes.emplace(0u,e);
    mesh3d::Matrix n{}; n[0] = n[5] = n[10] = n[15] = 1; n[14] = -10; s.nodes = {n};
    Draw d; d.nodes = 1; d.tex.fill(-1);
    change(y,d,m,s);
    s.meshes.emplace(0u,m); s.styles.emplace(0u,y); s.draws = {d}; return s;
}
void expect(const char* what, const Scene& s, std::array<double,3> want) {
    mesh3::Raster r(1); Image im; check(r.draw(s,soon(5000)),"time"); r.show(im);
    check((im.pixels[0] & 0xffffff) == (s.back>>8),std::string(what)+": background");
    const auto c = im.pixels[240*640+320]; const int got[] = {int(c>>16&255),int(c>>8&255),int(c&255)};
    for (int i = 0; i < 3; ++i) if (std::abs(got[i]-want[i]) > 1.01) throw std::runtime_error(std::string(what)+": got "+std::to_string(got[i])+", wanted "+std::to_string(want[i]));
}
void plain(Style&, Draw&, mesh3::Mesh&, Scene&) {}
}
int main() try {
    std::ifstream f("build/scene3.bin",std::ios::binary); check(bool(f),"run node tests/scene3.mjs first");
    const std::string file{std::istreambuf_iterator<char>(f),{}};
    std::vector<Data> raw; Data past; Scene scene; mesh3::Raster big(1); size_t matrices = 0, corners = 0;
    const char* p = file.data(); const char* const end = p+file.size();
    auto word = [&] { uint32_t v; check(end-p >= 4,"fixture"); std::memcpy(&v,p,4); p += 4; return v; };
    auto equal = [&](const void* q, size_t n, const char* what) { check(size_t(end-p) >= n && !std::memcmp(p,q,n),what); p += n; };
    while (p != end) {
        const auto n = word(), nodes = word(), draws = word(), held = word();
        const Data packet(p,p+n); p += n; raw.push_back(unpack(packet,past)); past.insert(past.end(),raw.back().begin(),raw.back().end()); if (past.size() > 32768) past.erase(past.begin(),past.end()-32768);
        scene.next(packet); check(scene.nodes.size() == nodes && scene.draws.size() == draws && scene.meshes.size() == held,"scene shape");
        for (const auto& m : scene.nodes) { const bool there = *p++; check(there == m.has_value(),"live matrices"); if (there) { equal(m->data(),64,"matrix bits"); ++matrices; } }
        for (uint32_t i = 0; i < held; ++i) {
            const auto& m = scene.meshes.at(word()); check(m.n == word(),"mesh size"); corners += m.n;
            equal(m.pos.data(),m.n*12,"places"); if (!m.normal.empty()) equal(m.normal.data(),m.n*3,"directions");
            for (const auto& c : m.color) if (!c.empty()) equal(c.data(),m.n*4,"colors");
            for (const auto& c : m.coord) if (!c.empty()) equal(c.data(),m.n*8,"coordinates");
        }
        for (const auto& d : scene.draws) { std::array<int32_t,48> c; std::copy(d.color.begin(),d.color.end(),c.begin()); equal(c.data(),sizeof c,"fixed colors"); for (int i = 0; i < d.lamps; ++i) equal(scene.cells[d.lamp[i]]->v.data(),64,"lamps"); for (int i = 0; i < d.paths; ++i) equal(scene.cells[d.path[i]]->v.data(),48,"coordinate matrices"); }
        check(big.draw(scene,soon(20000)),"drawing");
    }
    check(raw.size() == 120,"all scenes");
    std::cout << "PASS " << raw.size() << " scenes, " << matrices << " matrices and " << corners << " corners match JavaScript\n";

    std::mt19937 random(1); size_t tried = 0, kept = 0; mesh3::Raster canvas(0);
    auto attack = [&](const Scene& before, const Data& b) { auto copy = before; ++tried; try { copy.apply(b); } catch (const std::runtime_error&) { return; } ++kept; if (kept%3 == 0) canvas.draw(copy,soon(60)); };
    Scene at;
    for (size_t k = 0; k < raw.size(); ++k) {
        const auto& good = raw[k];
        if (k < 3) for (size_t n = 0; n < good.size(); n += 13) attack(at,Data(good.begin(),good.begin()+std::ptrdiff_t(n)));
        for (int i = 0; i < 120; ++i) {
            auto b = good;
            for (int j = 1+int(random()%4); j--;) { const auto where = std::ptrdiff_t(random()%b.size()); switch (random()%4) { case 0: b[size_t(where)] = uint8_t(random()); break; case 1: b[size_t(where)] ^= uint8_t(1u<<random()%8); break; case 2: b.insert(b.begin()+where,uint8_t(random()%2 ? 255 : random())); break; default: if (b.size() > 1) b.erase(b.begin()+where); } }
            attack(at,b);
        }
        at.apply(good);
    }
    std::cout << "PASS " << tried << " broken packets, " << tried-kept << " refused and the rest drawn safely\n";

    const double g = 128;
    expect("solid",square({200,100,50,255},plain),{200,100,50});
    expect("see-through",square({200,100,50,64},[](Style& y, Draw&, auto&, auto&) { y.src = 4; y.dst = 5; }),{200*64/255.+g*191/255,100*64/255.+g*191/255,50*64/255.+g*191/255});
    expect("taken away",square({100,20,50,255},[](Style& y, Draw&, auto&, auto&) { y.subtract = true; }),{28,108,78});
    expect("cut away",square({200,100,50,100},[](Style& y, Draw&, auto&, auto&) { y.cut = true; y.cut0 = 6; y.ref0 = 128; }),{g,g,g});
    expect("turned away",square({200,100,50,255},[](Style& y, Draw&, auto&, auto&) { y.cull = 2; }),{200,100,50});
    expect("turned toward",square({200,100,50,255},[](Style& y, Draw&, auto&, auto&) { y.cull = 1; }),{g,g,g});
    expect("too deep",square({200,100,50,255},[](Style& y, Draw&, auto&, auto&) { y.cmp = 4; }),{g,g,g});
    // (d + half) + (1 - c) * a + c * b, doubled, with a and b fixed colors.
    expect("one step",square({0,0,0,255},[](Style& y, Draw& d, auto&, auto&) { auto& t = y.steps[0]; t.color[0] = C0; t.color[1] = C1; t.color[2] = Fixed; t.color[3] = C2; t.fixedColor = 12; t.rgb.scale = 1; d.color[4] = 40; d.color[8] = 80; d.color[16] = 51; d.color[12] = 10; d.color[5] = 200; }),{2*(10+40*.8+80*.2),255,0});
    // Each step rearranges the corner's color its own way: red for all three, and then green added.
    expect("rearranged twice",square({100,40,5,255},[](Style& y, Draw&, auto&, auto&) { auto& t = y.steps[0]; t.color[0] = t.color[1] = t.color[2] = None; t.color[3] = 10; t.lit = 0; t.litSwap = 0xc0; auto u = t; u.color[0] = 10; u.color[3] = Cp; u.litSwap = 0xd5; y.steps.push_back(u); }),{140,140,140});
    // Without a clamp the first step goes below zero, and the second brings it back.
    expect("two steps",square({0,0,0,255},[](Style& y, Draw& d, auto&, auto&) { auto& t = y.steps[0]; t.color[0] = C0; t.color[3] = None; t.rgb.op = 1; t.rgb.clamp = 0; d.color[4] = 50; d.color[8] = 90; auto u = t; u.color[0] = C1; u.color[3] = Cp; u.rgb = {0,0,1,0,0}; y.steps.push_back(u); }),{40,0,0});
    expect("comparing",square({0,0,0,255},[](Style& y, Draw& d, auto&, auto&) { auto& t = y.steps[0]; t.color[0] = C0; t.color[1] = C1; t.color[2] = C2; t.color[3] = None; t.rgb.bias = 3; t.rgb.scale = 3; for (int i = 0; i < 3; ++i) { d.color[4+i] = int16_t(i*50); d.color[8+i] = 50; d.color[12+i] = 200; } }),{0,0,200});
    // A lamp five away in front of the middle, half as bright for each unit of distance over its constant.
    expect("lamp",square({200,100,50,255},[](Style& y, Draw& d, auto&, Scene& s) {
        mesh3::Channel c{}; c.rgb = {true,true,false,2,3,1}; c.a = {true,false,false,0,0,0}; y.light[0] = c; y.lamps = 1; d.lamps = 1; d.color[32] = d.color[33] = d.color[34] = 20;
        mesh3::Cell q; q.n = 16; q.v = {255,255,0,255,1,0,0,1,.2f,0,0,0,10000,0,0,1}; q.v[12] = 9990; q.v[8] = .0001f; s.cells = {q}; }),{200*(20+255/2.)/255,100*(20+255/2.)/255,50*20/255.});
    expect("fog",square({200,100,50,255},[](Style& y, Draw&, auto&, auto&) { y.fog = {2,true,.5f,0,-.25f,{0,0,255}}; }),[] { const double z = 1-(1.01-.1)/10, e = .5*z+.25; return std::array<double,3>{200*(1-e),100*(1-e),50*(1-e)+255*e}; }());
    expect("picture",square({255,255,255,255},[](Style& y, Draw& d, auto&, Scene& s) {
        { mesh3d::Texture t; t.w = t.h = 2; t.px = {0xff0000ffu,0xff00ff00u,0xffff0000u,0xffffffffu}; s.textures.emplace(0u,t); }
        d.maps = 1; d.tex[0] = 0; y.art[0] = {true,mesh3d::Wrap::repeat,mesh3d::Wrap::repeat,false,false,0,0}; y.paths = {{0,false}}; d.paths = 1; mesh3::Cell c; c.n = 12; c.v = {0,0,0,1.5f,0,0,0,.5f,0,0,0,1}; s.cells = {c}; auto& t = y.steps[0]; t.map = 0; t.color[3] = Tex; }),{0,255,0});
    expect("corner fog",square({200,100,50,255},[](Style& y, Draw&, auto&, auto&) { y.fog = {3,true,.5f,0,-.25f,{0,0,255}}; }),[] { const double z = 1-(1.01-.1)/10, e = .5*z+.25; return std::array<double,3>{200*(1-e),100*(1-e),50*(1-e)+255*e}; }());
    { Scene s; mesh3::Raster r(0); Image im; s.back = 0xc86432ffu; s.gamma = 200; check(r.draw(s,soon(5000)),"time"); r.show(im); for (int c = 0; c < 3; ++c) check(std::abs(int(im.pixels[0]>>(16-c*8)&255)-std::lround(255*std::sqrt((s.back>>(24-c*8)&255)/255.))) < 1,"gamma"); }
    { Scene s; mesh3::Raster r(0); Image im; s.back = 0x336699ffu; check(r.draw(s,soon(5000)),"time"); s.back = 0; s.keep = true; check(r.draw(s,soon(5000)),"time"); r.show(im); check((im.pixels[0]&0xffffff) == 0x336699,"keeping the last picture"); s.keep = false; check(r.draw(s,soon(5000)),"time"); r.show(im); check(!(im.pixels[0]&0xffffff),"starting over"); }
    std::cout << "PASS steps, comparing, blending, cutouts, depth, sides, lamps, fog, gamma, keeping and pictures\n";

    for (const auto& [setup,good] : {std::pair<std::string,bool>{"{\"setup\":{\"scene\":3,\"size\":[640,480]},\"images\":[]}",true},{"{\"setup\":{\"scene\":3,\"size\":[320,240]},\"images\":[]}",false},{"{\"setup\":{\"scene\":4,\"size\":[640,480]},\"images\":[]}",false}}) {
        struct Other final : rbi::Decoder { void reset() noexcept override {} void start(rbi::Bytes) override {} void draw(rbi::Bytes, Image&) override {} };
        rbi::SceneEngine e(std::make_unique<Other>(),{}); bool ok = true;
        try { e.start({reinterpret_cast<const uint8_t*>(setup.data()),setup.size()}); } catch (const std::runtime_error&) { ok = false; }
        check(ok == good,"setup "+setup);
    }
    std::cout << "PASS versions\n";
} catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
