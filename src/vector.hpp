// SPDX-License-Identifier: MIT
// Copyright (c) 2027 lowtolerance
// VECTOR1: pictures as shapes, paints and words. This half unpacks packets and keeps what they describe.
// vector_raster.hpp draws it. Every number comes from the network, so each one is checked before use.
// rbi/VECTOR1.md describes the format. It names no source of drawings.
#pragma once
#include "mesh_scene.hpp"
#include <atomic>
#include <memory>
#include <string>
#include <unordered_map>

namespace relay::vector1 {
using mesh3d::Bytes; using mesh3d::Reader; using mesh3d::require;
struct Limits {
    static constexpr size_t packet = 4u << 20, unpacked = 48u << 20, past = 32768;
    static constexpr int side = 4096;
    static constexpr size_t pixels = 16u << 20;   // surfaces and pictures together
    static constexpr size_t calls = 60000, numbers = 1u << 20, held = 20000, surfaces = 256, stops = 1024;
    static constexpr size_t kept = 4u << 20;      // numbers in all shapes and bytes in all strings, together
    static constexpr size_t masks = 64u << 20;    // pixels in all clips
};
enum Kind : uint8_t { rect, clear, fill, stroke, clip, image, copy, text, put, size, kinds };
enum Mode : uint8_t { over, destOver, srcIn, destIn, srcOut, destOut, srcAtop, destAtop, xorMode, copyMode, lighter,
    multiply, screen, overlay, darken, lighten, difference, exclusion, dodge, burn, hardLight, softLight, modes };
enum Column { cKind, cSurface, cRef, cPaint, cStyle, cClip, cM, cX = 10, cY, cPx, cPy, cColor, cAlpha = 17, cN, columns = 24 };
using Row = std::array<int32_t,columns>;
struct Matrix { double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0; };
inline Matrix times(const Matrix& m, const Matrix& n) {
    return {m.a*n.a+m.c*n.b, m.b*n.a+m.d*n.b, m.a*n.c+m.c*n.d, m.b*n.c+m.d*n.d, m.a*n.e+m.c*n.f+m.e, m.b*n.e+m.d*n.f+m.f};
}
inline bool invert(const Matrix& m, Matrix& o) {
    const double d = m.a*m.d-m.b*m.c;
    if (!d) return false;
    o = {m.d/d,-m.b/d,-m.c/d,m.a/d,(m.c*m.f-m.d*m.e)/d,(m.b*m.e-m.a*m.f)/d};
    return true;
}
struct Command { char op; std::array<double,8> v; };
struct Shape {
    std::string ops; // as places in the table of commands
    uint32_t unit{};
    std::vector<int32_t> nums;
    std::vector<Command> path;
    uint64_t serial{};
};
struct Style {
    uint8_t mode{}, cap{}, join{}, align{}, base{};
    bool even{}, smooth{};
    double width{}, miter{}, dashAt{};
    std::vector<double> dash;
};
// Pixels are red first in memory, as in the reference.
struct Picture {
    int w{}, h{};
    std::vector<uint32_t> px;
    std::vector<uint32_t> table;
    std::vector<uint16_t> index;
};
struct Word { std::string text; double x, y, size; uint8_t side; std::array<uint8_t,3> color; }; // side: 0 left, 1 right, 2 center
struct Surface : Picture {
    std::vector<Word> words;
    Surface(int W, int H) { w = W; h = H; px.resize(size_t(W)*H); }
};
struct Paint {
    enum Kind : uint8_t { linear, radial, conic, pattern } kind{};
    std::array<double,6> v{};
    std::vector<std::pair<double,std::array<float,4>>> stops;
    std::vector<std::array<float,4>> ramp;
    bool surface{}, inner{};
    uint32_t id{};
    uint8_t repeat{};
    Matrix m;
};
struct Clip {
    std::shared_ptr<const Clip> parent;
    std::shared_ptr<const Shape> shape;
    bool even{};
    Matrix m;
    uint64_t serial{};
    mutable int w{}, h{};
    mutable std::vector<float> mask; // made when first needed
    inline static std::atomic<size_t> total{}; // in all masks there are
    ~Clip() { total -= mask.size(); }
};
// A call with its parts looked up. It stays good while packets that follow change those parts.
struct Call {
    Kind kind{};
    bool covers{}; // hides all that was on the surface
    uint32_t surface{}, source{};
    Matrix m, paintM;
    std::array<double,6> n{};
    std::array<float,3> color{};
    float alpha{};
    std::shared_ptr<const Style> style;
    std::shared_ptr<const Shape> shape;
    std::shared_ptr<const Paint> paint;
    std::shared_ptr<const Picture> picture; // drawn, or what the paint repeats
    std::shared_ptr<const std::string> words;
    std::shared_ptr<const Clip> clip;
};

class Scene {
    static constexpr const char* letters = "mlzqcartM";
    static constexpr const char* kindsOf[] = {"xy","xy","","xyxy","xyxyxy","xyuuwwwi","xyuu","xyxyu","wwwwuu"};
    std::unordered_map<uint32_t,std::shared_ptr<const std::string>> strings;
    std::unordered_map<uint32_t,std::shared_ptr<const Style>> styles;
    std::unordered_map<uint32_t,std::shared_ptr<Picture>> pictures;
    std::unordered_map<uint32_t,std::shared_ptr<const Paint>> paints;
    std::unordered_map<uint32_t,std::shared_ptr<const Shape>> shapes;
    std::unordered_map<std::string,std::shared_ptr<const Clip>> clips;
    std::vector<Row> speed;
    std::vector<uint8_t> past;
    uint64_t serial = 0;
    size_t kept = 0;

    std::vector<uint8_t> unpack(Bytes in) {
        require(in.size() >= 2 && in.size() <= Limits::packet && in[0] <= 1);
        const auto body = in.subspan(1);
        std::vector<uint8_t> out;
        if (!in[0]) out.assign(body.begin(),body.end());
        else {
            z_stream z{};
            z.next_in = const_cast<Bytef*>(body.data());
            z.avail_in = uInt(body.size());
            if (inflateInit2(&z,-MAX_WBITS) != Z_OK) throw std::bad_alloc();
            struct Close { z_stream* z; ~Close() { inflateEnd(z); } } close{&z};
            if (!past.empty()) require(inflateSetDictionary(&z,past.data(),uInt(past.size())) == Z_OK);
            out.resize(std::min(Limits::unpacked+1,body.size()*4+1024));
            for (;;) {
                z.next_out = out.data()+z.total_out;
                z.avail_out = uInt(out.size()-z.total_out);
                const int status = inflate(&z,Z_NO_FLUSH);
                if (status == Z_STREAM_END) break;
                require((status == Z_OK || status == Z_BUF_ERROR) && !z.avail_out && out.size() <= Limits::unpacked);
                out.resize(std::min(Limits::unpacked+1,out.size()*2));
            }
            require(!z.avail_in && z.total_out <= Limits::unpacked);
            out.resize(z.total_out);
        }
        past.insert(past.end(),out.size() > Limits::past ? out.end()-Limits::past : out.begin(),out.end());
        if (past.size() > Limits::past) past.erase(past.begin(),past.end()-Limits::past);
        return out;
    }
    static int32_t wrap(int64_t v) { return int32_t(uint32_t(uint64_t(v))); }
    static uint32_t number(Reader& r) { const auto v = r.u(); require(v <= INT32_MAX); return uint32_t(v); }
    static int edge(int64_t v) { require(v >= 1 && v <= Limits::side); return int(v); }
    void room() const {
        size_t n = 0;
        for (auto& [_,s] : surfaces) n += s->px.size();
        for (auto& [_,p] : pictures) n += size_t(p->w)*p->h;
        require(n <= Limits::pixels);
    }
    template<class Map, class Make> static void each(Reader& r, Map& map, Make make) {
        for (auto n = r.many(Limits::held*4); n--;) {
            const auto id = number(r);
            auto it = map.find(id);
            auto made = make(it == map.end() ? nullptr : it->second);
            if (it == map.end()) { map.emplace(id,std::move(made)); require(map.size() <= Limits::held); }
            else it->second = std::move(made);
        }
    }

    static std::vector<uint32_t> colors(Reader& r, size_t n, const std::vector<uint32_t>* from, std::vector<uint32_t> out = {}) {
        const auto first = out.size();
        const auto b = r.bytes(n*4);
        out.resize(first+n);
        for (int c = 0; c < 4; ++c) {
            uint8_t last = 0;
            for (size_t i = 0; i < n; ++i) {
                last = uint8_t(b[size_t(c)*n+i]+(from ? (*from)[i]>>(c*8) : last));
                out[first+i] |= uint32_t(last) << (c*8);
            }
        }
        return out;
    }
    static void flat(Picture& p) {
        p.px.resize(p.index.size());
        for (size_t i = 0; i < p.px.size(); ++i) { require(p.index[i] < p.table.size()); p.px[i] = p.table[p.index[i]]; }
    }
    static std::shared_ptr<Picture> picture(Reader& r, const std::shared_ptr<Picture>& old) {
        const auto way = r.count(4);
        auto p = std::make_shared<Picture>();
        if (way < 2) {
            p->w = edge(int64_t(r.count(Limits::side))); p->h = edge(int64_t(r.count(Limits::side)));
            const size_t size = size_t(p->w)*p->h;
            require(size <= Limits::pixels);
            if (way == 1) {
                const auto b = r.bytes(size*4);
                p->px.resize(size);
                auto* d = reinterpret_cast<uint8_t*>(p->px.data());
                const int w = p->w*4;
                size_t at = 0;
                for (int c = 0; c < 4; ++c) for (int y = 0; y < p->h; ++y) for (int x = 0; x < p->w; ++x) {
                    auto* q = d+size_t(y)*w+x*4+c;
                    const int a = x ? q[-4] : 0, up = y ? q[-w] : 0;
                    int guess = a+up;
                    if (x && y) { const int k = q[-w-4], t = a+up-k, pa = std::abs(t-a), pb = std::abs(t-up), pc = std::abs(t-k); guess = pa <= pb && pa <= pc ? a : pb <= pc ? up : k; }
                    *q = uint8_t(b[at++]+guess);
                }
                return p;
            }
            p->table = colors(r,r.count(65536),nullptr);
            const bool wide = p->table.size() > 256;
            const auto b = r.bytes(size*(wide ? 2 : 1));
            p->index.resize(size);
            for (size_t i = 0; i < size; ++i) p->index[i] = uint16_t(b[i] | (wide ? b[size+i] << 8 : 0));
            flat(*p);
            return p;
        }
        require(old != nullptr);
        p->w = old->w; p->h = old->h;
        if (way == 4) {
            const size_t size = old->px.size();
            const auto b = r.bytes(size*4);
            p->px = old->px;
            auto* d = reinterpret_cast<uint8_t*>(p->px.data());
            size_t at = 0;
            for (size_t c = 0; c < 4; ++c) for (size_t i = c; i < size*4; i += 4) d[i] = uint8_t(d[i]+b[at++]);
            return p;
        }
        require(!old->index.empty());
        p->index = old->index;
        if (way == 2) p->table = colors(r,old->table.size(),&old->table);
        else {
            p->table = colors(r,r.count(65536),nullptr,old->table);
            require(p->table.size() <= 65536);
            patch(r,*p);
        }
        flat(*p);
        return p;
    }
    // RBI's painted surfaces, for a single one: movements, boxes, then loose pixels.
    static void patch(Reader& r, Picture& p) {
        require(r.u() == 0);
        const int64_t w = p.w, h = p.h;
        auto table = [&](size_t n) {
            std::vector<std::array<int64_t,7>> list(r.many(size_t(w*h)));
            for (size_t f = 0; f < n; ++f) for (size_t i = 0; i < list.size(); ++i) {
                list[i][f] = r.s()+(n == 7 && f > 4 ? list[i][f-4] : i ? list[i-1][f] : 0);
                require(std::abs(list[i][f]) <= INT32_MAX);
            }
            return list;
        };
        auto inside = [&](int64_t x, int64_t y, int64_t W, int64_t H) { return x >= 0 && y >= 0 && W > 0 && H > 0 && x+W <= w && y+H <= h; };
        const auto copies = table(7), boxes = table(5);
        uint64_t work = 0;
        if (!copies.empty()) {
            const auto from = p.index;
            for (auto& c : copies) {
                require(c[0] == 0 && inside(c[1],c[2],c[3],c[4]) && inside(c[5],c[6],c[3],c[4]));
                require((work += uint64_t(c[3]*c[4])) <= Limits::pixels*4);
                for (int64_t j = 0; j < c[4]; ++j) std::copy_n(from.begin()+(c[6]+j)*w+c[5],c[3],p.index.begin()+(c[2]+j)*w+c[1]);
            }
        }
        for (auto& b : boxes) {
            require(inside(b[0],b[1],b[2],b[3]) && b[4] >= 0 && b[4] < 65536 && (work += uint64_t(b[2]*b[3])) <= Limits::pixels*4);
            for (int64_t j = 0; j < b[3]; ++j) std::fill_n(p.index.begin()+(b[1]+j)*w+b[0],b[2],uint16_t(b[4]));
        }
        std::vector<std::pair<size_t,size_t>> spans(r.many(size_t(w*h)));
        for (auto& s : spans) s.first = r.count(p.index.size());
        size_t end = 0, total = 0;
        for (auto& s : spans) { s.second = r.count(p.index.size()); s.first += end; end = s.first+s.second; total += s.second; require(end <= p.index.size()); }
        const bool wide = r.byte();
        const auto b = r.bytes(total*(wide ? 2 : 1));
        size_t at = 0;
        for (auto& [first,n] : spans) for (size_t i = 0; i < n; ++i, ++at) p.index[first+i] = uint16_t(b[at] | (wide ? b[total+at] << 8 : 0));
    }
    static std::shared_ptr<const Paint> paint(Reader& r) {
        auto p = std::make_shared<Paint>();
        p->kind = Paint::Kind(r.count(3));
        if (p->kind == Paint::pattern) {
            p->surface = r.count(1); p->id = number(r); p->repeat = uint8_t(r.count(3));
            if ((p->inner = r.count(1))) {
                double v[6];
                for (int i = 0; i < 6; ++i) v[i] = double(wrap(r.s()))/(i < 4 ? 16384 : 64);
                p->m = {v[0],v[1],v[2],v[3],v[4],v[5]};
            }
            return p;
        }
        const double unit = std::ldexp(1.0,int(r.count(14)));
        const int n = p->kind == Paint::linear ? 2 : p->kind == Paint::radial ? 4 : 1;
        for (int i = 0; i < n; ++i) p->v[2+i] = double(wrap(r.s()))/(p->kind == Paint::conic ? 16384 : unit);
        p->stops.resize(r.many(Limits::stops));
        double last = 0;
        for (auto& s : p->stops) { s.first = double(r.count(65535))/65535; require(s.first >= last); last = s.first; }
        for (int c = 0; c < 4; ++c) for (auto& s : p->stops) s.second[c] = float(r.byte())/(c == 3 ? 255.f : 1.f);
        if (!p->stops.empty()) {
            p->ramp.resize(1025);
            size_t k = 0;
            for (int i = 0; i <= 1024; ++i) {
                const double t = i/1024.0;
                while (k < p->stops.size() && p->stops[k].first <= t) ++k;
                const auto& a = p->stops[k ? k-1 : 0]; const auto& b = p->stops[std::min(k,p->stops.size()-1)];
                const double f = b.first > a.first ? std::clamp((t-a.first)/(b.first-a.first),0.0,1.0) : 0;
                for (int c = 0; c < 4; ++c) p->ramp[i][c] = float(a.second[c]+(b.second[c]-a.second[c])*f);
            }
        }
        return p;
    }
    std::shared_ptr<const Shape> shape(Reader& r, const std::shared_ptr<const Shape>& old, size_t& total) {
        auto s = std::make_shared<Shape>();
        const bool edit = r.count(1);
        if (edit) { require(old != nullptr); s->ops = old->ops; s->unit = old->unit; }
        else {
            s->unit = uint32_t(r.count(14));
            const auto b = r.bytes(r.many(Limits::numbers));
            for (auto c : b) require(c < 9);
            s->ops.assign(b.begin(),b.end());
        }
        // All x come first, then all y, then the rest.
        std::array<std::vector<uint32_t>,3> order;
        uint32_t n = 0;
        for (char op : s->ops) for (const char* k = kindsOf[int(op)]; *k; ++k) order[*k == 'x' ? 0 : *k == 'y' ? 1 : 2].push_back(n++);
        require((total += n+s->ops.size()) <= Limits::numbers*2 && n <= r.left());
        s->nums.resize(n);
        for (auto& list : order) for (auto i : list) s->nums[i] = wrap(r.s()+(edit ? old->nums[i] : 0));
        kept += n+s->ops.size(); if (old) kept -= old->nums.size()+old->ops.size();
        require(kept <= Limits::kept);
        const double k = std::ldexp(1.0,int(s->unit));
        int64_t x = 0, y = 0;
        size_t i = 0;
        s->path.reserve(s->ops.size());
        for (char op : s->ops) {
            Command c{letters[int(op)],{}};
            int j = 0;
            for (const char* t = kindsOf[int(op)]; *t; ++t) {
                const int64_t v = s->nums[i++];
                c.v[j++] = *t == 'x' ? double(x += v)/k : *t == 'y' ? double(y += v)/k : *t == 'u' ? double(v)/k : *t == 'w' ? double(v)/16384 : double(v);
            }
            s->path.push_back(c);
        }
        s->serial = ++serial;
        return s;
    }
    void list(Reader& r) {
        const auto count = r.count(Limits::calls);
        std::vector<Row> next, swift;
        std::vector<std::pair<uint32_t,uint32_t>> pairs;
        std::vector<uint32_t> fresh;
        next.reserve(count); swift.reserve(count);
        for (size_t i = 0; next.size() < count;) {
            const auto same = r.count(Limits::calls), skip = r.count(Limits::calls), add = r.count(Limits::calls);
            require(same+skip+add && i+same+skip <= rows.size() && next.size()+same+add <= count);
            for (size_t k = 0; k < same; ++k, ++i) { pairs.emplace_back(uint32_t(next.size()),uint32_t(i)); next.push_back(rows[i]); swift.push_back({}); }
            i += skip;
            for (size_t k = 0; k < add; ++k) { fresh.push_back(uint32_t(next.size())); next.push_back({}); swift.push_back({}); }
        }
        if (!pairs.empty()) {
            const auto mask = r.count((1u<<columns)-1), steady = r.count((1u<<columns)-1);
            for (int c = 0; c < columns; ++c) {
                const bool sent = mask>>c & 1, on = steady>>c & 1;
                for (auto [n,i] : pairs) {
                    const auto move = wrap((sent ? int64_t(wrap(r.s())) : 0)+(on ? speed[i][c] : 0));
                    next[n][c] = wrap(int64_t(next[n][c])+move);
                    swift[n][c] = move;
                }
            }
        }
        if (!fresh.empty()) for (int c = 0; c < columns; ++c) {
            int32_t last = 0;
            for (auto n : fresh) next[n][c] = last = wrap(int64_t(last)+wrap(r.s()));
        }
        rows = std::move(next); speed = std::move(swift);
    }
    template<class Map> static typename Map::mapped_type get(const Map& map, int32_t id) {
        const auto it = map.find(uint32_t(id));
        require(id > 0 && it != map.end());
        return it->second;
    }
    struct Extent { int w, h; };
    static bool reaches(const Extent& s, const Matrix& m, double w, double h) {
        if (m.b || m.c) return false;
        const double X = m.e+m.a*w, Y = m.f+m.d*h;
        return std::min(m.e,X) <= 0 && std::min(m.f,Y) <= 0 && std::max(m.e,X) >= s.w && std::max(m.f,Y) >= s.h;
    }
    void resolve(std::vector<Call>& out) {
        std::vector<std::shared_ptr<const Clip>> here{nullptr};
        std::unordered_map<std::string,std::shared_ptr<const Clip>> after;
        for (const auto& row : rows) {
            require(row[cKind] >= 0 && row[cKind] < kinds && row[cSurface] >= 0);
            Call c;
            c.kind = Kind(row[cKind]); c.surface = uint32_t(row[cSurface]);
            if (c.kind == size) {
                const int w = edge(row[cN]), h = edge(row[cN+1]);
                sizes[c.surface] = {w,h};
                require(sizes.size() <= Limits::surfaces);
                size_t n = 0;
                for (auto& [_,s] : sizes) n += size_t(s.first)*s.second;
                require(n <= Limits::pixels);
                c.n = {double(w),double(h)}; c.covers = true;
                out.push_back(std::move(c));
                continue;
            }
            const auto at = sizes.find(c.surface);
            require(at != sizes.end());
            auto& m = c.m;
            m = {row[cM]/16384.0,row[cM+1]/16384.0,row[cM+2]/16384.0,row[cM+3]/16384.0,row[cX]/64.0,row[cY]/64.0};
            require(row[cClip] >= 0 && size_t(row[cClip]) < here.size());
            c.clip = here[size_t(row[cClip])];
            if (row[cStyle]) c.style = get(styles,row[cStyle]);
            if (c.kind == clip) {
                const auto s = get(shapes,row[cRef]);
                const bool even = c.style && c.style->even;
                std::string key = std::to_string(c.clip ? c.clip->serial : 0)+"|"+std::to_string(s->serial)+(even ? "e" : "n");
                key.append(reinterpret_cast<const char*>(&row[cM]),24);
                auto& kept = after[key];
                if (const auto it = clips.find(key); !kept && it != clips.end()) kept = it->second;
                if (!kept) { auto q = std::make_shared<Clip>(); q->parent = c.clip; q->shape = s; q->even = even; q->m = m; q->serial = ++serial; kept = q; }
                here.push_back(kept);
                continue;
            }
            for (int i = 0; i < 3; ++i) c.color[i] = float(row[cColor+i] & 255);
            c.alpha = float(std::clamp(row[cAlpha],0,4096))/4096;
            for (int i = 0; i < 6; ++i) c.n[i] = c.kind == put ? row[cN+i] : row[cN+i]/1024.0;
            if (row[cPaint]) {
                c.paint = get(paints,row[cPaint]);
                c.paintM = {m.a,m.b,m.c,m.d,(double(row[cX])+row[cPx])/64,(double(row[cY])+row[cPy])/64};
                if (c.paint->kind == Paint::pattern) {
                    if (c.paint->surface) { c.source = c.paint->id; require(sizes.count(c.source)); } else c.picture = get(pictures,int32_t(c.paint->id));
                }
            }
            if (c.kind == fill || c.kind == stroke) c.shape = get(shapes,row[cRef]);
            else if (c.kind == text) c.words = get(strings,row[cRef]);
            else if (c.kind == image || c.kind == put) { require(!c.paint); c.picture = get(pictures,row[cRef]); }
            else if (c.kind == copy) { require(!c.paint && row[cRef] >= 0); c.source = uint32_t(row[cRef]); require(sizes.count(c.source)); }
            require(c.style || c.kind == put || c.kind == clear);
            const Extent shape{at->second.first,at->second.second};
            c.covers = !c.clip && ((c.kind == clear && reaches(shape,m,c.n[0],c.n[1])) ||
                (c.kind == rect && !c.paint && c.alpha >= .999f && c.style->mode == over && reaches(shape,m,c.n[0],c.n[1])) ||
                (c.kind == put && !row[cX] && !row[cY] && c.n[0] <= 0 && c.n[1] <= 0 && c.n[2] >= shape.w && c.n[3] >= shape.h && c.picture->w >= shape.w && c.picture->h >= shape.h));
            out.push_back(std::move(c));
        }
        clips = std::move(after);
    }
public:
    std::vector<Row> rows;
    std::unordered_map<uint32_t,std::pair<int,int>> sizes; // as they are after all packets so far
    std::unordered_map<uint32_t,std::shared_ptr<Surface>> surfaces; // as drawn so far
    std::vector<uint32_t> shown;
    std::vector<Call> waiting; // not drawn yet
    size_t heavy = 0; // pixels that arrived since something was drawn, which waiting calls may hold

    // Takes one packet. A throw leaves a scene that must be thrown away.
    void next(Bytes packet) {
        const auto raw = unpack(packet);
        Reader r(raw);
        for (auto n = r.many(Limits::held*6); n--;) {
            const auto pool = r.count(5); const auto id = number(r);
            switch (pool) {
                case 0: if (const auto it = strings.find(id); it != strings.end()) { kept -= it->second->size(); strings.erase(it); } break;
                case 1: styles.erase(id); break;
                case 2: pictures.erase(id); break;
                case 3: paints.erase(id); break;
                case 4: if (const auto it = shapes.find(id); it != shapes.end()) { kept -= it->second->nums.size()+it->second->ops.size(); shapes.erase(it); } break;
                default: gone.push_back(id); sizes.erase(id); require(gone.size() <= Limits::held);
            }
        }
        if (r.count(1)) { shown.resize(r.many(Limits::surfaces)); for (auto& s : shown) s = number(r); }
        each(r,strings,[&](const std::shared_ptr<const std::string>& old) {
            const auto b = r.bytes(r.count(4096));
            kept += b.size(); if (old) kept -= old->size();
            require(kept <= Limits::kept);
            return std::make_shared<const std::string>(b.begin(),b.end());
        });
        each(r,styles,[&](const auto&) {
            auto s = std::make_shared<Style>();
            s->mode = uint8_t(r.count(modes-1)); s->cap = uint8_t(r.count(2)); s->join = uint8_t(r.count(2)); s->align = uint8_t(r.count(4)); s->base = uint8_t(r.count(5));
            const auto flags = r.count(3); s->even = flags & 1; s->smooth = flags & 2;
            s->width = number(r)/1024.0; s->miter = number(r)/1024.0; s->dashAt = wrap(r.s())/1024.0;
            s->dash.resize(r.many(64));
            for (auto& d : s->dash) d = number(r)/1024.0;
            return std::shared_ptr<const Style>(s);
        });
        each(r,pictures,[&](const std::shared_ptr<Picture>& old) { auto p = picture(r,old); heavy += size_t(p->w)*p->h; return p; });
        room();
        each(r,paints,[&](const auto&) { return paint(r); });
        size_t total = 0;
        each(r,shapes,[&](const std::shared_ptr<const Shape>& old) { return shape(r,old,total); });
        list(r);
        require(!r.left());
        if (!gone.empty() && !waiting.empty()) { for (auto id : gone) { Call c; c.kind = kinds; c.surface = id; waiting.push_back(std::move(c)); } }
        else for (auto id : gone) surfaces.erase(id);
        gone.clear();
        resolve(waiting);
    }
private:
    std::vector<uint32_t> gone;
};
}
