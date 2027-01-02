// SPDX-License-Identifier: MIT
// Copyright (c) 2027 lowtolerance
// SCENE3: retained models with normals, up to eight pictures and sixteen shading steps, and lamps with a place and a cone.
// This half unpacks packets and keeps the scene. scene3_raster.hpp draws it. Every number comes from the network, so each
// one is checked before use. rbi/SCENE3.md describes the format. It names no console.
#pragma once
#include "mesh_scene.hpp"
#include <memory>
// Windows headers make these two words vanish. They come back at the end, because those headers need them.
#pragma push_macro("near")
#pragma push_macro("far")
#undef near
#undef far

namespace relay::mesh3 {
using mesh3d::Bytes; using mesh3d::Json; using mesh3d::Matrix; using mesh3d::Reader; using mesh3d::Texture; using mesh3d::Wrap; using mesh3d::require;
struct Limits {
    static constexpr size_t packet = 16u << 20;      // after inflating
    static constexpr size_t textures = 4096, texels = 16u << 20;
    static constexpr size_t meshes = 16384, corners = 2u << 20, vertices = 65535, held = 64u << 20; // held: bytes of corner values
    static constexpr size_t styles = 4096, style = 8192, eyes = 4096, cells = 4096, cell = 16;
    static constexpr size_t steps = 16, maps = 8, paths = 8, lamps = 8, matrices = 64, colors = 48, nodes = 8192;
    static constexpr size_t draws = 8192, drawn = 1500000; // corners in one picture
    static constexpr size_t moves = 255;
    static constexpr int32_t reach = 1 << 27;
    static constexpr size_t dots = 16384, laws = 4096, shades = 64, lots = 64, hidden = 8192;
};
enum : uint32_t { NORMAL = 1, COLOR = 2, NODES = 8, COORDS = 16, ALL = 0xfff, SWARM = 0x1000 };
// Many small triangles that move by themselves, one step for every packet. All whole numbers, so both ends agree.
struct Law {
    std::array<int64_t,3> grow{}, pull{}; // grow in 65536ths of the speed
    std::vector<std::pair<uint32_t,int64_t>> colors; // each color, and the age at which it ends
    int64_t life{};
};
struct Swarm {
    struct Dot { bool live{}; std::array<int64_t,3> at{}, speed{}; int64_t age{}; std::shared_ptr<const Law> law; }; // at and speed in 256ths
    static constexpr int64_t fast = int64_t(1) << 30;
    std::vector<Dot> dots;
    std::array<float,12> sides{}; // to the second and third corner as the eye sees it: x, y and z, each so much and so much more with distance
    void settle(Dot& d) const { if (d.age >= d.law->life) d.live = false; for (auto v : d.at) if (std::abs(v) > int64_t(Limits::reach)*256) d.live = false; }
    void step() {
        for (auto& d : dots) if (d.live) {
            ++d.age;
            for (int c = 0; c < 3; ++c) { const auto v = d.speed[c]; d.at[c] += v; d.speed[c] = std::clamp(v+((v*d.law->grow[c]) >> 16)+d.law->pull[c],-fast,fast); }
            settle(d);
        }
    }
};
struct Mesh {
    uint32_t n{}, has{};
    float scale{};
    std::vector<std::array<int32_t,3>> pos, before;
    std::vector<std::array<int8_t,3>> normal;
    std::array<std::vector<std::array<uint8_t,4>>,2> color;
    std::vector<uint8_t> node;
    std::array<std::vector<std::array<int32_t,2>>,8> coord;
    std::array<float,8> coordScale{};
    std::vector<uint16_t> tris;
    int nodes = 1;
    std::shared_ptr<Swarm> swarm; // its corners follow from this
    std::array<float,3> low{}, high{}; // a box around it
    void box() {
        std::array<int32_t,3> a = pos[0], b = a;
        for (const auto& v : pos) for (int c = 0; c < 3; ++c) { a[c] = std::min(a[c],v[c]); b[c] = std::max(b[c],v[c]); }
        for (int c = 0; c < 3; ++c) { low[c] = float(a[c])*scale; high[c] = float(b[c])*scale; }
    }
    size_t bytes() const { return swarm ? swarm->dots.size()*(sizeof(Swarm::Dot)+3*42) : size_t(n)*(40+coordCount()*8)+tris.size()*2; }
    size_t coordCount() const { size_t k = 0; for (auto& c : coord) k += !c.empty(); return k; }
};
struct Step {
    uint8_t color[4], alpha[4];
    struct Math { uint8_t bias, op, clamp, scale, to; } rgb, a;
    uint8_t fixedColor, fixedAlpha;
    int8_t map; // -1 unused, -2 white
    uint8_t path, lit, litSwap, mapSwap;
};
struct Channel { struct Part { bool vertex, on, ambientVertex; uint8_t diffuse, falloff, lamps; } rgb, a; };
struct Style {
    std::vector<Step> steps;
    struct Art { bool used{}; Wrap x{}, y{}; bool large{}, small{}; uint8_t mips{}; float bias{}; };
    std::array<Art,8> art;
    struct Path { uint8_t from{}; bool three{}; };
    std::vector<Path> paths;
    std::array<std::optional<Channel>,2> light;
    bool cut{}; uint8_t cut0 = 7, ref0{}, cut1 = 7, ref1{}, join{};
    uint8_t src = 1, dst = 0; bool subtract{}, rgb = true, alpha = true;
    int solid = -1; // a fixed alpha to leave behind
    uint8_t cmp = 7; bool write{};
    uint8_t cull{};
    struct Fog { uint8_t kind{}; bool flat{}; float a{}, b{}, c{}; std::array<float,3> color{}; } fog;
    std::array<int,4> box{};
    uint32_t lamps{}; // how many lamps it may name
    bool sort{}; // neighboring calls with this set are drawn face by face, farthest first
};
struct Eye { Matrix p{}; std::array<float,6> view{}; };
struct Cell { uint8_t n{}; std::array<float,Limits::cell> v{}; };
struct Draw {
    uint32_t style{}, mesh{}, eye{};
    uint8_t maps{}, colors{}, nodes{}, lamps{}, paths{};
    std::array<int64_t,8> tex{};
    std::array<int16_t,Limits::colors> color{};
    std::array<uint16_t,Limits::matrices> node{};
    std::array<uint16_t,8> lamp{}, path{};
    std::vector<uint32_t> hide; // triangles to leave out: how many to pass, how many to skip, and so on
};

class Scene {
public:
    std::unordered_map<uint32_t,Texture> textures;
    std::unordered_map<uint32_t,Mesh> meshes;
    std::unordered_map<uint32_t,Style> styles;
    std::unordered_map<uint32_t,Eye> eyes;
    std::vector<std::optional<Cell>> cells;
    std::vector<std::optional<Matrix>> nodes;
    std::vector<Draw> draws;
    uint32_t back = 255;
    bool keep{}; // draw over the last picture instead of the background
    uint32_t gamma = 100; // the finished picture is brightened to the power of 100/gamma
    uint64_t changes{}; // goes up when artwork comes or goes

    void next(Bytes packet) { apply(inflatePacket(packet)); }
    // One unpacked packet. A throw leaves a scene that must be thrown away.
    void apply(Bytes raw) {
        Reader r(raw);
        const auto flags = r.count(31);
        for (auto& [id,m] : meshes) if (m.swarm) { if (m.swarm.use_count() > 1) m.swarm = std::make_shared<Swarm>(*m.swarm); m.swarm->step(); }
        if (flags & 1) {
            forget(r,textures,[&](const Texture& t) { texels -= t.px.size(); ++changes; });
            forget(r,meshes,[&](const Mesh& m) { corners -= weight(m); held -= m.bytes(); });
            forget(r,styles,[](const Style&) {});
            forget(r,eyes,[](const Eye&) {});
        }
        if (flags & 2) back = r.word();
        keep = flags & 16;
        if (flags & 8) { gamma = uint32_t(r.count(400)); require(gamma >= 25); }
        for (auto n = r.many(Limits::textures); n--;) {
            auto t = mesh3d::Scene::picture(r,2);
            require(textures.size() < Limits::textures && (texels += t.px.size()) <= Limits::texels);
            textures.emplace(made[0]++,std::move(t)); ++changes;
        }
        for (auto n = r.many(Limits::meshes); n--;) {
            auto m = mesh(r);
            require(meshes.size() < Limits::meshes && (corners += weight(m)) <= Limits::corners && (held += m.bytes()) <= Limits::held);
            meshes.emplace(made[1]++,std::move(m));
        }
        for (auto n = r.many(Limits::meshes); n--;) edit(r);
        if (flags & 4) swarms(r);
        for (auto& [id,m] : meshes) if (m.swarm) spread(m);
        for (auto n = r.many(Limits::styles); n--;) {
            const auto text = r.bytes(r.count(Limits::style));
            require(styles.size() < Limits::styles);
            styles.emplace(made[2]++,style(Json::parse({reinterpret_cast<const char*>(text.data()),text.size()})));
        }
        for (auto n = r.many(Limits::eyes); n--;) {
            Eye e;
            for (auto& v : e.p) v = r.f();
            for (auto& v : e.view) v = r.f();
            require(eyes.size() < Limits::eyes);
            eyes.emplace(made[3]++,e);
        }
        for (auto n = r.many(Limits::cells); n--;) {
            const auto at = r.count(Limits::cells-1);
            Cell c; c.n = uint8_t(r.count(Limits::cell));
            for (int i = 0; i < c.n; ++i) c.v[i] = r.f();
            if (at >= cells.size()) cells.resize(at+1);
            cells[at] = c;
        }
        list(r);
        moves(r);
        require(!r.left());
        sweep();
        check();
    }
private:
    uint32_t made[4]{};
    std::array<std::shared_ptr<const Law>,Limits::laws> laws;
    static size_t weight(const Mesh& m) { return m.swarm ? m.swarm->dots.size()*3 : m.tris.size(); }
    size_t texels = 0, corners = 0, held = 0;
    std::vector<uint8_t> past;

    std::vector<uint8_t> inflatePacket(Bytes in) {
        require(!in.empty() && in.size() <= Limits::packet);
        z_stream z{};
        z.next_in = const_cast<Bytef*>(in.data());
        z.avail_in = uInt(in.size());
        if (inflateInit2(&z,-MAX_WBITS) != Z_OK) throw std::bad_alloc();
        struct Close { z_stream* z; ~Close() { inflateEnd(z); } } close{&z};
        if (!past.empty()) require(inflateSetDictionary(&z,past.data(),uInt(past.size())) == Z_OK);
        std::vector<uint8_t> out(std::min<size_t>(Limits::packet+1,in.size()*4+1024));
        for (;;) {
            z.next_out = out.data()+z.total_out;
            z.avail_out = uInt(out.size()-z.total_out);
            const int status = inflate(&z,Z_NO_FLUSH);
            if (status == Z_STREAM_END) break;
            require((status == Z_OK || status == Z_BUF_ERROR) && !z.avail_out && out.size() <= Limits::packet);
            out.resize(std::min(Limits::packet+1,out.size()*2));
        }
        require(!z.avail_in && z.total_out <= Limits::packet);
        out.resize(z.total_out);
        past.insert(past.end(),out.size() > 32768 ? out.end()-32768 : out.begin(),out.end());
        if (past.size() > 32768) past.erase(past.begin(),past.end()-32768);
        return out;
    }
    template<class Map, class Gone>
    static void forget(Reader& r, Map& map, Gone gone) {
        uint64_t id = 0;
        for (auto n = r.many(map.size()); n--;) {
            id += r.u();
            require(id <= UINT32_MAX);
            const auto it = map.find(uint32_t(id));
            require(it != map.end());
            gone(it->second);
            map.erase(it);
        }
    }
    template<size_t K> static void run(Reader& r, std::vector<std::array<int32_t,K>>& a) {
        for (size_t c = 0; c < K; ++c) {
            int64_t at = 0;
            for (auto& v : a) { at += r.between(-2*Limits::reach,2*Limits::reach); require(std::abs(at) <= Limits::reach); v[c] = int32_t(at); }
        }
    }
    template<class T> static void planes(Reader& r, std::vector<T>& a) {
        for (size_t c = 0; c < std::tuple_size_v<T>; ++c) for (auto& v : a) v[c] = typename T::value_type(uint8_t(v[c])+r.byte());
    }
    static float power(Reader& r) { return float(std::ldexp(1.0,r.between(-60,60))); }
    static Mesh mesh(Reader& r) {
        Mesh m;
        m.n = uint32_t(r.count(Limits::vertices)); m.has = uint32_t(r.count(SWARM));
        if (m.has == SWARM) return swarm(r,m.n);
        require(m.n && size_t(m.n)*3 <= r.left());
        m.scale = power(r);
        m.pos.resize(m.n); run(r,m.pos); m.box();
        if (m.has & NORMAL) { m.normal.resize(m.n); planes(r,m.normal); }
        for (int j = 0; j < 2; ++j) if (m.has & (COLOR << j)) { m.color[j].resize(m.n); planes(r,m.color[j]); }
        if (m.has & NODES) {
            const auto b = r.bytes(m.n);
            m.node.assign(b.begin(),b.end());
            m.nodes = 1+*std::max_element(m.node.begin(),m.node.end());
            require(size_t(m.nodes) <= Limits::matrices);
        }
        for (int j = 0; j < 8; ++j) if (m.has & (COORDS << j)) { m.coordScale[j] = power(r); m.coord[j].resize(m.n); run(r,m.coord[j]); }
        const auto tris = r.count(Limits::drawn/3);
        require(tris*3 <= r.left());
        m.tris.resize(tris*3);
        int64_t at = 0;
        for (auto& t : m.tris) { at += r.between(-65535,65535); require(at >= 0 && at < m.n); t = uint16_t(at); }
        return m;
    }
    void edit(Reader& r) {
        const auto it = meshes.find(uint32_t(r.count(UINT32_MAX)));
        require(it != meshes.end());
        auto& m = it->second;
        require(!m.swarm);
        const auto what = uint32_t(r.count(ALL));
        require(what && m.n <= r.left());
        if (what & 1) {
            // Places are guessed from the last step.
            auto now = m.pos;
            const auto& old = m.before.empty() ? now : m.before;
            for (int c = 0; c < 3; ++c) for (size_t i = 0; i < now.size(); ++i) {
                const int64_t at = 2*int64_t(now[i][c])-old[i][c]+r.between(-4*Limits::reach,4*Limits::reach-1);
                require(std::abs(at) <= Limits::reach);
                m.pos[i][c] = int32_t(at);
            }
            m.before = std::move(now);
            m.box();
        }
        if (what & 2) { require(m.has & NORMAL); planes(r,m.normal); }
        for (int j = 0; j < 2; ++j) if (what & (4u << j)) { require(m.has & (COLOR << j)); planes(r,m.color[j]); }
        for (int j = 0; j < 8; ++j) if (what & (16u << j)) {
            require(m.has & (COORDS << j));
            for (int c = 0; c < 2; ++c) for (auto& v : m.coord[j]) { const int64_t at = int64_t(v[c])+r.between(-2*Limits::reach,2*Limits::reach); require(std::abs(at) <= Limits::reach); v[c] = int32_t(at); }
        }
    }
    static Mesh swarm(Reader& r, size_t size) {
        require(size && size <= Limits::dots);
        Mesh m;
        m.has = COLOR | NODES | COORDS; m.scale = power(r); m.coordScale[0] = power(r);
        m.swarm = std::make_shared<Swarm>();
        m.swarm->dots.resize(size);
        m.coord[0].resize(3);
        for (auto& c : m.coord[0]) for (auto& v : c) v = r.between(-32767,32767);
        for (auto& v : m.swarm->sides) { v = r.f(); require(std::abs(v) <= 1e9f); }
        return m;
    }
    // The triangles a swarm is now. Its three corners share a place, and the sides set them apart when it is drawn.
    static void spread(Mesh& m) {
        const std::array<std::array<int32_t,2>,3> uv{m.coord[0][0],m.coord[0][1],m.coord[0][2]};
        size_t n = 0;
        for (const auto& d : m.swarm->dots) n += d.live;
        m.n = uint32_t(std::max<size_t>(1,n)*3);
        m.pos.assign(m.n,{}); m.color[0].resize(m.n); m.node.resize(m.n); m.coord[0].resize(m.n); m.tris.resize(n*3);
        size_t i = 0;
        for (const auto& d : m.swarm->dots) if (d.live) {
            uint32_t c = 0;
            for (const auto& [color,until] : d.law->colors) if (d.age < until) { c = color; break; }
            for (int k = 0; k < 3; ++k, ++i) {
                m.pos[i] = {int32_t(d.at[0] >> 8),int32_t(d.at[1] >> 8),int32_t(d.at[2] >> 8)};
                m.color[0][i] = {uint8_t(c >> 24),uint8_t(c >> 16),uint8_t(c >> 8),uint8_t(c)};
                m.tris[i] = uint16_t(i);
            }
        }
        for (i = 0; i < m.n; ++i) { m.node[i] = uint8_t(i%3); m.coord[0][i] = uv[i%3]; }
        m.box();
    }
    Swarm& swarmAt(Reader& r) {
        const auto it = meshes.find(uint32_t(r.count(UINT32_MAX)));
        require(it != meshes.end() && it->second.swarm);
        // A copied scene shares its swarms until one of them changes.
        if (it->second.swarm.use_count() > 1) it->second.swarm = std::make_shared<Swarm>(*it->second.swarm);
        return *it->second.swarm;
    }
    void swarms(Reader& r) {
        constexpr int64_t wide = int64_t(1) << 40;
        auto value = [&](int64_t most) { const auto v = r.s(); require(v >= -most && v <= most); return int64_t(v); };
        auto named = [&] { const auto& l = laws[r.count(Limits::laws-1)]; require(l != nullptr); return l; };
        for (auto n = r.many(Limits::laws); n--;) {
            const auto at = r.count(Limits::laws-1);
            auto l = std::make_shared<Law>();
            for (auto& v : l->grow) v = value(1 << 20);
            for (auto& v : l->pull) v = value(Swarm::fast);
            const auto shades = r.count(Limits::shades);
            require(shades);
            for (size_t i = 0; i < shades; ++i) {
                const auto c = r.word(); const auto k = int64_t(r.count(1 << 20));
                require(k || i+1 == shades);
                l->life = k ? l->life+k : INT64_MAX;
                l->colors.push_back({c,l->life});
            }
            laws[at] = std::move(l);
        }
        std::vector<Swarm::Dot*> which;
        auto slots = [&](Swarm& s) {
            const auto n = r.count(s.dots.size());
            require(n <= r.left());
            which.clear();
            size_t at = 0;
            for (size_t i = 0; i < n; ++i) { at += r.count(s.dots.size())+(i ? 1 : 0); require(at < s.dots.size()); which.push_back(&s.dots[at]); }
        };
        std::vector<uint8_t> what;
        for (auto n = r.many(Limits::meshes); n--;) { // mended
            auto& s = swarmAt(r);
            slots(s);
            what.clear();
            for (auto* d : which) { require(d->live); what.push_back(uint8_t(r.count(15))); }
            for (int c = 0; c < 3; ++c) for (size_t i = 0; i < which.size(); ++i) if (what[i] & 1) { auto& at = which[i]->at[c]; at += value(wide >> 8)*256; require(std::abs(at) <= wide); }
            for (int c = 0; c < 3; ++c) for (size_t i = 0; i < which.size(); ++i) if (what[i] & 2) { auto& v = which[i]->speed[c]; v = std::clamp(v+value(4*Swarm::fast),-Swarm::fast,Swarm::fast); }
            for (size_t i = 0; i < which.size(); ++i) if (what[i] & 4) { which[i]->law = named(); which[i]->age = int64_t(r.count(1 << 30)); }
            for (size_t i = 0; i < which.size(); ++i) { if (what[i] & 8) which[i]->live = false; else s.settle(*which[i]); }
        }
        for (auto n = r.many(Limits::drawn); n--;) { // born
            auto& s = swarmAt(r);
            const auto l = named();
            const auto kind = r.count(2);
            if (kind == 2) { // a burst: places, speeds and laws picked by chance, the same on both ends
                uint32_t x = r.word();
                const auto many = r.count(s.dots.size());
                std::vector<std::shared_ptr<const Law>> pick{l};
                for (auto k = r.count(Limits::lots-1); k--;) pick.push_back(named());
                constexpr int64_t room = int64_t(1) << 31;
                std::array<int64_t,3> at, width, speed, spread;
                for (auto& q : at) q = value(Limits::reach);
                for (auto& q : width) q = int64_t(r.count(Limits::reach));
                for (auto& q : speed) q = value(Swarm::fast);
                for (auto& q : spread) q = int64_t(r.count(size_t(Swarm::fast)));
                auto lot = [&](int64_t n) { require(n <= room+1); x = x*1664525u+1013904223u; return int64_t(x >> 16)*n >> 16; };
                auto d = s.dots.begin();
                for (size_t k = 0; k < many; ++k, ++d) {
                    while (d != s.dots.end() && d->live) ++d;
                    require(d != s.dots.end());
                    d->live = true; d->age = 0; d->law = pick[size_t(lot(int64_t(pick.size())))];
                    for (int c = 0; c < 3; ++c) d->at[c] = (at[c]+lot(2*width[c]+1)-width[c])*256;
                    for (int c = 0; c < 3; ++c) d->speed[c] = std::clamp(speed[c]+lot(2*spread[c]+1)-spread[c],-Swarm::fast,Swarm::fast);
                    s.settle(*d);
                }
                continue;
            }
            const bool exact = kind;
            const auto p = r.count(24), v = r.count(24);
            std::array<int64_t,3> mid;
            for (auto& m : mid) m = value(wide);
            slots(s);
            for (auto* d : which) { d->live = true; d->law = l; d->age = int64_t(r.count(1 << 30)); }
            for (int c = 0; c < 3; ++c) for (auto* d : which) { const auto at = value(wide)+mid[c]; require(std::abs(at) <= (wide >> p)); d->at[c] = at*(int64_t(1) << p)*(exact ? 1 : 256); require(std::abs(d->at[c]) <= wide); }
            for (int c = 0; c < 3; ++c) for (auto* d : which) d->speed[c] = std::clamp(value(Swarm::fast)*(int64_t(1) << v),-Swarm::fast,Swarm::fast);
            for (auto* d : which) s.settle(*d);
        }
    }
    static double number(const Json& v, double low, double high) { require(v.kind == Json::number && v.n >= low && v.n <= high); return v.n; }
    static int whole(const Json& v, int low, int high) { const double n = number(v,low,high); require(n == std::floor(n)); return int(n); }
    static const Json& part(const Json& j, const char* name) { const auto* v = j.find(name); require(v); return *v; }
    static const std::vector<Json>& items(const Json& v, size_t least, size_t most) { require(v.kind == Json::list && v.items.size() >= least && v.items.size() <= most); return v.items; }
    static Style style(const Json& j) {
        Style o;
        for (const auto& s : items(part(j,"steps"),1,Limits::steps)) {
            const auto& q = items(s,25,25);
            Step t{};
            size_t at = 0;
            auto get = [&](int most) { return uint8_t(whole(q[at++],0,most)); };
            for (auto& c : t.color) c = get(15);
            for (auto& c : t.alpha) c = get(7);
            for (auto* m : {&t.rgb,&t.a}) *m = {get(3),get(1),get(1),get(3),get(3)};
            t.fixedColor = get(31); t.fixedAlpha = get(31);
            t.map = int8_t(whole(q[at++],-2,7));
            t.path = get(7); t.lit = get(7); t.litSwap = get(255); t.mapSwap = get(255);
            o.steps.push_back(t);
        }
        size_t n = 0;
        for (const auto& a : items(part(j,"art"),0,Limits::maps)) {
            auto& t = o.art[n++];
            if (a.kind == Json::null) continue;
            const auto& q = items(a,6,6);
            t = {true,Wrap(whole(q[0],0,2)),Wrap(whole(q[1],0,2)),whole(q[2],0,1) == 1,whole(q[3],0,1) == 1,uint8_t(whole(q[4],0,2)),float(number(q[5],-8,8))};
        }
        for (const auto& p : items(part(j,"paths"),0,Limits::paths)) { const auto& q = items(p,2,2); o.paths.push_back({uint8_t(whole(q[0],0,11)),whole(q[1],0,1) == 1}); }
        for (const auto& s : o.steps) require(s.map < 0 || (o.art[s.map].used && s.path < o.paths.size()));
        const auto& light = items(part(j,"light"),2,2);
        for (int c = 0; c < 2; ++c) if (light[c].kind != Json::null) {
            const auto& two = items(light[c],2,2);
            Channel ch{};
            for (int k = 0; k < 2; ++k) {
                const auto& q = items(two[k],6,6);
                Channel::Part p{whole(q[0],0,1) == 1,whole(q[1],0,1) == 1,whole(q[2],0,1) == 1,uint8_t(whole(q[3],0,3)),uint8_t(whole(q[4],0,3)),uint8_t(whole(q[5],0,255))};
                for (uint32_t i = 0; i < 8; ++i) if (p.lamps >> i & 1) o.lamps = std::max(o.lamps,i+1);
                (k ? ch.a : ch.rgb) = p;
            }
            o.light[c] = ch;
        }
        if (const auto& c = part(j,"cut"); c.kind != Json::null) {
            const auto& q = items(c,5,5);
            o.cut = true; o.cut0 = uint8_t(whole(q[0],0,7)); o.ref0 = uint8_t(whole(q[1],0,255)); o.cut1 = uint8_t(whole(q[2],0,7)); o.ref1 = uint8_t(whole(q[3],0,255)); o.join = uint8_t(whole(q[4],0,3));
        }
        const auto& blend = items(part(j,"blend"),3,3);
        o.src = uint8_t(whole(blend[0],0,7)); o.dst = uint8_t(whole(blend[1],0,7)); o.subtract = whole(blend[2],0,1) == 1;
        const auto& write = items(part(j,"write"),2,2);
        o.rgb = whole(write[0],0,1) == 1; o.alpha = whole(write[1],0,1) == 1;
        o.solid = whole(part(j,"alpha"),-1,255);
        const auto& depth = items(part(j,"depth"),2,2);
        o.cmp = uint8_t(whole(depth[0],0,7)); o.write = whole(depth[1],0,1) == 1;
        o.cull = uint8_t(whole(part(j,"cull"),0,3));
        if (const auto& f = part(j,"fog"); f.kind != Json::null) {
            const auto& q = items(f,8,8);
            o.fog = {uint8_t(whole(q[0],2,7)),whole(q[1],0,1) == 1,float(number(q[2],-1e30,1e30)),float(number(q[3],-1e30,1e30)),float(number(q[4],-1e30,1e30)),{float(whole(q[5],0,255)),float(whole(q[6],0,255)),float(whole(q[7],0,255))}};
        }
        if (const auto* v = j.find("sort")) o.sort = whole(*v,0,1) == 1;
        const auto& box = items(part(j,"box"),4,4);
        for (int i = 0; i < 4; ++i) o.box[i] = whole(box[i],0,i & 1 ? 480 : 640);
        return o;
    }
    template<size_t N> static void numbers(Reader& r, std::array<uint16_t,N>& to, uint8_t& count, size_t most) {
        count = uint8_t(r.count(N));
        for (int i = 0; i < count; ++i) to[i] = uint16_t(r.count(most-1));
    }
    static void change(Reader& r, Draw& d) {
        const auto m = r.count(63);
        if (m & 1) {
            const auto n = r.count(Limits::colors);
            for (size_t i = 0; i < n; ++i) { const int v = (i < d.colors ? d.color[i] : 0)+r.between(-4096,4096); require(v >= -1024 && v <= 1023); d.color[i] = int16_t(v); }
            for (size_t i = n; i < d.color.size(); ++i) d.color[i] = 0;
            d.colors = uint8_t(n);
        }
        if (m & 2) d.eye = uint32_t(r.count(UINT32_MAX));
        if (m & 4) numbers(r,d.node,d.nodes,Limits::nodes);
        if (m & 8) numbers(r,d.lamp,d.lamps,Limits::cells);
        if (m & 16) numbers(r,d.path,d.paths,Limits::cells);
        if (m & 32) { d.hide.resize(r.many(Limits::hidden)); require(!(d.hide.size() & 1)); for (auto& v : d.hide) v = uint32_t(r.count(Limits::drawn)); }
    }
    void list(Reader& r) {
        std::vector<Draw> now;
        now.reserve(draws.size());
        size_t at = 0;
        for (;;) {
            const auto op = r.u();
            if (op == 3) break;
            const auto n = op >> 2;
            const int k = op & 3;
            require(k != 3 && n <= Limits::draws);
            if (k == 2) {
                require(now.size()+n <= Limits::draws);
                for (size_t i = 0; i < n; ++i) {
                    Draw d;
                    d.style = uint32_t(r.count(UINT32_MAX)); d.mesh = uint32_t(r.count(UINT32_MAX));
                    d.maps = uint8_t(r.count(Limits::maps));
                    for (int t = 0; t < d.maps; ++t) d.tex[t] = int64_t(r.count(UINT32_MAX))-1;
                    for (int t = d.maps; t < 8; ++t) d.tex[t] = -1;
                    change(r,d);
                    now.push_back(d);
                }
                continue;
            }
            require(n <= draws.size()-at);
            if (!k) { require(now.size()+n <= Limits::draws); now.insert(now.end(),draws.begin()+at,draws.begin()+at+n); }
            at += n;
        }
        size_t i = 0;
        for (auto n = r.many(now.size()); n--; ++i) { i += r.count(now.size()); require(i < now.size()); change(r,now[i]); }
        draws = std::move(now);
    }
    void moves(Reader& r) {
        constexpr double most = 1e12;
        auto value = [&] { const auto v = double(r.s()); require(std::abs(v) <= most); return v; };
        for (auto n = r.many(Limits::nodes); n--;) {
            const auto at = r.count(Limits::nodes-1);
            const double p = std::ldexp(1.0,r.between(-100,64)), q = std::ldexp(1.0,r.between(-100,64));
            Matrix m{};
            for (int i = 0; i < 12; ++i) m[i/3*4+i%3] = float(value()*(i < 9 ? p : q));
            m[15] = 1;
            if (at >= nodes.size()) nodes.resize(at+1);
            nodes[at] = m;
        }
        std::vector<Matrix> step(r.many(Limits::moves));
        for (auto& m : step) {
            const auto k = r.count(127);
            std::array<double,12> v{};
            for (size_t i = 0, n = k & 1 ? 12 : 6; i < n; ++i) v[i] = value();
            m = mesh3d::motion(int(k >> 1),v,k & 1);
        }
        if (step.empty()) return;
        const auto which = r.bytes(nodes.size());
        for (size_t i = 0; i < which.size(); ++i) if (which[i]) {
            require(which[i] <= step.size());
            if (nodes[i]) nodes[i] = mesh3d::times(*nodes[i],step[which[i]-1]);
        }
    }
    void sweep() {
        std::vector<bool> live(nodes.size());
        for (const auto& d : draws) for (int i = 0; i < d.nodes; ++i) { require(d.node[i] < nodes.size()); live[d.node[i]] = true; }
        for (size_t i = 0; i < nodes.size(); ++i) if (!live[i]) nodes[i].reset();
    }
    // Everything a drawing call names has to be here.
    void check() const {
        size_t drawn = 0;
        for (const auto& d : draws) {
            const auto s = styles.find(d.style); const auto m = meshes.find(d.mesh);
            require(s != styles.end() && m != meshes.end() && eyes.contains(d.eye));
            require((drawn += m->second.tris.size()) <= Limits::drawn && d.nodes >= m->second.nodes);
            if (!d.hide.empty()) { size_t hidden = 0; for (auto v : d.hide) hidden += v; require(!m->second.swarm && hidden <= m->second.tris.size()/3); }
            for (int i = 0; i < d.nodes; ++i) { const auto& n = nodes[d.node[i]]; require(n.has_value()); for (float v : *n) require(std::isfinite(v)); }
            for (int i = 0; i < d.maps; ++i) require(d.tex[i] < 0 || textures.contains(uint32_t(d.tex[i])));
            require(d.lamps >= s->second.lamps && d.paths >= s->second.paths.size());
            for (int i = 0; i < d.lamps; ++i) require(d.lamp[i] < cells.size() && cells[d.lamp[i]] && cells[d.lamp[i]]->n == 16);
            for (int i = 0; i < d.paths; ++i) require(d.path[i] < cells.size() && cells[d.path[i]] && cells[d.path[i]]->n == 12);
        }
    }
};
}
#pragma pop_macro("far")
#pragma pop_macro("near")
