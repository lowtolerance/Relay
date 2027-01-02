// SPDX-License-Identifier: MIT
// Copyright (c) 2026 lowtolerance
// SCENE1: retained meshes, matrices, textures and shading steps. This half
// unpacks packets and keeps the scene. mesh_raster.hpp draws it. Every
// number here comes from the network, so each one is checked before use.
// The format comes from TAF-Retro's experiments/n64-scene. It names no console.
// Version 2 adds depth as 1/w, second corner colors, every blend, table fog,
// sorted see-through faces, hidden ranges, and edits to a mesh already here.
#pragma once
#include "rbi.hpp"
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <unordered_set>
// Windows headers make these two words vanish. They come back at the end, because those headers need them.
#pragma push_macro("near")
#pragma push_macro("far")
#undef near
#undef far

namespace relay::mesh3d {
using rbi::Bytes;
using Matrix = std::array<float,16>;
using Color = std::array<float,4>;

// What one connection may hold or ask for. The sender has to stay below
// these, and retires what it no longer draws. Going over ends the scene.
struct Limits {
    static constexpr size_t packet = 4u << 20;       // after inflating
    static constexpr size_t textures = 4096, texels = 8u << 20, side = 1024, texture = 1u << 18;
    static constexpr size_t meshes = 16384, corners = 1u << 20, vertices = 65536;
    static constexpr size_t styles = 4096, style = 4096, eyes = 4096;
    static constexpr size_t lamps = 1024, lights = 8, matrices = 15, nodes = 8192;
    static constexpr size_t draws = 8192, drawn = 300000; // corners in one picture
    static constexpr size_t moves = 255, clouds = 4, dots = 8192;
    static constexpr size_t texels2 = 16u << 20, texture2 = 1u << 20, hides = 4096; // version 2
    static constexpr int32_t reach = 1 << 26; // how far out a version 2 corner may sit
};
inline void require(bool ok) {
    if (!ok) throw std::runtime_error("Invalid scene packet");
}

enum class Wrap : uint8_t { edge, repeat, mirror };
struct Texture {
    int w{}, h{};
    Wrap x{}, y{};
    std::vector<uint32_t> px; // r in the low byte, then g, b, a
};
struct Vertex {
    int32_t x, y, z;
    int16_t s, t;
    uint8_t c[4]; // color, or a direction in the first three
    uint8_t node;
};
struct Mesh {
    std::vector<Vertex> v;
    std::vector<uint16_t> tris;
    std::vector<std::array<uint8_t,4>> second;     // version 2, or empty
    std::vector<std::array<int32_t,3>> before;     // places one edit ago
    int nodes{}; // one more than the largest matrix a corner uses
};
// Sources for the steps (a - b) * c + d. The .a forms repeat alpha.
enum Source : uint8_t { last, tex0, tex1, flat, shade, env, one, zero, noise, mixf,
                        lastA, tex0A, tex1A, flatA, shadeA, envA, sources };
struct Fog2 { std::array<float,4> table{}, vertex{}; float density{}; std::array<std::array<float,2>,128> at{}; };
struct Style {
    enum Kind : uint8_t { draw, clear, cloud } kind{};
    struct Stage { Source color[4], alpha[4]; };
    std::vector<Stage> stages;
    enum class Fog : uint8_t { none, shade, fixed } fog{};
    enum class Blend : uint8_t { solid, mix, add } blend{};
    enum class Cut : uint8_t { none, half, trace, level, noise } cut{};
    float level{};
    bool test{}, write{}, decal{}, smooth{}, flat{}, lit{};
    int cull{}, sphere{}, cloudAt{};
    std::optional<float> depth;
    uint32_t fogColor{};
    std::array<float,4> scissor{};
    std::array<float,2> scale{};
    std::optional<std::array<float,2>> fogZ;
    // Version 2.
    int src = 1, dst = 0, cmp = 7;
    bool sort{}, second{}, table{}, vertex{};
};
struct Eye { Matrix p{}; std::array<float,6> view{}; };
struct Lamps {
    struct Light { std::array<float,3> d, c; };
    std::array<float,3> ambient{};
    std::vector<Light> list;
    std::array<std::array<float,3>,2> look{{{1,0,0},{0,1,0}}};
};
struct Draw {
    uint32_t style{};
    int32_t mesh = -1, tex[2] = {-1,-1};
    uint32_t prim = 0xffffffff, env = 0xffffffff;
    float mix{};
    std::array<float,4> place[2] = {{1,1,0,0},{1,1,0,0}};
    int32_t lamp = -1, eye = -1;
    std::array<int64_t,10> box{};
    std::array<uint16_t,Limits::matrices> nodes{};
    uint8_t count{};
    std::vector<std::array<uint32_t,2>> hide; // version 2: first triangle and how many
};

// Styles arrive as short JSON. This reads just what they hold.
struct Json {
    enum Kind { null, boolean, number, text, list, object } kind{};
    bool b{};
    double n{};
    std::string s;
    std::vector<Json> items;
    std::vector<std::string> keys;
    const Json* find(std::string_view key) const {
        if (kind != object) return nullptr;
        for (size_t i = 0; i < keys.size(); ++i) if (keys[i] == key) return &items[i];
        return nullptr;
    }
    static Json parse(std::string_view in) {
        size_t at = 0;
        auto v = value(in,at,0);
        skip(in,at);
        require(at == in.size());
        return v;
    }
private:
    static void skip(std::string_view in, size_t& at) {
        while (at < in.size() && (in[at]==' ' || in[at]=='\t' || in[at]=='\n' || in[at]=='\r')) ++at;
    }
    static std::string string(std::string_view in, size_t& at) {
        require(at < in.size() && in[at++] == '"');
        std::string out;
        for (;;) {
            require(at < in.size());
            const char c = in[at++];
            if (c == '"') return out;
            require(c != '\\' && static_cast<unsigned char>(c) >= 32); // names are plain
            out += c;
        }
    }
    static Json value(std::string_view in, size_t& at, int depth) {
        require(depth < 8);
        skip(in,at);
        require(at < in.size());
        Json v;
        const char c = in[at];
        auto word = [&](std::string_view w) { require(in.substr(at,w.size()) == w); at += w.size(); };
        if (c == '"') { v.kind = text; v.s = string(in,at); }
        else if (c == 't') { word("true"); v.kind = boolean; v.b = true; }
        else if (c == 'f') { word("false"); v.kind = boolean; }
        else if (c == 'n') word("null");
        else if (c == '[' || c == '{') {
            const bool map = c == '{';
            const char close = map ? '}' : ']';
            v.kind = map ? object : list;
            ++at; skip(in,at);
            if (at < in.size() && in[at] == close) { ++at; return v; }
            for (;;) {
                if (map) {
                    skip(in,at);
                    v.keys.push_back(string(in,at));
                    skip(in,at);
                    require(at < in.size() && in[at++] == ':');
                }
                v.items.push_back(value(in,at,depth+1));
                skip(in,at);
                require(at < in.size());
                const char e = in[at++];
                if (e == close) return v;
                require(e == ',');
            }
        } else {
            // No locale, and no hex, inf or nan.
            const size_t from = at;
            while (at < in.size() && std::strchr("+-.0123456789eE",in[at]) && in[at]) ++at;
            require(at > from && at-from < 32);
            bool minus = false; size_t i = from;
            if (in[i] == '-') { minus = true; ++i; }
            double m = 0; int e = 0; bool digit = false;
            for (; i < at && in[i]>='0' && in[i]<='9'; ++i) { m = m*10+(in[i]-'0'); digit = true; }
            if (i < at && in[i] == '.') for (++i; i < at && in[i]>='0' && in[i]<='9'; ++i) { m = m*10+(in[i]-'0'); --e; digit = true; }
            require(digit);
            if (i < at && (in[i]=='e' || in[i]=='E')) {
                ++i; bool neg = false; int x = 0;
                if (i < at && (in[i]=='-' || in[i]=='+')) neg = in[i++] == '-';
                require(i < at);
                for (; i < at && in[i]>='0' && in[i]<='9'; ++i) { x = x*10+(in[i]-'0'); require(x < 400); }
                e += neg ? -x : x;
            }
            require(i == at);
            v.kind = number;
            v.n = (minus ? -m : m) * std::pow(10.0,e);
            require(std::isfinite(v.n));
        }
        return v;
    }
};

class Reader {
    Bytes b;
    size_t i = 0;
public:
    explicit Reader(Bytes in) : b(in) {}
    size_t left() const { return b.size()-i; }
    uint8_t byte() { require(i < b.size()); return b[i++]; }
    uint64_t u() {
        uint64_t v = 0;
        for (int shift = 0;; shift += 7) {
            require(shift < 49);
            const auto c = byte();
            v |= uint64_t(c & 127) << shift;
            if (!(c & 128)) return v;
        }
    }
    int64_t s() { const auto v = u(); return v & 1 ? -int64_t(v/2)-1 : int64_t(v/2); }
    size_t count(size_t most) { const auto v = u(); require(v <= most); return size_t(v); }
    // A count of things that take at least one byte each.
    size_t many(size_t most) { const auto v = count(most); require(v <= left()); return v; }
    int32_t between(int32_t low, int32_t high) { const auto v = s(); require(v >= low && v <= high); return int32_t(v); }
    float f() {
        uint32_t w = 0;
        for (int k = 0; k < 32; k += 8) w |= uint32_t(byte()) << k;
        float v; std::memcpy(&v,&w,4);
        require(std::isfinite(v));
        return v;
    }
    uint32_t word() { uint32_t w = 0; for (int k = 0; k < 4; ++k) w = w << 8 | byte(); return w; }
    Bytes bytes(size_t n) { require(n <= left()); auto r = b.subspan(i,n); i += n; return r; }
};

// Both ends carry matrices forward, so these follow the sender's JavaScript
// exactly: double arithmetic, left to right, rounded to float once.
inline Matrix times(const Matrix& a, const Matrix& b) {
    Matrix o;
    for (int r = 0; r < 16; r += 4) for (int c = 0; c < 4; ++c)
        o[r+c] = float(double(a[r])*b[c] + double(a[r+1])*b[4+c] + double(a[r+2])*b[8+c] + double(a[r+3])*b[12+c]);
    return o;
}
inline Matrix motion(int k, const std::array<double,12>& v, bool general) {
    const double t = std::ldexp(1.0,k-8);
    if (!general) {
        const double x = v[0]/32768, y = v[1]/32768, z = v[2]/32768, n = 1+x*x+y*y+z*z;
        return {float((1+x*x-y*y-z*z)/n), float(2*(x*y+z)/n), float(2*(x*z-y)/n), 0,
                float(2*(x*y-z)/n), float((1-x*x+y*y-z*z)/n), float(2*(y*z+x)/n), 0,
                float(2*(x*z+y)/n), float(2*(y*z-x)/n), float((1-x*x-y*y+z*z)/n), 0,
                float(v[3]*t), float(v[4]*t), float(v[5]*t), 1};
    }
    auto g = [&](int i) { return v[i]/16384; };
    return {float(1+g(0)), float(g(1)), float(g(2)), 0, float(g(3)), float(1+g(4)), float(g(5)), 0,
            float(g(6)), float(g(7)), float(1+g(8)), 0, float(v[9]*t), float(v[10]*t), float(v[11]*t), 1};
}

class Scene {
public:
    struct Dot { float x, y; uint32_t rgb; };
    std::unordered_map<uint32_t,Texture> textures;
    std::unordered_map<uint32_t,Mesh> meshes;
    std::unordered_map<uint32_t,Style> styles;
    std::unordered_map<uint32_t,Eye> eyes;
    std::vector<std::optional<Lamps>> lamps;
    std::vector<std::optional<Matrix>> nodes;
    std::vector<Draw> draws;
    std::array<std::vector<Dot>,Limits::clouds> clouds;
    bool gamma{};
    int version = 1;
    Fog2 fog;

    explicit Scene(int v = 1) : version(v) {}
    void next(Bytes packet) { apply(inflatePacket(packet)); }

    // One unpacked packet. A throw leaves a scene that must be thrown away.
    void apply(Bytes raw) {
        Reader r(raw);
        const auto flags = r.u();
        require(flags < (version > 1 ? 16 : 4));
        gamma = flags & 1;
        if (flags & 2) {
            forget(r,textures,[&](const Texture& t) { texels -= t.px.size(); });
            forget(r,meshes,[&](const Mesh& m) { corners -= m.tris.size(); });
            forget(r,styles,[](const Style&) {});
            forget(r,eyes,[](const Eye&) {});
        }
        for (auto n = r.many(Limits::textures); n--;) {
            auto t = picture(r,version);
            require(textures.size() < Limits::textures && (texels += t.px.size()) <= (version > 1 ? Limits::texels2 : Limits::texels));
            textures.emplace(made[0]++,std::move(t));
        }
        for (auto n = r.many(Limits::meshes); n--;) {
            auto m = mesh(r,version);
            require(meshes.size() < Limits::meshes && (corners += m.tris.size()) <= Limits::corners);
            meshes.emplace(made[1]++,std::move(m));
        }
        if (flags & 4) for (auto n = r.many(Limits::meshes); n--;) edit(r);
        if (flags & 8) {
            auto color = [&](auto& c) { for (auto& v : c) v = float(r.byte()/255.0); };
            color(fog.table); color(fog.vertex);
            fog.density = r.f();
            for (int k = 0; k < 2; ++k) for (auto& v : fog.at) v[k] = float(r.byte()/255.0);
        }
        for (auto n = r.many(Limits::styles); n--;) {
            const auto text = r.bytes(r.count(Limits::style));
            require(styles.size() < Limits::styles);
            styles.emplace(made[2]++,style(Json::parse({reinterpret_cast<const char*>(text.data()),text.size()}),version));
        }
        for (auto n = r.many(Limits::eyes); n--;) {
            Eye e;
            for (auto& v : e.p) v = r.f();
            for (auto& v : e.view) v = r.f();
            require(eyes.size() < Limits::eyes);
            eyes.emplace(made[3]++,e);
        }
        for (auto n = r.many(Limits::lamps); n--;) lamp(r);
        list(r);
        moves(r);
        cloud(r);
        require(!r.left());
        sweep();
        check();
    }
private:
    uint32_t made[4]{};
    size_t texels = 0, corners = 0;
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
            require(status == Z_OK && !z.avail_out && out.size() <= Limits::packet);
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
    static uint32_t pack(uint32_t big) { return big>>24 | (big>>8 & 0xff00) | (big<<8 & 0xff0000) | big<<24; }
public:
    // SCENE3 reads artwork the same way.
    static Texture picture(Reader& r, int version) {
        Texture t;
        t.w = int(r.count(Limits::side)); t.h = int(r.count(Limits::side));
        const auto wrap = r.count(8), kind = r.count(version > 1 ? 3 : 2);
        const size_t w = t.w, h = t.h, n = w*h;
        require(n && n <= (version > 1 ? Limits::texture2 : Limits::texture));
        t.x = Wrap(wrap%3); t.y = Wrap(wrap/3);
        if (kind < 2) {
            uint32_t pal[256]{};
            const auto colors = r.count(kind ? 255 : 15)+1;
            for (size_t i = 0; i < colors; ++i) pal[i] = pack(r.word());
            const size_t row = kind ? w : (w+1)/2;
            const auto b = r.bytes(row*h);
            t.px.resize(n);
            for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x) {
                const auto v = b[y*row+(kind ? x : x/2)];
                const unsigned at = kind ? v : x&1 ? v&15 : v>>4;
                require(at < colors);
                t.px[y*w+x] = pal[at];
            }
        } else if (kind == 3) { // up to 256 squares of four pixels
            require(!(w & 1) && !(h & 1));
            const auto squares = r.count(255)+1;
            const auto book = r.bytes(squares*16), b = r.bytes(n/4);
            t.px.resize(n);
            for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x) {
                const size_t q = b[y/2*(w/2)+x/2], k = (y&1)*2+(x&1);
                require(q < squares);
                uint32_t c = 0;
                for (size_t j = 0; j < 4; ++j) c |= uint32_t(book[(j*4+k)*squares+q]) << j*8;
                t.px[y*w+x] = c;
            }
        } else {
            const auto b = r.bytes(n*4);
            t.px.resize(n);
            auto* px = reinterpret_cast<uint8_t*>(t.px.data());
            for (size_t c = 0; c < 4; ++c) for (size_t y = 0; y < h; ++y) for (size_t x = 0; x < w; ++x) {
                const size_t i = (y*w+x)*4+c;
                const int left = x ? px[i-4] : 0, up = y ? px[i-w*4] : 0;
                px[i] = uint8_t(b[c*n+y*w+x]+(x && y ? (left+up)>>1 : left+up));
            }
        }
        return t;
    }
private:
    void edit(Reader& r) {
        const auto it = meshes.find(uint32_t(r.count(UINT32_MAX)));
        require(version > 1 && it != meshes.end());
        auto& m = it->second;
        const auto what = r.count(7);
        require(what && m.v.size() <= r.left());
        if (what & 1) {
            // Places are guessed from the last step.
            std::vector<std::array<int32_t,3>> now(m.v.size());
            for (size_t i = 0; i < now.size(); ++i) now[i] = {m.v[i].x,m.v[i].y,m.v[i].z};
            const auto& old = m.before.empty() ? now : m.before;
            int32_t Vertex::*const part[] = {&Vertex::x,&Vertex::y,&Vertex::z};
            for (int c = 0; c < 3; ++c) for (size_t i = 0; i < now.size(); ++i) {
                const int64_t at = 2*int64_t(now[i][c])-old[i][c]+r.between(-Limits::reach*4,Limits::reach*4);
                require(std::abs(at) <= Limits::reach);
                m.v[i].*part[c] = int32_t(at);
            }
            m.before = std::move(now);
        }
        if (what & 2) for (int c = 0; c < 4; ++c) for (auto& v : m.v) v.c[c] = uint8_t(v.c[c]+r.byte());
        if (what & 4) {
            m.second.resize(m.v.size());
            for (int c = 0; c < 4; ++c) for (auto& v : m.second) v[c] = uint8_t(v[c]+r.byte());
        }
    }
    static Mesh mesh(Reader& r, int version) {
        Mesh m;
        const auto n = r.count(Limits::vertices);
        require(n && n*9 <= r.left()); // five numbers and four color bytes each
        m.v.resize(n);
        int32_t Vertex::*const place[] = {&Vertex::x,&Vertex::y,&Vertex::z};
        const int32_t most = version > 1 ? Limits::reach : 32767;
        for (auto p : place) {
            int64_t at = 0;
            for (auto& v : m.v) {
                at += r.between(-2*most-1,2*most+1);
                require(at >= -int64_t(most)-1 && at <= most);
                v.*p = int32_t(at);
            }
        }
        for (auto p : {&Vertex::s,&Vertex::t}) {
            int64_t at = 0;
            for (auto& v : m.v) {
                at += r.between(-65535,65535);
                require(at >= -32768 && at <= 32767);
                v.*p = int16_t(at);
            }
        }
        for (int c = 0; c < 4; ++c) for (auto& v : m.v) v.c[c] = r.byte();
        for (auto& v : m.v) v.node = 0;
        if (r.count(1)) for (auto& v : m.v) { v.node = r.byte(); require(v.node < Limits::matrices); }
        for (const auto& v : m.v) m.nodes = std::max(m.nodes,v.node+1);
        if (version > 1 && r.count(1)) {
            m.second.resize(n);
            for (int c = 0; c < 4; ++c) for (auto& v : m.second) v[c] = r.byte();
        }
        const auto tris = r.count(Limits::drawn/3);
        require(tris*3 <= r.left());
        m.tris.resize(tris*3);
        int64_t at = 0;
        for (auto& t : m.tris) {
            at += r.between(-65535,65535);
            require(at >= 0 && size_t(at) < n);
            t = uint16_t(at);
        }
        return m;
    }
    static double number(const Json* v, double low, double high) {
        require(v && v->kind == Json::number && v->n >= low && v->n <= high);
        return v->n;
    }
    static bool truth(const Json* v) { require(v && v->kind == Json::boolean); return v->b; }
    template<size_t N> static std::array<float,N> numbers(const Json* v, double most) {
        require(v && v->kind == Json::list && v->items.size() == N);
        std::array<float,N> out;
        for (size_t i = 0; i < N; ++i) out[i] = float(number(&v->items[i],-most,most));
        return out;
    }
    template<class T> static T name(const Json* v, std::initializer_list<std::pair<const char*,T>> known) {
        require(v && (v->kind == Json::text || v->kind == Json::null));
        for (const auto& [k,t] : known) if (v->kind == Json::null ? !*k : v->s == k) return t;
        require(false);
        return {};
    }
    static Style style(const Json& j, int version) {
        Style o;
        require(j.kind == Json::object);
        if (j.find("clear")) { o.kind = Style::clear; return o; }
        o.scissor = numbers<4>(j.find("scissor"),8192);
        if (auto* c = j.find("cloud")) {
            o.kind = Style::cloud;
            o.cloudAt = int(number(c,1,double(Limits::clouds)))-1;
            return o;
        }
        const auto* s = j.find("s");
        require(s && s->kind == Json::object);
        const auto* stages = s->find("stages");
        require(stages && stages->kind == Json::list && !stages->items.empty() && stages->items.size() <= 2);
        for (const auto& step : stages->items) {
            require(step.kind == Json::list && step.items.size() == 8);
            Style::Stage q;
            for (int i = 0; i < 4; ++i) {
                q.color[i] = name<Source>(&step.items[i],{{"last",last},{"tex0",tex0},{"tex1",tex1},{"flat",flat},{"shade",shade},
                    {"env",env},{"one",one},{"zero",zero},{"noise",noise},{"lod",zero},{"mixf",mixf},{"last.a",lastA},{"tex0.a",tex0A},
                    {"tex1.a",tex1A},{"flat.a",flatA},{"shade.a",shadeA},{"env.a",envA}});
                q.alpha[i] = name<Source>(&step.items[4+i],{{"last",last},{"tex0",tex0},{"tex1",tex1},{"flat",flat},{"shade",shade},
                    {"env",env},{"one",one},{"zero",zero},{"lod",zero},{"mixf",mixf}});
            }
            o.stages.push_back(q);
        }
        if (version > 1) {
            enum class Fogs { none, table, vertex };
            const auto fog = name<Fogs>(s->find("fog"),{{"",Fogs::none},{"table",Fogs::table},{"vertex",Fogs::vertex}});
            o.table = fog == Fogs::table; o.vertex = fog == Fogs::vertex;
            o.cut = name<Style::Cut>(s->find("cut"),{{"",Style::Cut::none},{"level",Style::Cut::level}});
            o.level = float(number(s->find("level"),0,255))/255;
            o.src = int(number(s->find("src"),0,7)); o.dst = int(number(s->find("dst"),0,7)); o.cmp = int(number(s->find("cmp"),0,7));
            o.write = truth(s->find("write")); o.smooth = truth(s->find("smooth")); o.flat = truth(s->find("flat"));
            o.sort = truth(s->find("sort")); o.second = truth(s->find("second"));
            o.cull = int(number(s->find("cull"),0,3));
            if (auto* v = j.find("scale")) o.scale = numbers<2>(v,65536);
            return o;
        }
        o.fog = name<Style::Fog>(s->find("fog"),{{"",Style::Fog::none},{"shade",Style::Fog::shade},{"fixed",Style::Fog::fixed}});
        o.blend = name<Style::Blend>(s->find("how"),{{"solid",Style::Blend::solid},{"mix",Style::Blend::mix},{"add",Style::Blend::add}});
        o.cut = name<Style::Cut>(s->find("cut"),{{"",Style::Cut::none},{"half",Style::Cut::half},{"trace",Style::Cut::trace},
                                                {"level",Style::Cut::level},{"noise",Style::Cut::noise}});
        o.level = float(number(s->find("level"),0,255))/255;
        o.test = truth(s->find("test")); o.write = truth(s->find("write"));
        o.smooth = truth(s->find("smooth")); o.flat = truth(s->find("flat")); o.lit = truth(s->find("lit"));
        o.decal = number(s->find("zmode"),0,3) == 3;
        o.cull = int(number(s->find("cull"),0,3));
        o.sphere = int(number(s->find("sphere"),0,2));
        if (auto* z = s->find("flatz"); z && z->kind != Json::null) o.depth = float(number(z,-4,4));
        o.fogColor = uint32_t(number(j.find("fog"),0,4294967295.0));
        if (auto* v = j.find("scale")) o.scale = numbers<2>(v,65536);
        if (auto* v = j.find("fogz"); v && v->kind != Json::null) o.fogZ = numbers<2>(v,1e6);
        return o;
    }
    void lamp(Reader& r) {
        const auto at = r.count(Limits::lamps-1);
        Lamps l;
        auto color = [&](auto& c) { for (auto& v : c) v = float(r.count(65535)/255.0); };
        color(l.ambient);
        l.list.resize(r.count(Limits::lights));
        for (auto& q : l.list) {
            for (auto& v : q.d) v = float(r.between(-1<<20,1<<20));
            color(q.c);
        }
        if (r.count(1)) for (auto& d : l.look) for (auto& v : d) v = r.f();
        if (at >= lamps.size()) lamps.resize(at+1);
        lamps[at] = std::move(l);
    }
    void change(Reader& r, Draw& d) const {
        const auto m = r.count(version > 1 ? 1023 : 511);
        if (m & 1) d.prim = r.word();
        if (m & 2) d.env = r.word();
        if (m & 4) d.mix = float(r.count(65536)/256.0);
        for (int k = 0; k < 2; ++k) if (m & (8 << k)) for (auto& v : d.place[k]) v = float(r.between(-1<<30,1<<30)/128.0);
        if (m & 32) d.lamp = int32_t(r.count(Limits::lamps-1));
        if (m & 64) d.eye = int32_t(r.count(INT32_MAX));
        if (m & 128) for (auto& v : d.box) { v += r.s(); require(std::abs(v) <= 1<<30); }
        if (m & 256) {
            d.count = uint8_t(r.count(Limits::matrices));
            for (int i = 0; i < d.count; ++i) d.nodes[i] = uint16_t(r.count(Limits::nodes-1));
        }
        if (m & 512) {
            d.hide.assign(r.many(Limits::hides),{});
            uint64_t at = 0;
            for (auto& h : d.hide) {
                at += r.count(Limits::drawn); h[0] = uint32_t(at);
                h[1] = uint32_t(r.count(Limits::drawn)); at += h[1];
                require(at <= Limits::drawn);
            }
        }
    }
    void list(Reader& r) {
        // The drawing list, as changes to the last one.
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
                    d.style = uint32_t(r.count(UINT32_MAX));
                    d.mesh = r.between(-1,INT32_MAX);
                    for (auto& t : d.tex) t = r.between(-1,INT32_MAX);
                    change(r,d);
                    now.push_back(d);
                }
                continue;
            }
            require(n <= draws.size()-at);
            if (!k) {
                require(now.size()+n <= Limits::draws);
                now.insert(now.end(),draws.begin()+at,draws.begin()+at+n);
            }
            at += n;
        }
        size_t i = 0;
        for (auto n = r.many(now.size()); n--; ++i) {
            i += r.count(now.size());
            require(i < now.size());
            change(r,now[i]);
        }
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
            m = motion(int(k >> 1),v,k & 1);
        }
        if (step.empty()) return;
        const auto which = r.bytes(nodes.size());
        for (size_t i = 0; i < which.size(); ++i) if (which[i]) {
            require(which[i] <= step.size());
            if (nodes[i]) nodes[i] = times(*nodes[i],step[which[i]-1]);
        }
    }
    void cloud(Reader& r) {
        const auto n = r.count(Limits::clouds);
        if (!n) return;
        auto& c = clouds[n-1];
        double v[4];
        for (auto& x : v) x = r.between(-1<<30,1<<30);
        const double p = v[0]/65536, q = v[1]/65536, dx = v[2]/64, dy = v[3]/64;
        for (auto& d : c) {
            const double x = double(d.x)-160, y = double(d.y)-120;
            d.x = float(160+x+x*p-y*q+dx);
            d.y = float(120+y+x*q+y*p+dy);
        }
        std::vector<Dot> keep;
        size_t at = 0;
        for (auto k = r.many(Limits::dots*2); k--;) {
            const auto hold = r.count(Limits::dots);
            require(hold <= c.size()-at && keep.size()+hold <= Limits::dots);
            keep.insert(keep.end(),c.begin()+at,c.begin()+at+hold);
            at += hold;
            const auto cut = r.count(Limits::dots);
            require(cut <= c.size()-at);
            at += cut;
            const auto add = r.many(Limits::dots);
            require(keep.size()+add <= Limits::dots);
            for (size_t i = 0; i < add; ++i) {
                Dot d;
                d.x = float(r.count(65536)/4.0); d.y = float(r.count(65536)/4.0);
                d.rgb = uint32_t(r.count(0xffffff));
                keep.push_back(d);
            }
        }
        c = std::move(keep);
    }
    // Number nodes no draw uses are free again.
    void sweep() {
        std::vector<char> live(nodes.size());
        for (const auto& d : draws) for (int i = 0; i < d.count; ++i) {
            require(d.nodes[i] < nodes.size());
            live[d.nodes[i]] = 1;
        }
        for (size_t i = 0; i < nodes.size(); ++i) if (!live[i]) nodes[i].reset();
    }
    // Everything the renderer follows has to exist, so it never checks.
    void check() const {
        size_t total = 0;
        for (const auto& d : draws) {
            const auto s = styles.find(d.style);
            require(s != styles.end());
            if (s->second.kind != Style::draw) continue;
            for (auto t : d.tex) require(t < 0 || textures.contains(uint32_t(t)));
            if (d.mesh < 0) continue;
            const auto m = meshes.find(uint32_t(d.mesh));
            require(m != meshes.end() && d.eye >= 0 && eyes.contains(uint32_t(d.eye)) && m->second.nodes <= d.count);
            require(d.lamp < 0 || (size_t(d.lamp) < lamps.size() && lamps[d.lamp]));
            for (int i = 0; i < d.count; ++i) {
                require(nodes[d.nodes[i]].has_value());
                for (float v : *nodes[d.nodes[i]]) require(std::isfinite(v));
            }
            require((total += m->second.tris.size()) <= Limits::drawn);
        }
    }
};
}
#pragma pop_macro("far")
#pragma pop_macro("near")
