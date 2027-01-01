// Version 2 scenes. Run node tests/mesh-scene2.mjs first. Build with
// -fsanitize=address,undefined where that is available.
#include "rbi_engine.hpp"
#include "mesh_engine.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
using namespace relay;
using Data = std::vector<uint8_t>;
namespace {
std::string contents(const char* name) {
    std::ifstream f(name,std::ios::binary);
    if (!f) throw std::runtime_error(name);
    return {std::istreambuf_iterator<char>(f),{}};
}
void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
Data unpack(const Data& in, const Data& past) {
    z_stream z{};
    inflateInit2(&z,-MAX_WBITS);
    if (!past.empty()) inflateSetDictionary(&z,past.data(),uInt(past.size()));
    Data out(1u<<20);
    z.next_in = const_cast<Bytef*>(in.data()); z.avail_in = uInt(in.size());
    z.next_out = out.data(); z.avail_out = uInt(out.size());
    check(inflate(&z,Z_FINISH) == Z_STREAM_END,"fixture");
    out.resize(z.total_out);
    inflateEnd(&z);
    return out;
}
auto soon(int ms) { return std::chrono::steady_clock::now()+std::chrono::milliseconds(ms); }

// A scene put together by hand: one square facing the eye at a distance, over
// a gray background.
mesh3d::Scene square(double w, std::array<uint8_t,4> color, std::array<uint8_t,4> second, const std::function<void(mesh3d::Style&)>& change) {
    using namespace mesh3d;
    Scene s(2);
    Mesh m;
    for (auto [x,y] : {std::pair{-1,-1},{1,-1},{1,1},{-1,1}}) {
        Vertex v{}; v.x = x*100; v.y = y*100; std::copy(color.begin(),color.end(),v.c);
        m.v.push_back(v); m.second.push_back(second);
    }
    m.tris = {0,1,2,0,2,3}; m.nodes = 1;
    s.meshes.emplace(0u,m);
    Style back; back.stages.push_back({{zero,zero,zero,flat},{zero,zero,zero,flat}}); back.scissor = {0,0,640,480};
    Style own; own.stages.push_back({{zero,zero,zero,shade},{zero,zero,zero,shade}}); own.scissor = back.scissor; own.cmp = 6; own.write = true;
    change(own);
    s.styles.emplace(0u,back); s.styles.emplace(1u,own);
    Eye e; e.p = {1.6f,0,0,0,0,-512/240.f,0,0,0,0,1,1,0,0,0,0}; e.view = {320,240,320,240,.5f,0};
    s.eyes.emplace(0u,e);
    Matrix n{}; n[0] = n[5] = float(w/500); n[10] = 1; n[14] = float(w); n[15] = 1;
    s.nodes = {n};
    Draw a; a.style = 0; a.prim = 0x808080ff; a.box = {0,0,2560,1920};
    Draw b; b.style = 1; b.mesh = 0; b.eye = 0; b.count = 1;
    s.draws = {a,b};
    return s;
}
std::array<int,3> middle(const mesh3d::Scene& s) {
    mesh3d::Raster r(640,480,1,1);
    Image im;
    check(r.draw(s,soon(2000)),"time");
    r.show(false,im);
    const auto c = im.pixels[240*640+320];
    check((im.pixels[0]&0xffffff) == 0x808080,"background");
    return {int(c>>16&255),int(c>>8&255),int(c&255)};
}
void expect(const char* what, std::array<int,3> got, std::array<double,3> want) {
    for (int i = 0; i < 3; ++i) if (std::abs(got[i]-want[i]) > 1.01)
        throw std::runtime_error(std::string(what)+": got "+std::to_string(got[i])+", wanted "+std::to_string(want[i]));
}
}
int main() try {
    const auto file = contents("build/mesh-scene2.bin");
    std::vector<Data> raw;
    Data past;
    mesh3d::Scene scene(2);
    mesh3d::Raster big(640,480,1,1);
    size_t matrices = 0, corners = 0;
    const char* p = file.data(); const char* const end = p+file.size();
    auto word = [&] { uint32_t v; check(end-p >= 4,"fixture"); std::memcpy(&v,p,4); p += 4; return v; };
    while (p != end) {
        const auto n = word(), nodes = word(), draws = word(), held = word();
        Data packet(p,p+n); p += n;
        raw.push_back(unpack(packet,past));
        past.insert(past.end(),raw.back().begin(),raw.back().end());
        if (past.size() > 32768) past.erase(past.begin(),past.end()-32768);
        scene.next(packet);
        check(scene.nodes.size() == nodes && scene.draws.size() == draws && scene.meshes.size() == held,"scene shape");
        for (const auto& m : scene.nodes) {
            const bool there = *p++;
            check(there == m.has_value(),"live matrices");
            if (there) { check(!std::memcmp(p,m->data(),64),"matrix bits"); p += 64; ++matrices; }
        }
        for (uint32_t i = 0; i < held; ++i) {
            const auto& m = scene.meshes.at(word());
            check(m.v.size() == word(),"mesh size");
            for (size_t k = 0; k < m.v.size(); ++k, ++corners) {
                const int32_t at[] = {m.v[k].x,m.v[k].y,m.v[k].z};
                const std::array<uint8_t,4> none{}, two = m.second.empty() ? none : m.second[k];
                check(!std::memcmp(p,at,12) && !std::memcmp(p+12,m.v[k].c,4) && !std::memcmp(p+16,two.data(),4),"edited corner");
                p += 20;
            }
        }
        check(big.draw(scene,soon(5000)),"drawing");
    }
    check(raw.size() == 120,"all scenes");
    std::cout << "PASS " << raw.size() << " scenes, " << matrices << " matrices and " << corners << " corners match JavaScript\n";

    std::mt19937 random(1);
    size_t tried = 0, kept = 0;
    mesh3d::Raster canvas(160,120,1,1);
    auto attack = [&](const mesh3d::Scene& before, const Data& b) {
        auto copy = before;
        ++tried;
        try { copy.apply(b); } catch (const std::runtime_error&) { return; }
        ++kept;
        canvas.draw(copy,soon(50));
    };
    mesh3d::Scene at(2);
    for (size_t f = 0; f < raw.size(); ++f) {
        const auto& good = raw[f];
        if (f < 3) for (size_t n = 0; n < good.size(); n += f ? 5 : 11) attack(at,Data(good.begin(),good.begin()+n));
        for (int i = 0; i < 150; ++i) {
            auto b = good;
            for (int k = 1+random()%4; k--;) {
                const auto where = random()%b.size();
                switch (random()%4) {
                    case 0: b[where] = uint8_t(random()); break;
                    case 1: b[where] ^= uint8_t(1u<<random()%8); break;
                    case 2: b.insert(b.begin()+where,uint8_t(random()%2 ? 255 : random())); break;
                    default: if (b.size() > 1) b.erase(b.begin()+where);
                }
            }
            attack(at,b);
        }
        at.apply(good);
    }
    std::cout << "PASS " << tried << " broken packets, " << tried-kept << " refused and the rest drawn safely\n";

    // Shading worked out by hand.
    using mesh3d::Style;
    const double g = 128;
    expect("solid",middle(square(50,{200,100,50,255},{},[](Style&) {})),{200,100,50});
    expect("see-through",middle(square(50,{200,100,50,64},{},[](Style& s) { s.src = 4; s.dst = 5; })),{200*64/255.+g*191/255,100*64/255.+g*191/255,50*64/255.+g*191/255});
    expect("multiplied",middle(square(50,{200,100,50,255},{},[](Style& s) { s.src = 0; s.dst = 2; })),{200*g/255,100*g/255,50*g/255});
    expect("added",middle(square(50,{100,20,50,255},{},[](Style& s) { s.src = s.dst = 1; })),{100+g,20+g,50+g});
    expect("second color",middle(square(50,{200,100,50,255},{30,40,90,0},[](Style& s) { s.second = true; })),{230,140,140});
    expect("cut away",middle(square(50,{200,100,50,100},{},[](Style& s) { s.cut = Style::Cut::level; s.level = 128/255.f; })),{g,g,g});
    expect("behind",middle(square(50,{200,100,50,255},{},[](Style& s) { s.cmp = 1; })),{g,g,g});
    {
        auto s = square(50,{200,100,50,255},{0,0,0,51},[](Style& y) { y.second = y.vertex = true; });
        s.fog.vertex = {1,0,0,1};
        expect("corner fog",middle(s),{200*.8+255*.2,80,40});
        s = square(50,{200,100,50,255},{},[](Style& y) { y.table = true; });
        s.fog.table = {0,0,1,1}; s.fog.density = 300; // 300/50 is 6: the third row, half way
        for (auto& v : s.fog.at) v = {1,1};
        s.fog.at[2*16+8] = {.9f,.5f};
        expect("table fog",middle(s),{100,50,50*.5+255*.5});
        s.fog.density = 312.5f; // 6.25 falls on the next entry
        s.fog.at[2*16+9] = {.9f,.25f};
        expect("table fog, next entry",middle(s),{150,75,50*.75+255*.25});
    }
    // Two see-through squares come out the same whichever is listed first.
    {
        auto s = square(50,{255,0,0,128},{},[](Style& y) { y.src = 4; y.dst = 5; y.sort = true; y.write = false; });
        auto m = s.meshes.at(0);
        for (auto& v : m.v) { v.c[0] = 0; v.c[1] = 255; }
        s.meshes.emplace(1u,m);
        auto n = *s.nodes[0]; n[14] = 60; s.nodes.push_back(n);
        auto d = s.draws[1]; d.mesh = 1; d.nodes[0] = 1;
        s.draws.push_back(d);
        const auto one = middle(s);
        std::swap(s.draws[1],s.draws[2]);
        check(one == middle(s) && one[0] > one[1],"sorting");
        s.draws[2].hide = {{0,2}}; // the nearer one
        check(middle(s)[1] > middle(s)[0],"hidden triangles");
    }
    std::cout << "PASS blends, second colors, cutouts, both fogs, sorting and hidden ranges\n";

    // The setup asks for a version, and the older one still refuses new flags.
    for (const auto& [setup,good] : {std::pair<std::string,bool>{"{\"setup\":{\"scene\":2,\"size\":[640,480]},\"images\":[]}",true},
                                     {"{\"setup\":{\"scene\":2,\"size\":[320,240]},\"images\":[]}",false},
                                     {"{\"setup\":{\"scene\":3,\"size\":[640,480]},\"images\":[]}",false}}) {
        struct Other final : rbi::Decoder { void reset() noexcept override {} void start(rbi::Bytes) override {} void draw(rbi::Bytes, Image&) override {} };
        rbi::SceneEngine e(std::make_unique<Other>(),{});
        bool ok = true;
        try { e.start({reinterpret_cast<const uint8_t*>(setup.data()),setup.size()}); } catch (const std::runtime_error&) { ok = false; }
        check(ok == good,"setup "+setup);
    }
    bool stopped = false;
    try { mesh3d::Scene(1).apply(Data{4,0,0,0,0,0,0,0,0,3,0,0,0,0}); } catch (const std::runtime_error&) { stopped = true; }
    check(stopped,"version 1 flags");
    std::cout << "PASS versions\n";
} catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
