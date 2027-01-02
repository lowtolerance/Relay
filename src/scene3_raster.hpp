// SPDX-License-Identifier: MIT
// Copyright (c) 2027 lowtolerance
// Draws a scene3.hpp scene into ordinary pixels, on the CPU like mesh_raster.hpp, whose thread pool it shares.
// Colors run from 0 to 255 here, and steps may leave that range until the last one.
#pragma once
#include "scene3.hpp"
#include "mesh_raster.hpp"
// Windows headers make these two words vanish. They come back at the end, because those headers need them.
#pragma push_macro("near")
#pragma push_macro("far")
#undef near
#undef far

namespace relay::mesh3 {
class Raster {
    using Clock = std::chrono::steady_clock;
    static constexpr int W = 640, H = 480, strip = 16, sub = 256, most = 4+8+24;
    static constexpr double guard = 8192;
    static constexpr size_t faces = 1u<<18, held = 4u<<20; // what one part may need at most
    struct Plane { float v{}, x{}, y{}; };
    // What one step does, worked out once for each drawing call. Sources are places in the pixel loop's table.
    enum : uint8_t { reg = 0, regA = 4, one = 8, half, none, lit0, lit1, lit0A, lit1A, tex0, tex0A = tex0+8, fixed = tex0A+8, sources = fixed+1 };
    struct Work {
        uint8_t rgb[4], a[4], to, toA;
        bool compare{}, fold{}, lone{}; // fold: an input may be outside 0 to 255 and keeps only its low eight bits. lone: one rule for all four numbers
        __m128 bias, sign, scale, low, high, fixedColor;
        uint8_t mode{}, modeA{}; bool equal{}, equalA{}, cmpA{};
        uint8_t lit{7}, swap{0xe4}; bool again{}; // again: this call rearranges a corner color in more than one way, so this step has to do it anew
    };
    struct Read { const Texture* level[12]{}; int levels = 0; uint8_t path{}; bool three{}; Wrap x{}, y{}; bool large{}, small{}; uint8_t mips{}; float bias{}; uint8_t swap{}; };
    struct Job {
        const Style* style{};
        std::array<Work,Limits::steps> work;
        int steps{};
        std::array<Read,8> read;
        int reads{}, paths{};
        unsigned sampled{};
        uint8_t swapLit[2]{0xe4,0xe4}; // how the first step that uses it rearranges each corner color
        bool swaps{};
        bool channel[2]{}; // colors to carry across
        __m128 regs[4];
        int stride{};
        bool opaque{}, early{};
        enum : uint8_t { full, copies, hides } kind{}; // copies: the picture's color as it is. hides: only depth changes
        bool ownAlpha{}; // copies, but with the fixed alpha
    };
    struct Shape {
        int16_t x0, y0, x1, y1;
        int64_t a[3], b[3], c[3];
        float ox, oy;
        double z, zx, zy;
        Plane q;
        uint32_t first, job; // first: its planes in the pool
        float away; // how far its farthest corner is, for faces that are sorted
    };
    struct Levels { std::vector<Texture> small; };
    std::vector<uint32_t> color;
    std::vector<float> depth;
    std::vector<Job> jobs;
    uint32_t gamma = 100;
    std::vector<uint32_t> runs; // for each call, which run of sorted calls it is in, or 0
    struct Spot { float x, y; uint32_t out; }; // where a corner lands, and the sides it is beyond
    // Neighboring drawing calls, worked on by one thread. Strips then take the parts in order.
    struct Part {
        size_t from{}, to{}; // calls
        std::vector<Shape> shapes;
        std::vector<Plane> planes;
        std::vector<float> corners;
        std::vector<Spot> spots;
        std::array<std::vector<uint32_t>,(H+strip-1)/strip> bins;
    };
    std::array<Part,24> parts;
    std::unordered_map<uint32_t,Levels> levels;
    uint64_t seen = ~uint64_t{};
    mesh3d::Pool pool;

    static __m128 splat(__m128 v) { return _mm_shuffle_ps(v,v,0xff); }
    static __m128 pick(__m128 yes, __m128 no, __m128 mask) { return _mm_or_ps(_mm_and_ps(mask,yes),_mm_andnot_ps(mask,no)); }
    static __m128 mixed(__m128 a, __m128 b, float t) { return _mm_add_ps(a,_mm_mul_ps(_mm_sub_ps(b,a),_mm_set1_ps(t))); }
    static float last(__m128 v) { return _mm_cvtss_f32(splat(v)); }
    static __m128 texel(uint32_t c) { const auto z = _mm_setzero_si128(); return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(c)),z),z)); }
    static __m128 swapped(__m128 v, uint8_t how) { if (how == 0xe4) return v; alignas(16) float q[4]; _mm_store_ps(q,v); return _mm_set_ps(q[how>>6],q[how>>4&3],q[how>>2&3],q[how&3]); }
    static int down(float v) { const int i = int(v); return i-(float(i) > v); }
    static int turn(int v, int n, Wrap how) {
        if (how == Wrap::edge) return std::clamp(v,0,n-1);
        if (n & (n-1)) { const int k = how == Wrap::mirror ? 2*n : n; v %= k; if (v < 0) v += k; return v < n ? v : k-1-v; }
        if (how == Wrap::repeat) return v & (n-1);
        v &= 2*n-1; return v < n ? v : 2*n-1-v;
    }
    static __m128 sample(const Texture& t, const Read& r, float u, float v, bool smooth) {
        u = std::min(std::max(u,-1e8f),1e8f); v = std::min(std::max(v,-1e8f),1e8f); // nan becomes a number too
        if (!smooth) return texel(t.px[size_t(turn(down(v),t.h,r.y))*t.w+turn(down(u),t.w,r.x)]);
        u -= .5f; v -= .5f;
        const int x = down(u), y = down(v), x0 = turn(x,t.w,r.x), x1 = turn(x+1,t.w,r.x);
        const auto* a = t.px.data()+size_t(turn(y,t.h,r.y))*t.w;
        const auto* b = t.px.data()+size_t(turn(y+1,t.h,r.y))*t.w;
        const float fu = u-float(x), fv = v-float(y);
        return mixed(mixed(texel(a[x0]),texel(a[x1]),fu),mixed(texel(b[x0]),texel(b[x1]),fu),fv);
    }
    // Close enough to log2 to choose between copies of a picture.
    static float log2(float v) { uint32_t i; std::memcpy(&i,&v,4); const int e = int(i>>23&255)-127; i = (i & 0x7fffff) | 0x3f800000; float m; std::memcpy(&m,&i,4); return float(e)+(-m/3+2)*m-2/3.f; }
    // Smaller copies are made here, by averaging, and never sent.
    const Levels& shrink(uint32_t id, const Texture& t) {
        auto [it,fresh] = levels.try_emplace(id);
        if (!fresh) return it->second;
        const auto* from = &t;
        auto& small = it->second.small;
        small.reserve(11);
        while ((from->w > 1 || from->h > 1) && small.size() < 11) {
            Texture n; n.w = std::max(1,from->w/2); n.h = std::max(1,from->h/2); n.x = t.x; n.y = t.y;
            n.px.resize(size_t(n.w)*n.h);
            for (int y = 0; y < n.h; ++y) for (int x = 0; x < n.w; ++x) {
                const int x1 = std::min(x*2+1,from->w-1), y1 = std::min(y*2+1,from->h-1), x0 = std::min(x*2,x1), y0 = std::min(y*2,y1);
                const uint32_t p[] = {from->px[size_t(y0)*from->w+x0],from->px[size_t(y0)*from->w+x1],from->px[size_t(y1)*from->w+x0],from->px[size_t(y1)*from->w+x1]};
                uint32_t o = 0;
                for (int c = 0; c < 32; c += 8) { uint32_t s = 2; for (auto v : p) s += v>>c & 255; o |= s/4<<c; }
                n.px[size_t(y)*n.w+x] = o;
            }
            small.push_back(std::move(n));
            from = &small.back();
        }
        return it->second;
    }

    Job prepare(const Scene& scene, const Draw& d) {
        Job j;
        const auto& s = *(j.style = &scene.styles.at(d.style));
        j.steps = int(s.steps.size()); j.paths = int(s.paths.size());
        auto color = [&](int at) { return _mm_set_ps(d.color[at+3],d.color[at+2],d.color[at+1],d.color[at]); };
        unsigned wild = 0; // registers that may be outside 0 to 255
        for (int i = 0; i < 4; ++i) { j.regs[i] = color(i*4); for (int c = 0; c < 4; ++c) if (d.color[i*4+c] < 0 || d.color[i*4+c] > 255) wild |= 1u<<i; }
        for (int p = 0; p < j.steps; ++p) {
            const auto& t = s.steps[p]; auto& w = j.work[p];
            int at = -1;
            if (t.map >= 0) {
                for (int i = 0; i < j.reads; ++i) if (j.read[i].path == t.path && j.read[i].swap == t.mapSwap && j.read[i].level[11] == reinterpret_cast<const Texture*>(size_t(t.map)+1)) at = i;
                if (at < 0 && j.reads < 8) {
                    auto& r = j.read[at = j.reads++];
                    const auto& a = s.art[t.map];
                    r.path = t.path; r.three = s.paths[t.path].three; r.swap = t.mapSwap; r.x = a.x; r.y = a.y; r.large = a.large; r.small = a.small; r.mips = a.mips; r.bias = a.bias;
                    r.level[11] = reinterpret_cast<const Texture*>(size_t(t.map)+1); // a name while looking for repeats
                    if (t.map < d.maps && d.tex[t.map] >= 0) {
                        const auto id = uint32_t(d.tex[t.map]);
                        r.level[0] = &scene.textures.at(id); r.levels = 1;
                        if (r.mips) for (const auto& q : shrink(id,*r.level[0]).small) if (r.levels < 11) r.level[r.levels++] = &q;
                    }
                }
            }
            const int lit = t.lit < 2 ? lit0+t.lit : int(none), litA = t.lit < 2 ? lit0A+t.lit : int(none), tex = at < 0 ? int(one) : tex0+at, texA = at < 0 ? int(one) : tex0A+at;
            if (t.lit < 2) {
                w.lit = t.lit; w.swap = t.litSwap;
                if (!j.channel[t.lit]) { j.channel[t.lit] = true; j.swapLit[t.lit] = t.litSwap; }
                else if (j.swapLit[t.lit] != t.litSwap) j.swaps = true;
            }
            auto risky = [&](int i) { w.fold = w.fold || (wild>>i & 1); };
            for (int o = 0; o < 4; ++o) {
                const int c = t.color[o], a = t.alpha[o];
                w.rgb[o] = c < 8 ? uint8_t(c & 1 ? regA+c/2 : reg+c/2) : c == 8 ? uint8_t(tex) : c == 9 ? uint8_t(texA) : c == 10 ? uint8_t(lit) : c == 11 ? uint8_t(litA) : uint8_t(c == 12 ? one : c == 13 ? half : c == 14 ? fixed : none);
                w.a[o] = a < 4 ? uint8_t(reg+a) : a == 4 ? uint8_t(tex) : a == 5 ? uint8_t(lit) : uint8_t(a == 6 ? fixed : none);
                if (o < 3) { if (c < 8) risky(c/2); if (a < 4) risky(a); }
            }
            w.to = t.rgb.to; w.toA = t.a.to;
            auto value = [&](int k, int c) -> float { // constants: eighths, or a color, or one number of a color
                if (k < 8) return float((8-k)*255/8+(k && (8-k)*255%8 >= 4 ? 1 : 0));
                if (k < 12) return 0;
                if (k < 16) return c < 3 ? float(d.color[16+(k & 3)*4+c]) : 0;
                return float(d.color[16+(k & 3)*4+(k>>2)-4]);
            };
            w.fixedColor = _mm_set_ps(value(t.fixedAlpha,3),value(t.fixedColor,2),value(t.fixedColor,1),value(t.fixedColor,0));
            auto both = [](float c, float a) { return _mm_set_ps(a,c,c,c); };
            auto bias = [](const Step::Math& m) { return m.bias == 1 ? 128.f : m.bias == 2 ? -128.f : 0.f; };
            auto scale = [](const Step::Math& m) { return m.bias == 3 || !m.scale ? 1.f : m.scale == 1 ? 2.f : m.scale == 2 ? 4.f : .5f; };
            w.bias = both(bias(t.rgb),bias(t.a)); w.scale = both(scale(t.rgb),scale(t.a)); w.sign = both(t.rgb.op ? -1.f : 1.f,t.a.op ? -1.f : 1.f);
            w.low = both(t.rgb.clamp ? 0.f : -1024.f,t.a.clamp ? 0.f : -1024.f); w.high = both(t.rgb.clamp ? 255.f : 1023.f,t.a.clamp ? 255.f : 1023.f);
            w.compare = t.rgb.bias == 3; w.cmpA = t.a.bias == 3; w.mode = t.rgb.scale; w.modeA = t.a.scale; w.equal = t.rgb.op; w.equalA = t.a.op;
            auto mark = [&](int to, bool clamp) { if (!clamp) wild |= 1u<<to; };
            if (t.rgb.clamp && t.a.clamp && w.to == w.toA) wild &= ~(1u<<w.to);
            mark(w.to,t.rgb.clamp); mark(w.toA,t.a.clamp);
        }
        if (j.swaps) for (int p = 0; p < j.steps; ++p) j.work[p].again = j.work[p].lit < 2;
        // Work backwards from the final outputs. Keep the full four-channel
        // math of each live step, including RGB comparisons used for alpha.
        // Discard only steps whose two destinations are both dead.
        unsigned rgb = 0, alpha = 0, keep = 0;
        for (int k = j.steps-1; k >= 0; --k) {
            const auto& w = j.work[k];
            const unsigned colorBit = 1u<<w.to, alphaBit = 1u<<w.toA;
            if (k != j.steps-1 && !(rgb & colorBit) && !(alpha & alphaBit)) continue;
            keep |= 1u<<k;
            rgb &= ~colorBit;
            alpha &= ~alphaBit;
            for (int o = 0; o < 4; ++o) {
                const auto c = w.rgb[o], a = w.a[o];
                if (c < regA) rgb |= 1u<<c;
                else if (c < one) alpha |= 1u<<(c-regA);
                if (a < regA) alpha |= 1u<<a;
                if (c >= tex0 && c < fixed) j.sampled |= 1u<<((c-tex0)%8);
                if (a >= tex0 && a < fixed) j.sampled |= 1u<<((a-tex0)%8);
            }
        }
        int at = 0;
        for (int k = 0; k < j.steps; ++k) if (keep & (1u<<k)) {
            if (at != k) j.work[at] = j.work[k];
            ++at;
        }
        j.steps = at;
        for (int c = 0; c < 2; ++c) for (const auto& p : s.paths) if (p.from == 2+c) j.channel[c] = true;
        if (s.fog.kind == 3) j.channel[1] = true; // carried in its alpha
        j.opaque = s.src == 1 && !s.dst && !s.subtract && s.rgb && s.alpha && s.solid < 0;
        j.stride = 4+8+j.paths*3;
        const bool simple = !s.cut && !s.fog.kind && s.rgb && s.alpha && s.solid < 0 && !s.subtract;
        if (simple && !s.src && s.dst == 1) j.kind = Job::hides;
        else if (simple && j.steps == 1 && j.reads == 1 && j.read[0].levels && !j.read[0].three && j.read[0].swap == 0xe4) {
            const auto& w = j.work[0]; const auto& t = s.steps[0];
            bool bare = w.rgb[3] == tex0 && (w.a[3] == tex0A || w.a[3] == fixed) && w.to == w.toA && !w.compare && !w.cmpA;
            for (int o = 0; o < 3; ++o) bare = bare && w.rgb[o] == none && w.a[o] == none;
            for (const auto* m : {&t.rgb,&t.a}) bare = bare && !m->bias && !m->op && m->clamp && !m->scale;
            if (bare) { j.kind = Job::copies; j.ownAlpha = w.a[3] == fixed; }
        }
        return j;
    }

    void light(const Job& job, const Scene& scene, const Draw& d, const std::array<uint8_t,4> own[2], const double* at, const double* normal, float* out) const {
        for (int c = 0; c < 2; ++c) {
            float* o = out+c*4;
            const auto& l = job.style->light[c];
            if (!l) { for (int i = 0; i < 4; ++i) o[i] = own[c][i]; continue; }
            for (int part = 0; part < 2; ++part) {
                const auto& p = part ? l->a : l->rgb;
                const int from = part ? 3 : 0, to = part ? 4 : 3;
                double sum[4];
                for (int i = from; i < to; ++i) sum[i] = !p.on ? 255 : p.ambientVertex ? own[c][i] : d.color[32+c*8+i];
                if (p.on) for (int n = 0; n < 8; ++n) if (p.lamps>>n & 1) {
                    const auto& q = scene.cells[d.lamp[n]]->v; // color 0, cone 4, distance 7, place 10, direction 13
                    double way[3] = {q[10]-at[0],q[11]-at[1],q[12]-at[2]};
                    const double far2 = way[0]*way[0]+way[1]*way[1]+way[2]*way[2], lightDistance = std::sqrt(far2);
                    for (int i = 0; i < 3; ++i) way[i] = lightDistance > 0 ? way[i]/lightDistance : normal[i];
                    const double face = way[0]*normal[0]+way[1]*normal[1]+way[2]*normal[2];
                    double strength = 1;
                    if (p.falloff == 3) {
                        const double a = lightDistance > 0 ? std::max(0.0,way[0]*q[13]+way[1]*q[14]+way[2]*q[15]) : 0;
                        strength = std::max(0.0,q[4]+q[5]*a+q[6]*a*a)/(q[7]+q[8]*lightDistance+q[9]*far2);
                    } else if (p.falloff == 1) {
                        const double a = face >= 0 ? std::max(0.0,normal[0]*q[13]+normal[1]*q[14]+normal[2]*q[15]) : 0;
                        double k[3] = {q[7],q[8],q[9]};
                        if (p.diffuse) { const double n3 = std::sqrt(k[0]*k[0]+k[1]*k[1]+k[2]*k[2]); if (n3 > 0) for (auto& v : k) v /= n3; }
                        strength = std::max(0.0,q[4]+q[5]*a+q[6]*a*a)/(k[0]+k[1]*a+k[2]*a*a);
                    }
                    if (p.diffuse) strength *= p.diffuse == 1 ? face : std::max(0.0,face);
                    if (!std::isfinite(strength)) strength = strength > 0 ? 1e6 : 0;
                    for (int i = from; i < to; ++i) sum[i] += std::floor(strength*q[i]+.5);
                }
                for (int i = from; i < to; ++i) { const int s = int(std::clamp(sum[i],0.0,255.0)), m = p.vertex ? own[c][i] : std::clamp<int>(d.color[36+c*8+i],0,255); o[i] = float((m*(s+(s>>7)))>>8); }
            }
        }
    }
    bool mesh(Part& part, uint32_t id, const Scene& scene, const Draw& d, const Mesh& m, Clock::time_point deadline) const {
        const auto& job = jobs[id];
        auto& corners = part.corners; auto& spots = part.spots;
        const auto& s = *job.style; const auto& eye = scene.eyes.at(d.eye);
        struct Node { double m[12], n[9]; } nodes[Limits::matrices];
        const bool turned = m.has & NORMAL;
        for (int i = 0, n = m.swarm ? 3 : m.nodes; i < n; ++i) {
            const auto& q = *scene.nodes[d.node[m.swarm ? 0 : i]]; auto& o = nodes[i];
            for (int r = 0; r < 4; ++r) for (int c = 0; c < 3; ++c) o.m[r*3+c] = q[r*4+c];
            if (m.swarm && i) for (int r = 0; r < 4; ++r) { // the eye looks along -z
                const auto* side = m.swarm->sides.data()+(i-1)*6; const double z = o.m[r*3+2];
                for (int c = 0; c < 3; ++c) o.m[r*3+c] += (r == 3 ? double(side[c*2]) : 0)-z*side[c*2+1];
            }
            if (turned) { // directions turn by the inverse, turned on its side, which is the matrix of cofactors
                const double* a = o.m;
                const double k[9] = {a[4]*a[8]-a[5]*a[7],a[5]*a[6]-a[3]*a[8],a[3]*a[7]-a[4]*a[6],a[2]*a[7]-a[1]*a[8],a[0]*a[8]-a[2]*a[6],a[1]*a[6]-a[0]*a[7],a[1]*a[5]-a[2]*a[4],a[2]*a[3]-a[0]*a[5],a[0]*a[4]-a[1]*a[3]};
                const double sign = a[0]*k[0]+a[1]*k[1]+a[2]*k[2] < 0 ? -1 : 1;
                for (int c = 0; c < 9; ++c) o.n[c] = k[c]*sign;
            }
        }
        if (m.nodes == 1 && !m.swarm) { // out of sight altogether?
            unsigned all = 31;
            for (int k = 0; k < 8 && all; ++k) {
                const double v[3] = {k & 1 ? m.high[0] : m.low[0],k & 2 ? m.high[1] : m.low[1],k & 4 ? m.high[2] : m.low[2]};
                double e[3], c[4]; const auto& n = nodes[0];
                for (int i = 0; i < 3; ++i) e[i] = v[0]*n.m[i]+v[1]*n.m[3+i]+v[2]*n.m[6+i]+n.m[9+i];
                for (int i = 0; i < 4; ++i) c[i] = e[0]*eye.p[i]+e[1]*eye.p[4+i]+e[2]*eye.p[8+i]+eye.p[12+i];
                const double x = c[0]*eye.view[0]+c[3]*eye.view[2], y = c[1]*eye.view[1]+c[3]*eye.view[3], w = c[3];
                all &= unsigned(x < w*s.box[0]-1e-6) | unsigned(x > w*s.box[2]+1e-6)<<1 | unsigned(y < w*s.box[1]-1e-6)<<2 | unsigned(y > w*s.box[3]+1e-6)<<3 | unsigned(c[2] < -w-1e-6)<<4;
            }
            if (all) return true;
        }
        const int stride = job.stride;
        corners.resize(size_t(m.n)*stride);
        spots.resize(m.n);
        const float* matrix[8];
        for (int p = 0; p < job.paths; ++p) matrix[p] = scene.cells[d.path[p]]->v.data();
        const bool lamps = job.channel[0] || job.channel[1];
        for (uint32_t i = 0; i < m.n; ++i) {
            const auto& n = nodes[m.node.empty() ? 0 : m.node[i]];
            const double x = double(m.pos[i][0])*m.scale, y = double(m.pos[i][1])*m.scale, z = double(m.pos[i][2])*m.scale;
            float* o = corners.data()+size_t(i)*stride;
            double e[3], dir[3] = {0,0,0};
            for (int c = 0; c < 3; ++c) e[c] = x*n.m[c]+y*n.m[3+c]+z*n.m[6+c]+n.m[9+c];
            for (int c = 0; c < 4; ++c) o[c] = float(e[0]*eye.p[c]+e[1]*eye.p[4+c]+e[2]*eye.p[8+c]+eye.p[12+c]);
            {
                const float w = o[3]; auto& at = spots[i];
                at.out = unsigned(!(o[0] >= -w*1e6f && o[0] <= w*1e6f && o[1] >= -w*1e6f && o[1] <= w*1e6f && w > 1e-6f && o[2] >= -w && o[2] <= 0))<<4;
                if (at.out) at.out |= unsigned(!(o[2] >= -w))<<5 | unsigned(!(o[2] <= 0))<<6;
                else {
                    const double q = 1/double(w); at.x = float(o[0]*q*eye.view[0]+eye.view[2]); at.y = float(o[1]*q*eye.view[1]+eye.view[3]);
                    at.out = unsigned(at.x < float(s.box[0])) | unsigned(at.x > float(s.box[2]))<<1 | unsigned(at.y < float(s.box[1]))<<2 | unsigned(at.y > float(s.box[3]))<<3;
                }
            }
            const double nx = turned ? m.normal[i][0]/127.0 : 0, ny = turned ? m.normal[i][1]/127.0 : 0, nz = turned ? m.normal[i][2]/127.0 : 0;
            if (lamps) {
                if (turned) {
                    for (int c = 0; c < 3; ++c) dir[c] = nx*n.n[c]+ny*n.n[3+c]+nz*n.n[6+c];
                    const double len = std::sqrt(dir[0]*dir[0]+dir[1]*dir[1]+dir[2]*dir[2]);
                    if (len > 0) for (auto& v : dir) v /= len;
                }
                static constexpr std::array<uint8_t,4> white{255,255,255,255};
                const std::array<uint8_t,4> own[2] = {m.color[0].empty() ? white : m.color[0][i],m.color[1].empty() ? white : m.color[1][i]};
                light(job,scene,d,own,e,dir,o+4);
            } else std::fill_n(o+4,8,0.f);
            if (s.fog.kind == 3) {
                const double at = o[3] > 0 ? std::clamp(o[2]/double(o[3])*eye.view[4]+eye.view[5],0.0,1.0) : 0, f = (s.fog.flat ? s.fog.a*at : s.fog.a/(s.fog.b-at))-s.fog.c;
                o[11] = f > 0 ? float(std::min(f,1.0)*255) : 0;
            }
            for (int p = 0; p < job.paths; ++p) {
                const auto& how = s.paths[p]; const float* q = matrix[p];
                double v[3] = {x,y,z};
                if (how.from == 1) { v[0] = nx; v[1] = ny; v[2] = nz; }
                else if (how.from == 2 || how.from == 3) { const float* c = o+4+(how.from-2)*4; v[0] = c[0]/255; v[1] = c[1]/255; v[2] = 1; }
                else if (how.from > 3) { const int k = how.from-4; v[0] = v[1] = 0; v[2] = 1; if (!m.coord[k].empty()) { v[0] = double(m.coord[k][i][0])*m.coordScale[k]; v[1] = double(m.coord[k][i][1])*m.coordScale[k]; } }
                for (int r = 0; r < 3; ++r) o[12+p*3+r] = float(v[0]*q[r*4]+v[1]*q[r*4+1]+v[2]*q[r*4+2]+q[r*4+3]);
            }
        }
        size_t from = 0, hidden = 0, work = 0; // what the call leaves out is passed over
        for (size_t i = 0; i < m.tris.size(); i += 3) {
            while (hidden < d.hide.size() && i == from+size_t(d.hide[hidden])*3) { i += size_t(d.hide[hidden+1])*3; from = i; hidden += 2; }
            if (i >= m.tris.size()) break;
            if (work++%4096 == 0 && (Clock::now() > deadline || part.shapes.size() > faces || part.planes.size() > held)) return false;
            const auto &A = spots[m.tris[i]], &B = spots[m.tris[i+1]], &C = spots[m.tris[i+2]];
            if (A.out & B.out & C.out & 111) continue;
            const bool cut = (A.out | B.out | C.out) & 16;
            if (!cut) {
                // Most faces are turned away, or too small to touch the middle of any pixel. Close calls go on to the exact test.
                const double area = double(B.x-A.x)*(C.y-A.y)-double(B.y-A.y)*(C.x-A.x);
                if (s.cull == 3 || (s.cull == 1 && area < -.02) || (s.cull == 2 && area > .02)) continue;
                if (std::floor(std::min({A.x,B.x,C.x})-.51f) == std::floor(std::max({A.x,B.x,C.x})-.49f) || std::floor(std::min({A.y,B.y,C.y})-.51f) == std::floor(std::max({A.y,B.y,C.y})-.49f)) continue;
            }
            const float* t[3] = {corners.data()+size_t(m.tris[i])*stride,corners.data()+size_t(m.tris[i+1])*stride,corners.data()+size_t(m.tris[i+2])*stride};
            if (cut) { bool good = true; for (const float* v : t) for (int c = 0; c < 4; ++c) good = good && std::isfinite(v[c]); if (!good) continue; }
            triangle(part,id,eye,t,cut || ((A.out | B.out | C.out) && outsideGuard(A,B,C)));
        }
        return true;
    }
    static bool outsideGuard(const Spot& a, const Spot& b, const Spot& c) { for (const auto* p : {&a,&b,&c}) if (std::abs(p->x) > guard || std::abs(p->y) > guard) return true; return false; }
    static double inside(const float* v, int side, const Eye& e) {
        switch (side) {
            case 0: return double(v[3])-1e-6;
            case 1: return double(v[2])+v[3];
            case 2: return -double(v[2]);
            case 3: return double(v[0])*e.view[0]+double(v[3])*(e.view[2]+guard);
            case 4: return double(v[3])*(guard-e.view[2])-double(v[0])*e.view[0];
            case 5: return double(v[1])*e.view[1]+double(v[3])*(e.view[3]+guard);
            default: return double(v[3])*(guard-e.view[3])-double(v[1])*e.view[1];
        }
    }
    void triangle(Part& part, uint32_t id, const Eye& eye, const float* const from[3], bool check) const {
        const auto& job = jobs[id]; auto& shapes = part.shapes; auto& planes = part.planes;
        float store[2][12][most];
        const float* in[12]; int n = 3;
        for (int i = 0; i < 3; ++i) in[i] = from[i];
        if (check) for (int side = 0, which = 0; side < 7; ++side) {
            double away[12]; bool all = true;
            for (int i = 0; i < n; ++i) { away[i] = inside(in[i],side,eye); if (!(away[i] >= 0)) all = false; if (!std::isfinite(away[i])) return; }
            if (all) continue;
            const float* out[12]; int m = 0, made = 0;
            for (int i = 0; i < n; ++i) {
                const int k = (i+1)%n;
                if (away[i] >= 0) out[m++] = in[i];
                if ((away[i] >= 0) != (away[k] >= 0)) { float* o = store[which][made++]; const float t = float(away[i]/(away[i]-away[k])); for (int c = 0; c < job.stride; ++c) o[c] = in[i][c]+(in[k][c]-in[i][c])*t; out[m++] = o; }
            }
            if (m < 3) return;
            // Corners made earlier may live in the other store, so keep them before it is used again.
            for (int i = 0; i < m; ++i) if (out[i] >= store[1-which][0] && out[i] < store[1-which][0]+12*most) { float* o = store[which][made++]; std::memcpy(o,out[i],size_t(job.stride)*4); out[i] = o; }
            n = m; std::copy(out,out+m,in); which = 1-which;
        }
        // Rounded, so that faces of one surface count as equally far and keep their order.
        const float away = job.style->sort ? std::round(std::log2(std::max({from[0][3],from[1][3],from[2][3],1e-9f}))*4096) : 0;
        struct Point { int64_t x, y; double z, q; } p[12];
        for (int i = 0; i < n; ++i) {
            const double q = 1/double(in[i][3]), x = in[i][0]*q*eye.view[0]+eye.view[2], y = in[i][1]*q*eye.view[1]+eye.view[3];
            if (!(std::abs(x) <= 4*guard && std::abs(y) <= 4*guard)) return;
            p[i] = {std::llround(x*sub),std::llround(y*sub),in[i][2]*q*eye.view[4]+eye.view[5],q};
        }
        const auto& s = *job.style;
        for (int i = 2; i < n; ++i) {
            int t[3] = {0,i-1,i};
            int64_t x1 = p[t[1]].x-p[0].x, y1 = p[t[1]].y-p[0].y, x2 = p[t[2]].x-p[0].x, y2 = p[t[2]].y-p[0].y, area = x1*y2-x2*y1;
            if (!area || s.cull == 3 || (s.cull == 1 && area < 0) || (s.cull == 2 && area > 0)) continue;
            if (area < 0) { std::swap(t[1],t[2]); std::swap(x1,x2); std::swap(y1,y2); area = -area; }
            const Point *A = &p[t[0]], *B = &p[t[1]], *C = &p[t[2]];
            Shape o;
            const auto x0 = std::max<int64_t>(s.box[0],std::min({A->x,B->x,C->x})>>8), xe = std::min<int64_t>(s.box[2],(std::max({A->x,B->x,C->x})>>8)+1);
            const auto y0 = std::max<int64_t>(s.box[1],std::min({A->y,B->y,C->y})>>8), ye = std::min<int64_t>(s.box[3],(std::max({A->y,B->y,C->y})>>8)+1);
            if (x0 >= xe || y0 >= ye) continue;
            o.x0 = int16_t(x0); o.x1 = int16_t(xe); o.y0 = int16_t(y0); o.y1 = int16_t(ye);
            const Point* e[3] = {A,B,C};
            for (int k = 0; k < 3; ++k) {
                const auto &u = *e[k], &v = *e[(k+1)%3];
                o.a[k] = u.y-v.y; o.b[k] = v.x-u.x; o.c[k] = -(o.a[k]*u.x+o.b[k]*u.y);
                if (!(o.a[k] > 0 || (!o.a[k] && o.b[k] > 0))) --o.c[k]; // shared edges draw once
            }
            o.ox = float(A->x)/sub; o.oy = float(A->y)/sub;
            const double inv = double(sub)*sub/double(area), X1 = double(x1)/sub, Y1 = double(y1)/sub, X2 = double(x2)/sub, Y2 = double(y2)/sub;
            auto fit = [&](double f0, double f1, double f2, double& x, double& y) { x = ((f1-f0)*Y2-(f2-f0)*Y1)*inv; y = ((f2-f0)*X1-(f1-f0)*X2)*inv; };
            auto plane = [&](double f0, double f1, double f2) { double x, y; fit(f0,f1,f2,x,y); return Plane{float(f0),float(x),float(y)}; };
            o.z = A->z; fit(A->z,B->z,C->z,o.zx,o.zy);
            o.q = plane(A->q,B->q,C->q);
            o.first = uint32_t(planes.size()); o.job = id; o.away = away;
            const float *fa = in[t[0]], *fb = in[t[1]], *fc = in[t[2]];
            auto carry = [&](int at, int count) { for (int c = at; c < at+count; ++c) planes.push_back(plane(fa[c]*A->q,fb[c]*B->q,fc[c]*C->q)); };
            for (int c = 0; c < 2; ++c) if (job.channel[c]) carry(4+c*4,4);
            for (int k = 0; k < job.paths; ++k) carry(12+k*3,3);
            const auto at = uint32_t(shapes.size());
            shapes.push_back(o);
            for (auto b = y0/strip; b <= (ye-1)/strip; ++b) part.bins[size_t(b)].push_back(at);
        }
    }

    static bool compare(int how, float a, float b) {
        switch (how) { case 0: return false; case 1: return a < b; case 2: return a == b; case 3: return a <= b; case 4: return a > b; case 5: return a != b; case 6: return a >= b; default: return true; }
    }
    static __m128 factor(int how, __m128 other, float a, float under) { // out of 1
        const auto full = _mm_set1_ps(1);
        switch (how) {
            case 0: return _mm_setzero_ps(); case 1: return full;
            case 2: return _mm_mul_ps(other,_mm_set1_ps(1/255.f)); case 3: return _mm_sub_ps(full,_mm_mul_ps(other,_mm_set1_ps(1/255.f)));
            case 4: return _mm_set1_ps(a/255); case 5: return _mm_set1_ps(1-a/255); case 6: return _mm_set1_ps(under/255); default: return _mm_set1_ps(1-under/255);
        }
    }
    static __m128 whole(__m128 v) { return _mm_cvtepi32_ps(_mm_cvtps_epi32(v)); }
    static __m128 low8(__m128 v) { return _mm_cvtepi32_ps(_mm_and_si128(_mm_cvtps_epi32(v),_mm_set1_epi32(255))); }
    // Steps that choose by comparing, which few games use much.
    static void compared(const Work& w, const __m128 v[4], __m128& out) {
        alignas(16) float q[4][4], o[4]; for (int i = 0; i < 4; ++i) _mm_store_ps(q[i],v[i]); _mm_store_ps(o,out);
        auto joined = [&](int i, int n) { float s = q[i][0]; if (n > 0) s += q[i][1]*256; if (n > 1) s += q[i][2]*65536; return s; };
        auto says = [&](bool equal, float a, float b) { return equal ? a == b : a > b; };
        if (w.compare) for (int c = 0; c < 3; ++c) { const bool yes = w.mode < 3 ? says(w.equal,joined(0,w.mode),joined(1,w.mode)) : says(w.equal,q[0][c],q[1][c]); o[c] = q[3][c]+(yes ? q[2][c] : 0); }
        if (w.cmpA) { const bool yes = w.modeA < 3 ? says(w.equalA,joined(0,w.modeA),joined(1,w.modeA)) : says(w.equalA,q[0][3],q[1][3]); o[3] = q[3][3]+(yes ? q[2][3] : 0); }
        out = _mm_load_ps(o);
    }
    // The part of one row a triangle covers.
    static bool across(const Shape& s, int row, int64_t& from, int64_t& to) {
        from = s.x0; to = s.x1;
        for (int e = 0; e < 3; ++e) {
            const int64_t at = s.a[e]*(int64_t(s.x0)*sub+sub/2)+s.b[e]*(int64_t(row)*sub+sub/2)+s.c[e], step = s.a[e]*sub;
            if (!step) { if (at < 0) to = from; }
            else if (step > 0) { if (at < 0) from = std::max(from,s.x0+(-at+step-1)/step); }
            else if (at < 0) to = from;
            else to = std::min(to,s.x0+at/-step+1);
        }
        return from < to;
    }
    static uint32_t packed(__m128 L) { const auto a = _mm_cvtps_epi32(_mm_shuffle_ps(L,L,_MM_SHUFFLE(3,0,1,2))), b = _mm_packs_epi32(a,a); return uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(b,b))); }
    // Calls that copy a picture, or only hide what is behind them. Gives the same pixels as the long way in fill.
    void plain(const Part& part, const Shape& s, int top, int bottom) {
        const auto& job = jobs[s.job]; const auto& y = *job.style;
        const bool copies = job.kind == Job::copies;
        const auto& r = job.read[0];
        const Plane* p = copies ? part.planes.data()+s.first+(job.channel[0]+job.channel[1])*4+r.path*3 : nullptr;
        const auto fixedA = job.work[0].fixedColor, onlyA = _mm_castsi128_ps(_mm_set_epi32(-1,0,0,0));
        for (int row = std::max<int>(top,s.y0), end = std::min<int>(bottom,s.y1); row < end; ++row) {
            int64_t from, to;
            if (!across(s,row,from,to)) continue;
            const float dx = float(from)+.5f-s.ox, dy = float(row)+.5f-s.oy;
            const double z0 = s.z+s.zx*dx+s.zy*dy;
            auto start = [&](const Plane& v) { return v.v+v.x*dx+v.y*dy; };
            const float q0 = start(s.q), u0 = copies ? start(p[0]) : 0, v0 = copies ? start(p[1]) : 0;
            float l = 0; int group = -1;
            auto* pixel = color.data()+size_t(row)*W+from;
            auto* deep = depth.data()+size_t(row)*W+from;
            for (int i = 0, n = int(to-from); i < n; ++i) {
                const float f = float(i), at = float(int(std::clamp(z0+s.zx*i,0.0,1.0)*16777215.0));
                if (!compare(y.cmp,at,deep[i])) continue;
                if (y.write) deep[i] = at;
                if (!copies) continue;
                const float under = 1/(q0+s.q.x*f);
                float u = (u0+p[0].x*f)*under, v = (v0+p[1].x*f)*under;
                const Texture* t = r.level[0]; const Texture* next = nullptr;
                bool smooth = r.large; float part2 = 0, un = 0, vn = 0;
                if (r.levels > 1 || r.large != r.small) {
                    if (const int g = i < 4 ? i : i|3; g != group) {
                        group = g;
                        const float ux = (p[0].x-u*s.q.x)*under, vx = (p[1].x-v*s.q.x)*under, uy = (p[0].y-u*s.q.y)*under, vy = (p[1].y-v*s.q.y)*under;
                        l = .5f*log2(std::max(ux*ux+vx*vx,uy*uy+vy*vy)+1e-20f)+r.bias;
                    }
                    if (l > 0) {
                        smooth = r.small;
                        if (r.levels > 1) {
                            const float a = std::min(l,float(r.levels-1)); const int near = r.mips == 2 ? int(a) : int(a+.5f); const float k0 = 1/float(1<<near);
                            t = r.level[near];
                            if (r.mips == 2 && near+1 < r.levels) { next = r.level[near+1]; part2 = a-float(near); un = u*k0*.5f; vn = v*k0*.5f; }
                            u *= k0; v *= k0;
                        }
                    }
                }
                if (!smooth && !next && job.opaque && !job.ownAlpha) { // no arithmetic at all
                    u = std::min(std::max(u,-1e8f),1e8f); v = std::min(std::max(v,-1e8f),1e8f);
                    const uint32_t c = t->px[size_t(turn(down(v),t->h,r.y))*t->w+turn(down(u),t->w,r.x)];
                    pixel[i] = (c & 0xff00ff00u) | (c & 255)<<16 | (c>>16 & 255);
                    continue;
                }
                auto L = sample(*t,r,u,v,smooth);
                if (next) L = mixed(L,sample(*next,r,un,vn,r.small),part2);
                L = whole(L);
                if (job.ownAlpha) L = pick(fixedA,L,onlyA);
                if (!job.opaque) {
                    const uint32_t old = pixel[i];
                    const auto below = _mm_set_ps(float(old>>24),float(old&255),float(old>>8&255),float(old>>16&255));
                    const float a = last(L), ua = float(old>>24);
                    if (y.src != 1 || y.dst) L = _mm_add_ps(_mm_mul_ps(L,factor(y.src,below,a,ua)),_mm_mul_ps(below,factor(y.dst,L,a,ua)));
                }
                pixel[i] = packed(L);
            }
        }
    }
    void fill(const Part& part, const Shape& s, int top, int bottom) {
        const auto& job = jobs[s.job]; const auto& y = *job.style;
        if (job.kind != Job::full) return plain(part,s,top,bottom);
        __m128 R[sources];
        const auto zeros = _mm_setzero_ps(), full = _mm_set1_ps(255), onlyA = _mm_castsi128_ps(_mm_set_epi32(-1,0,0,0));
        for (auto& r : R) r = zeros;
        R[one] = full; R[half] = _mm_set1_ps(128);
        const Plane* P = part.planes.data()+s.first;
        const Plane* lit[2] = {}; for (int c = 0; c < 2; ++c) if (job.channel[c]) { lit[c] = P; P += 4; }
        const auto& fog = y.fog;
        for (int row = std::max<int>(top,s.y0), end = std::min<int>(bottom,s.y1); row < end; ++row) {
            int64_t from, to;
            if (!across(s,row,from,to)) continue;
            const float dx = float(from)+.5f-s.ox, dy = float(row)+.5f-s.oy;
            const double z0 = s.z+s.zx*dx+s.zy*dy;
            auto start = [&](const Plane& p) { return p.v+p.x*dx+p.y*dy; };
            const float q0 = start(s.q);
            __m128 c0[2], cx[2];
            for (int c = 0; c < 2; ++c) if (lit[c]) { const auto* p = lit[c]; c0[c] = _mm_set_ps(start(p[3]),start(p[2]),start(p[1]),start(p[0])); cx[c] = _mm_set_ps(p[3].x,p[2].x,p[1].x,p[0].x); }
            float u0[8][3];
            for (int k = 0; k < job.paths; ++k) for (int c = 0; c < 3; ++c) u0[k][c] = start(P[k*3+c]);
            float lod[8];
            int lodGroup = -1;
            auto* pixel = color.data()+size_t(row)*W+from;
            auto* deep = depth.data()+size_t(row)*W+from;
            for (int i = 0, n = int(to-from); i < n; ++i) {
                const float f = float(i), at = float(int(std::clamp(z0+s.zx*i,0.0,1.0)*16777215.0));
                if (!compare(y.cmp,at,deep[i])) continue;
                // Depth rejection may hide the leading pixels of a span or
                // the next group. Sample on its first visible pixel.
                const bool refreshLod = i < 4 || (i >> 2) != lodGroup;
                lodGroup = i >> 2;
                const float q = q0+s.q.x*f, wide = 1/q;
                __m128 own[2];
                float haze = 0;
                for (int c = 0; c < 2; ++c) if (lit[c]) {
                    auto v = whole(_mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_add_ps(c0[c],_mm_mul_ps(cx[c],_mm_set1_ps(f))),_mm_set1_ps(wide)),zeros),full));
                    if (c) haze = last(v)/255;
                    own[c] = v; v = swapped(v,job.swapLit[c]); R[lit0+c] = v; R[lit0A+c] = splat(v);
                }
                for (int k = 0; k < job.reads; ++k) {
                    if (!(job.sampled & (1u<<k))) continue;
                    const auto& r = job.read[k];
                    if (!r.levels) { R[tex0+k] = R[tex0A+k] = full; continue; }
                    const Plane* p = P+r.path*3; const float* b = u0[r.path];
                    const float under = 1/(r.three ? b[2]+p[2].x*f : q), u = (b[0]+p[0].x*f)*under, v = (b[1]+p[1].x*f)*under;
                    __m128 t;
                    if (r.levels == 1 && r.large == r.small) t = sample(*r.level[0],r,u,v,r.large);
                    else {
                        if (refreshLod) { // how many texels a pixel spans
                            const float Dx = r.three ? p[2].x : s.q.x, Dy = r.three ? p[2].y : s.q.y, ux = (p[0].x-u*Dx)*under, vx = (p[1].x-v*Dx)*under, uy = (p[0].y-u*Dy)*under, vy = (p[1].y-v*Dy)*under;
                            lod[k] = .5f*log2(std::max(ux*ux+vx*vx,uy*uy+vy*vy)+1e-20f)+r.bias;
                        }
                        const float l = lod[k];
                        if (!(l > 0)) t = sample(*r.level[0],r,u,v,r.large);
                        else if (r.levels == 1) t = sample(*r.level[0],r,u,v,r.small);
                        else {
                            const float a = std::min(l,float(r.levels-1)); const int mipLevel = r.mips == 2 ? int(a) : int(a+.5f); const float k0 = 1/float(1<<mipLevel);
                            t = sample(*r.level[mipLevel],r,u*k0,v*k0,r.small);
                            if (r.mips == 2 && mipLevel+1 < r.levels) t = mixed(t,sample(*r.level[mipLevel+1],r,u*k0*.5f,v*k0*.5f,r.small),a-float(mipLevel));
                        }
                    }
                    t = swapped(whole(t),r.swap); R[tex0+k] = t; R[tex0A+k] = splat(t);
                }
                for (int k = 0; k < 4; ++k) { R[reg+k] = job.regs[k]; R[regA+k] = splat(job.regs[k]); }
                const auto scale255 = _mm_set1_ps(1/255.f);
                for (int k = 0; k < job.steps; ++k) {
                    const auto& w = job.work[k];
                    R[fixed] = w.fixedColor;
                    if (w.again) { const auto t = swapped(own[w.lit],w.swap); R[lit0+w.lit] = t; R[lit0A+w.lit] = splat(t); }
                    __m128 v[4];
                    for (int o = 0; o < 4; ++o) { v[o] = w.rgb[o] == w.a[o] ? R[w.rgb[o]] : pick(R[w.a[o]],R[w.rgb[o]],onlyA); if (w.fold && o < 3) v[o] = low8(v[o]); }
                    auto L = _mm_add_ps(v[0],_mm_mul_ps(_mm_mul_ps(_mm_sub_ps(v[1],v[0]),v[2]),scale255));
                    L = _mm_mul_ps(_mm_add_ps(_mm_add_ps(v[3],w.bias),_mm_mul_ps(w.sign,L)),w.scale);
                    if (w.compare || w.cmpA) compared(w,v,L);
                    L = whole(_mm_min_ps(_mm_max_ps(L,w.low),w.high));
                    if (w.to == w.toA) { R[reg+w.to] = L; R[regA+w.to] = splat(L); }
                    else { R[reg+w.to] = pick(R[reg+w.to],L,onlyA); R[reg+w.toA] = pick(L,R[reg+w.toA],onlyA); R[regA+w.toA] = splat(L); }
                }
                const auto& end3 = job.work[job.steps-1]; // the last step's own results are the pixel's, wherever they went
                auto L = low8(end3.to == end3.toA ? R[reg+end3.to] : pick(R[reg+end3.toA],R[reg+end3.to],onlyA));
                const float a = last(L);
                if (y.cut) { const bool p = compare(y.cut0,a,y.ref0), r = compare(y.cut1,a,y.ref1); if (!(y.join == 0 ? p && r : y.join == 1 ? p || r : y.join == 2 ? p != r : p == r)) continue; }
                if (fog.kind) {
                    float e = haze;
                    if (fog.kind != 3) { const float d = at/16777216.f; e = fog.flat ? fog.a*d : fog.a/(fog.b-d); e -= fog.c; e = e >= 0 ? std::min(e,1.f) : 0; }
                    if (fog.kind == 4) e = 1-std::exp2(-8*e); else if (fog.kind == 5) e = 1-std::exp2(-8*e*e); else if (fog.kind == 6) e = std::exp2(-8*(1-e)); else if (fog.kind == 7) { e = 1-e; e = std::exp2(-8*e*e); }
                    L = pick(L,mixed(L,_mm_set_ps(0,fog.color[2],fog.color[1],fog.color[0]),e),onlyA);
                }
                if (y.write) deep[i] = at;
                if (!job.opaque) {
                    const uint32_t old = pixel[i];
                    const auto under = _mm_set_ps(float(old>>24),float(old&255),float(old>>8&255),float(old>>16&255));
                    if (y.subtract) L = _mm_sub_ps(under,L);
                    else if (y.src != 1 || y.dst) { const float ua = last(under); L = _mm_add_ps(_mm_mul_ps(L,factor(y.src,under,a,ua)),_mm_mul_ps(under,factor(y.dst,L,a,ua))); }
                    if (y.solid >= 0) L = pick(_mm_set1_ps(float(y.solid)),L,onlyA);
                    if (!y.rgb) L = pick(L,under,onlyA);
                    if (!y.alpha) L = pick(under,L,onlyA);
                }
                pixel[i] = packed(L);
            }
        }
    }
public:
    explicit Raster(unsigned helpers) : color(size_t(W)*H,0xff000000u), depth(size_t(W)*H), pool(helpers) {}
    size_t count() const { size_t n = 0; for (const auto& p : parts) n += p.shapes.size(); return n; }
    // False if the deadline passed. The picture is then unfinished.
    bool draw(const Scene& scene, Clock::time_point deadline) {
        if (seen != scene.changes) { std::erase_if(levels,[&](auto& q) { return !scene.textures.contains(q.first); }); seen = scene.changes; }
        jobs.clear();
        jobs.reserve(scene.draws.size());
        for (const auto& d : scene.draws) jobs.push_back(prepare(scene,d));
        gamma = scene.gamma;
        runs.assign(jobs.size(),0);
        for (size_t i = 0, n = 0; i < jobs.size(); ++i) if (jobs[i].style->sort) runs[i] = uint32_t(i && runs[i-1] ? n : ++n);
        // Parts with about as many corners each.
        size_t total = 0, sum = 0, n = 0;
        auto cost = [&](const Draw& d) { const auto& m = scene.meshes.at(d.mesh); return m.n*2+m.tris.size()/3+64; };
        for (const auto& d : scene.draws) total += cost(d);
        for (auto& p : parts) { p.from = p.to = scene.draws.size(); p.shapes.clear(); p.planes.clear(); for (auto& b : p.bins) b.clear(); }
        for (size_t i = 0; i < scene.draws.size(); ++i) {
            if (i == 0) parts[0].from = 0;
            sum += cost(scene.draws[i]); parts[n].to = i+1;
            if (n+1 < parts.size() && sum*parts.size() >= total*(n+1)) { ++n; parts[n].from = i+1; }
        }
        std::atomic<int> next{0};
        std::atomic<bool> late{false};
        pool.run([&] {
            try {
                for (int k; !late && (k = next.fetch_add(1)) < int(parts.size());) {
                    auto& p = parts[size_t(k)];
                    for (size_t i = p.from; i < p.to; ++i) {
                        const auto& d = scene.draws[i];
                        const auto& style = *jobs[i].style;
                        if (!style.cmp || (!style.rgb && !style.alpha && !style.write)) continue;
                        const auto& box = style.box;
                        if (box[0] < box[2] && box[1] < box[3] && !mesh(p,uint32_t(i),scene,d,scene.meshes.at(d.mesh),deadline)) { late = true; return; }
                    }
                }
            } catch (const std::bad_alloc&) { late = true; }
        });
        if (late || Clock::now() > deadline) return false;
        const uint32_t back = scene.back>>8 | scene.back<<24;
        next = 0;
        pool.run([&] {
            for (int b; (b = next.fetch_add(1)) < int(parts[0].bins.size());) {
                const int top = b*strip, end = std::min(H,top+strip);
                if (!scene.keep) std::fill(color.begin()+size_t(top)*W,color.begin()+size_t(end)*W,back);
                std::fill(depth.begin()+size_t(top)*W,depth.begin()+size_t(end)*W,16777215.f);
                size_t done = 0;
                auto paint = [&](const Part& p, const Shape& s) { fill(p,s,top,end); if (!(++done & 63) && Clock::now() > deadline) late = true; return !late; };
                try {
                    std::vector<std::pair<const Part*,const Shape*>> wait; // faces of one run, until all are known
                    uint32_t run = 0;
                    auto flush = [&] {
                        std::stable_sort(wait.begin(),wait.end(),[](const auto& a, const auto& b) { return a.second->away > b.second->away; });
                        for (const auto& [p,s] : wait) if (!paint(*p,*s)) return false;
                        wait.clear();
                        return true;
                    };
                    for (const auto& p : parts) for (const auto id : p.bins[size_t(b)]) {
                        const auto& s = p.shapes[id]; const auto now = runs[s.job];
                        if (now != run && !wait.empty() && !flush()) return;
                        run = now;
                        if (now) wait.push_back({&p,&s}); else if (!paint(p,s)) return;
                    }
                    if (!flush()) return;
                } catch (const std::bad_alloc&) { late = true; }
            }
        });
        return !late;
    }
    void show(Image& image) const {
        image.w = W; image.h = H; image.pixels = color;
        if (gamma == 100) { for (auto& c : image.pixels) c |= 0xff000000u; return; }
        uint8_t curve[256]; for (int i = 0; i < 256; ++i) curve[i] = uint8_t(std::lround(std::pow(i/255.0,100.0/gamma)*255));
        for (auto& c : image.pixels) c = 0xff000000u | uint32_t(curve[c>>16&255])<<16 | uint32_t(curve[c>>8&255])<<8 | curve[c&255];
    }
};
}
#pragma pop_macro("far")
#pragma pop_macro("near")
