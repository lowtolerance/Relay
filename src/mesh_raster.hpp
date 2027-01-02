// SPDX-License-Identifier: MIT
// Copyright (c) 2026 lowtolerance
// Draws a mesh_scene.hpp scene into ordinary pixels. It runs on the CPU so the
// result takes the same path as every other RBI picture: Direct3D, the
// software fallback, captures and recordings all see the same thing.
#pragma once
#include "mesh_scene.hpp"
#include <emmintrin.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
// Windows headers make these two words vanish. They come back at the end, because those headers need them.
#pragma push_macro("near")
#pragma push_macro("far")
#undef near
#undef far

namespace relay::mesh3d {
// A few threads that share one job. The caller works too.
class Pool {
    std::vector<std::thread> threads;
    std::mutex lock;
    std::condition_variable wake, done;
    const std::function<void()>* job{};
    unsigned turn{}, busy{};
    bool quit{};
    void work() {
        unsigned seen = 0;
        std::unique_lock hold(lock);
        for (;;) {
            wake.wait(hold,[&] { return quit || turn != seen; });
            if (quit) return;
            seen = turn;
            const auto* f = job;
            hold.unlock();
            (*f)();
            hold.lock();
            if (!--busy) done.notify_one();
        }
    }
    void stop() noexcept {
        { std::lock_guard hold(lock); quit = true; }
        wake.notify_all();
        for (auto& t : threads) t.join();
    }
public:
    explicit Pool(unsigned helpers) {
        try { while (threads.size() < helpers) threads.emplace_back([this] { work(); }); }
        catch (const std::system_error&) {} // Fewer threads still draw the picture.
    }
    Pool(const Pool&) = delete;
    ~Pool() { stop(); }
    // The job must not throw.
    void run(const std::function<void()>& f) {
        if (threads.empty()) return f();
        { std::lock_guard hold(lock); job = &f; busy = unsigned(threads.size()); ++turn; }
        wake.notify_all();
        f();
        std::unique_lock hold(lock);
        done.wait(hold,[&] { return !busy; });
    }
};

class Raster {
    using Clock = std::chrono::steady_clock;
    static constexpr int strip = 16, sub = 256;
    static constexpr double guard = 8192; // pixels a corner may sit outside the picture
    struct Plane {
        double v{}, x{}, y{};
        float at(double dx, double dy) const { return float(v+x*dx+y*dy); }
    };
    struct Operand { uint8_t color, alpha; };
    // One drawing call, ready for the pixel loop.
    struct Job {
        const Style* style{};
        const Fog2* haze{};
        const Texture* tex[2]{};
        std::array<std::array<Operand,4>,2> stage{};
        int stages{};
        unsigned uses{};
        __m128 flat, env, mix, fog;
        int x0{}, y0{}, x1{}, y1{};
        const std::vector<Scene::Dot>* dots{};
        bool clear{};
        size_t first{}, end{};
    };
    struct Shape {
        int x0, y0, x1, y1;       // pixels, end excluded
        bool box{}, straight{};   // straight: shading ignores perspective
        int64_t a[3], b[3], c[3];
        double ox, oy;
        Plane z, q, uv[2][2], shade[4], second[4];
        float sortDepth{}; uint32_t job{};
    };
    struct Corner {
        double x, y, z, w;
        double uv[2][2];
        double c[4], cw[4];
        double d[4], dw[4]; // second colors
    };
    static constexpr int parts = sizeof(Corner)/sizeof(double);
    int w, h, k, W, H;
    std::vector<uint32_t> color;
    std::vector<float> depth;
    std::vector<Job> jobs;
    std::vector<Shape> shapes;
    std::vector<uint32_t> order; // see-through faces, farthest first
    bool inverse{};              // version 2: depth is 1/w
    std::vector<Corner> corners;
    struct Spot { double x, y; unsigned out; }; // where a corner lands, and the sides it is beyond
    std::vector<Spot> spots;
    unsigned frame{};
    std::array<uint8_t,256> bright;
    Pool pool;

    static __m128 rgba(uint32_t big) {
        return _mm_mul_ps(_mm_set_ps(float(big&255),float(big>>8&255),float(big>>16&255),float(big>>24)),_mm_set1_ps(1/255.f));
    }
    static int rounded(double v, int most) { return int(std::clamp(std::floor(v+0.5),0.0,double(most))); }

    static Corner blend(const Corner& a, const Corner& b, double t) {
        Corner o;
        static_assert(sizeof(Corner) == 24*sizeof(double));
        double p[parts], q[parts];
        std::memcpy(p,&a,sizeof p); std::memcpy(q,&b,sizeof q);
        for (int i = 0; i < parts; ++i) p[i] += (q[i]-p[i])*t;
        std::memcpy(&o,p,sizeof p);
        return o;
    }
    static void plane(Plane& p, double f0, double f1, double f2, double x1, double y1, double x2, double y2, double inv) {
        p = {f0,((f1-f0)*y2-(f2-f0)*y1)*inv,((f2-f0)*x1-(f1-f0)*x2)*inv};
    }
    // Signed distance inside each limit. Corners of view scale to pixels here
    // so that no later number overflows, whatever the matrices held.
    double inside(const Corner& v, int side, const Eye& e, double k) const {
        switch (side) {
            case 0: return v.w-(inverse ? std::max(double(e.view[4]),1e-9) : 1e-6);
            case 1: return v.z+v.w;
            case 2: return v.w-v.z;
            case 3: return (v.x*e.view[0]+v.w*e.view[2])*k+guard*v.w;
            case 4: return guard*v.w-(v.x*e.view[0]+v.w*e.view[2])*k;
            case 5: return (v.w*e.view[3]-v.y*e.view[1])*k+guard*v.w;
            default: return guard*v.w-(v.w*e.view[3]-v.y*e.view[1])*k;
        }
    }
    void triangle(const Job& job, const Eye& eye, const Corner& a, const Corner& b, const Corner& c, bool flat) {
        std::array<Corner,12> in{a,b,c}, out;
        if (flat) for (int i = 1; i < 3; ++i) for (int j = 0; j < 4; ++j) {
            in[i].c[j] = a.c[j]; // the first corner colors the whole face
            in[i].cw[j] = a.c[j]*in[i].w;
            in[i].d[j] = a.d[j]; in[i].dw[j] = a.d[j]*in[i].w;
        }
        const bool straight = a.w > 0 && b.w > 0 && c.w > 0;
        int n = 3;
        for (int side = 0; side < 7; ++side) {
            if (inverse && (side == 1 || side == 2)) continue; // 1/w needs no near or far
            bool all = true;
            for (int i = 0; i < n; ++i) if (!(inside(in[i],side,eye,k) >= 0)) all = false;
            if (all) continue;
            int m = 0;
            for (int i = 0; i < n; ++i) {
                const auto& p = in[i]; const auto& q = in[(i+1)%n];
                const double u = inside(p,side,eye,k), v = inside(q,side,eye,k);
                if (!std::isfinite(u) || !std::isfinite(v)) return;
                if (u >= 0) out[m++] = p;
                if ((u >= 0) != (v >= 0)) out[m++] = blend(p,q,u/(u-v));
            }
            if (m < 3) return;
            n = m;
            std::swap(in,out);
        }
        struct Point { int64_t x, y; double z, q, c[4], d[4], uv[2][2]; } p[12];
        double sortDepth = 1/std::max({a.w,b.w,c.w,1e-9});
        for (int i = 0; i < n; ++i) {
            const auto& v = in[i];
            const double q = 1/v.w;
            const double x = (v.x*q*eye.view[0]+eye.view[2])*k, y = (eye.view[3]-v.y*q*eye.view[1])*k;
            if (!(std::abs(x) <= 4*guard && std::abs(y) <= 4*guard)) return;
            p[i].x = std::llround(x*sub); p[i].y = std::llround(y*sub);
            p[i].z = inverse ? -q : v.z*q*0.5+0.5; p[i].q = q;
            for (int j = 0; j < 4; ++j) { p[i].c[j] = straight && !inverse ? v.cw[j]*q : v.c[j]*q; p[i].d[j] = v.d[j]*q; }
            for (int t = 0; t < 2; ++t) for (int j = 0; j < 2; ++j) p[i].uv[t][j] = v.uv[t][j]*q;
        }
        for (int i = 2; i < n; ++i) {
            const Point* t[3] = {&p[0],&p[i-1],&p[i]};
            int64_t x1 = t[1]->x-t[0]->x, y1 = t[1]->y-t[0]->y, x2 = t[2]->x-t[0]->x, y2 = t[2]->y-t[0]->y;
            int64_t area = x1*y2-x2*y1;
            if (!area) continue;
            // y runs down here, so a positive area faces away.
            const int cull = job.style->cull;
            if (cull == 3 || (cull == 1 && area < 0) || (cull == 2 && area > 0)) continue;
            if (area < 0) { std::swap(t[1],t[2]); std::swap(x1,x2); std::swap(y1,y2); area = -area; }
            Shape s;
            auto low = [&](auto f) { return std::min({t[0]->*f,t[1]->*f,t[2]->*f}); };
            auto high = [&](auto f) { return std::max({t[0]->*f,t[1]->*f,t[2]->*f}); };
            s.x0 = std::max<int64_t>(job.x0,low(&Point::x)>>8); s.x1 = std::min<int64_t>(job.x1,(high(&Point::x)>>8)+1);
            s.y0 = std::max<int64_t>(job.y0,low(&Point::y)>>8); s.y1 = std::min<int64_t>(job.y1,(high(&Point::y)>>8)+1);
            if (s.x0 >= s.x1 || s.y0 >= s.y1) continue;
            for (int e = 0; e < 3; ++e) {
                const auto& u = *t[e]; const auto& v = *t[(e+1)%3];
                s.a[e] = u.y-v.y; s.b[e] = v.x-u.x;
                s.c[e] = -(s.a[e]*u.x+s.b[e]*u.y);
                if (!(s.a[e] > 0 || (!s.a[e] && s.b[e] > 0))) --s.c[e]; // shared edges draw once
            }
            s.ox = double(t[0]->x)/sub; s.oy = double(t[0]->y)/sub;
            s.straight = straight && !inverse; s.job = uint32_t(jobs.size()-1);
            s.sortDepth = float(std::round(std::log2(sortDepth)*4096)); // equal depths keep their order
            const double inv = double(sub)*sub/double(area), X1 = double(x1)/sub, Y1 = double(y1)/sub, X2 = double(x2)/sub, Y2 = double(y2)/sub;
            auto fit = [&](Plane& q, double f0, double f1, double f2) { plane(q,f0,f1,f2,X1,Y1,X2,Y2,inv); };
            fit(s.z,t[0]->z,t[1]->z,t[2]->z); fit(s.q,t[0]->q,t[1]->q,t[2]->q);
            if (job.style->decal) s.z.v -= 2*std::max(std::abs(s.z.x),std::abs(s.z.y))+4.0/(1<<24);
            for (int j = 0; j < 4; ++j) fit(s.shade[j],t[0]->c[j],t[1]->c[j],t[2]->c[j]);
            if (job.style->second) for (int j = 0; j < 4; ++j) fit(s.second[j],t[0]->d[j],t[1]->d[j],t[2]->d[j]);
            for (int j = 0; j < 4; ++j) fit(s.uv[j/2][j%2],t[0]->uv[j/2][j%2],t[1]->uv[j/2][j%2],t[2]->uv[j/2][j%2]);
            shapes.push_back(s);
        }
    }
    void mesh(const Job& job, const Scene& scene, const Draw& d, const Mesh& m) {
        const auto& s = *job.style;
        const auto& eye = scene.eyes.at(uint32_t(d.eye));
        static const Lamps dark;
        const auto& lamps = d.lamp < 0 ? dark : *scene.lamps[d.lamp];
        struct Light { double d[3], c[3]; };
        struct Node { Matrix m; Light light[Limits::lights]; double look[2][3]; } nodes[Limits::matrices];
        for (int i = 0; i < m.nodes; ++i) {
            auto& o = nodes[i];
            o.m = *scene.nodes[d.nodes[i]];
            auto turn = [&](const std::array<float,3>& v, double* to, double least) {
                double n = 0;
                for (int j = 0; j < 3; ++j) {
                    to[j] = double(o.m[j*4])*v[0]+double(o.m[j*4+1])*v[1]+double(o.m[j*4+2])*v[2];
                    n += to[j]*to[j];
                }
                n = std::max(std::sqrt(n),least);
                for (int j = 0; j < 3; ++j) to[j] /= n;
            };
            if (s.lit) for (size_t j = 0; j < lamps.list.size(); ++j) {
                turn(lamps.list[j].d,o.light[j].d,1e-6);
                std::copy(lamps.list[j].c.begin(),lamps.list[j].c.end(),o.light[j].c);
            }
            if (s.sphere) for (int j = 0; j < 2; ++j) turn(lamps.look[j],o.look[j],1e-30);
        }
        corners.resize(m.v.size());
        for (size_t i = 0; i < m.v.size(); ++i) {
            const auto& v = m.v[i]; const auto& n = nodes[v.node]; auto& o = corners[i];
            double e[4], c[4];
            for (int j = 0; j < 4; ++j) e[j] = double(v.x)*n.m[j]+double(v.y)*n.m[4+j]+double(v.z)*n.m[8+j]+n.m[12+j];
            for (int j = 0; j < 4; ++j) c[j] = e[0]*eye.p[j]+e[1]*eye.p[4+j]+e[2]*eye.p[8+j]+e[3]*eye.p[12+j];
            o.x = c[0]; o.y = c[1]; o.w = c[3];
            // Depth is squeezed into the far end, so things in front of the
            // near plane still show.
            if (s.depth) o.z = (1-(1-double(*s.depth))*.125)*c[3];
            else { o.z = c[2]*.0625+c[3]*.9375; if (c[3] > 0) o.z = std::min(o.z,c[3]); }
            double st[2] = {double(v.s),double(v.t)};
            for (int j = 0; j < 4; ++j) o.c[j] = v.c[j]/255.0;
            if (s.lit || s.sphere) {
                double d3[3];
                for (int j = 0; j < 3; ++j) d3[j] = int8_t(v.c[j])/127.0;
                auto dot = [&](const double* q) { return d3[0]*q[0]+d3[1]*q[1]+d3[2]*q[2]; };
                if (s.lit) {
                    double sum[3] = {lamps.ambient[0],lamps.ambient[1],lamps.ambient[2]};
                    for (size_t l = 0; l < lamps.list.size(); ++l) {
                        const double bright = std::max(0.0,dot(n.light[l].d));
                        for (int j = 0; j < 3; ++j) sum[j] += bright*n.light[l].c[j];
                    }
                    for (int j = 0; j < 3; ++j) o.c[j] = std::min(sum[j],1.0);
                }
                if (s.sphere) for (int j = 0; j < 2; ++j) {
                    double g = dot(n.look[j]);
                    if (s.sphere == 2) g = 1-std::acos(std::clamp(g,-1.0,1.0))*0.63661977;
                    st[j] = (g+1)*16384;
                }
            }
            if (s.fogZ) o.c[3] = std::clamp((c[3] > 0 ? c[2]/c[3] : -1.0)*(*s.fogZ)[0]+(*s.fogZ)[1],0.0,255.0)/255;
            for (int j = 0; j < 4; ++j) { o.cw[j] = o.c[j]*o.w; o.d[j] = s.second && !m.second.empty() ? m.second[i][j]/255.0 : 0; o.dw[j] = o.d[j]*o.w; }
            for (int t = 0; t < 2; ++t) for (int j = 0; j < 2; ++j) o.uv[t][j] = st[j]*s.scale[j]*d.place[t][j]+d.place[t][2+j];
        }
        if (inverse) {
            // Most faces are out of view or turned away. Find that out cheaply.
            const double least = std::max(double(eye.view[4]),1e-9);
            spots.resize(corners.size());
            for (size_t i = 0; i < corners.size(); ++i) {
                const auto& v = corners[i]; auto& o = spots[i];
                if (!(v.w > least)) { o = {0,0,16}; continue; }
                o.x = (v.x/v.w*eye.view[0]+eye.view[2])*k; o.y = (eye.view[3]-v.y/v.w*eye.view[1])*k;
                o.out = unsigned(o.x < job.x0) | unsigned(o.x > job.x1)<<1 | unsigned(o.y < job.y0)<<2 | unsigned(o.y > job.y1)<<3;
            }
        }
        size_t h = 0;
        for (size_t i = 0; i < m.tris.size(); i += 3) {
            while (h < d.hide.size() && i/3 >= size_t(d.hide[h][0])+d.hide[h][1]) ++h;
            if (h < d.hide.size() && i/3 >= d.hide[h][0]) continue;
            if (inverse) {
                const auto& a = spots[m.tris[i]]; const auto& b = spots[m.tris[i+1]]; const auto& c = spots[m.tris[i+2]];
                if (a.out & b.out & c.out) continue;
                if (s.cull && !((a.out | b.out | c.out) & 16)) {
                    const double area = (b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x);
                    // Close calls go on to the exact test.
                    if (s.cull == 3 || (s.cull == 1 ? area < -1 : area > 1)) continue;
                }
            }
            triangle(job,eye,corners[m.tris[i]],corners[m.tris[i+1]],corners[m.tris[i+2]],s.flat);
        }
    }
    void rectangle(const Job& job, const Draw& d) {
        const auto& s = *job.style;
        double r[4];
        for (int i = 0; i < 4; ++i) r[i] = double(d.box[i])/4;
        const double z = s.depth ? 1-(1-double(*s.depth))*.125 : -1;
        if (!(z >= -1 && z <= 1)) return;
        // Version 2 uses rectangles only for what lies behind everything.
        Shape o{};
        auto edge = [&](double v, int low, int high) { return int(std::clamp(std::ceil(v*k-0.5),double(low),double(high))); };
        o.x0 = edge(r[0],job.x0,job.x1); o.x1 = edge(r[2],job.x0,job.x1);
        o.y0 = edge(r[1],job.y0,job.y1); o.y1 = edge(r[3],job.y0,job.y1);
        if (o.x0 >= o.x1 || o.y0 >= o.y1) return;
        o.box = o.straight = true;
        o.ox = r[0]*k; o.oy = r[1]*k;
        o.z.v = inverse ? 0 : z*0.5+0.5; o.q.v = 1;
        for (auto& p : o.shade) p.v = 1;
        for (int t = 0; t < 2; ++t) for (int j = 0; j < 2; ++j)
            o.uv[t][j] = {double(d.box[4+j])/32*d.place[t][j]+d.place[t][2+j],
                          double(d.box[6+j])/1024*d.place[t][j]/k, double(d.box[8+j])/1024*d.place[t][j]/k};
        shapes.push_back(o);
    }

    static int wrap(int v, int n, Wrap how) {
        switch (how) {
            case Wrap::repeat: v %= n; return v < 0 ? v+n : v;
            case Wrap::mirror: v %= 2*n; if (v < 0) v += 2*n; return v < n ? v : 2*n-1-v;
            default: return std::clamp(v,0,n-1);
        }
    }
    static __m128 texel(uint32_t c) {
        const auto zero = _mm_setzero_si128();
        return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(c)),zero),zero));
    }
    static __m128 sample(const Texture& t, float u, float v, bool smooth) {
        if (!smooth) { u += .001f; v += .001f; }
        u = std::min(std::max(u,-1e8f),1e8f); v = std::min(std::max(v,-1e8f),1e8f); // nan becomes a number too
        const float bu = std::floor(u), bv = std::floor(v), fu = u-bu, fv = v-bv;
        const int x = int(bu), y = int(bv);
        auto get = [&](int i, int j) { return texel(t.px[size_t(wrap(y+j,t.h,t.y))*t.w+wrap(x+i,t.w,t.x)]); };
        __m128 c;
        if (!smooth) c = get(0,0);
        else if (fu+fv < 1) {
            const auto o = get(0,0);
            c = _mm_add_ps(o,_mm_add_ps(_mm_mul_ps(_mm_set1_ps(fu),_mm_sub_ps(get(1,0),o)),_mm_mul_ps(_mm_set1_ps(fv),_mm_sub_ps(get(0,1),o))));
        } else {
            const auto o = get(1,1);
            c = _mm_add_ps(o,_mm_add_ps(_mm_mul_ps(_mm_set1_ps(1-fu),_mm_sub_ps(get(0,1),o)),_mm_mul_ps(_mm_set1_ps(1-fv),_mm_sub_ps(get(1,0),o))));
        }
        return _mm_mul_ps(c,_mm_set1_ps(1/255.f));
    }
    static __m128 join(__m128 rgb, __m128 a) {
        return _mm_shuffle_ps(rgb,_mm_shuffle_ps(rgb,a,_MM_SHUFFLE(3,3,2,2)),_MM_SHUFFLE(2,0,1,0));
    }
    static float alpha(__m128 v) { return _mm_cvtss_f32(_mm_shuffle_ps(v,v,0xff)); }
    static __m128 mixed(__m128 a, __m128 b, float t) { return _mm_add_ps(a,_mm_mul_ps(_mm_sub_ps(b,a),_mm_set1_ps(t))); }

    void fill(const Job& job, const Shape& s, int top, int bottom) {
        const auto& y = *job.style;
        const bool z = y.test || y.write;
        __m128 R[sources];
        const auto zeros = _mm_setzero_ps(), ones = _mm_set1_ps(1);
        for (auto& r : R) r = zeros;
        auto spread = [](__m128 v) { return _mm_shuffle_ps(v,v,0xff); };
        R[tex0] = R[tex1] = R[tex0A] = R[tex1A] = R[one] = ones;
        R[flat] = job.flat; R[flatA] = spread(job.flat); R[env] = job.env; R[envA] = spread(job.env); R[mixf] = job.mix;
        const double back = k*0.5; // the console samples at a pixel's corner
        for (int row = std::max(top,s.y0), last = std::min(bottom,s.y1); row < last; ++row) {
            int64_t from = s.x0, to = s.x1;
            if (!s.box) for (int e = 0; e < 3; ++e) {
                const int64_t at = s.a[e]*(int64_t(s.x0)*sub+sub/2)+s.b[e]*(int64_t(row)*sub+sub/2)+s.c[e], step = s.a[e]*sub;
                if (!step) { if (at < 0) to = from; }
                else if (step > 0) { if (at < 0) from = std::max(from,s.x0+(-at+step-1)/step); }
                else if (at < 0) to = from;
                else to = std::min(to,s.x0+at/-step+1);
            }
            if (from >= to) continue;
            const double dx = from+0.5-s.ox, dy = row+0.5-s.oy;
            const float z0 = s.z.at(dx,dy), zx = float(s.z.x), q0 = s.q.at(dx,dy), qx = float(s.q.x);
            const auto c0 = _mm_set_ps(s.shade[3].at(dx,dy),s.shade[2].at(dx,dy),s.shade[1].at(dx,dy),s.shade[0].at(dx,dy));
            const auto cx = _mm_set_ps(float(s.shade[3].x),float(s.shade[2].x),float(s.shade[1].x),float(s.shade[0].x));
            float t0[2][2], tx[2][2], ty[2][2]; const float qy = float(s.q.y);
            for (int t = 0; t < 2; ++t) for (int j = 0; j < 2; ++j) { t0[t][j] = s.uv[t][j].at(dx,dy); tx[t][j] = float(s.uv[t][j].x); ty[t][j] = float(s.uv[t][j].y); }
            auto* pixel = color.data()+size_t(row)*W+from;
            auto* deep = depth.data()+size_t(row)*W+from;
            for (int i = 0, n = int(to-from); i < n; ++i) {
                const float f = float(i), at = z0+zx*f;
                if (y.test && !(at <= deep[i])) continue;
                const float wide = 1/(q0+qx*f);
                auto sh = _mm_add_ps(c0,_mm_mul_ps(cx,_mm_set1_ps(f)));
                if (!s.straight) sh = _mm_mul_ps(sh,_mm_set1_ps(wide));
                R[shade] = sh; R[shadeA] = spread(sh);
                for (int t = 0; t < 2; ++t) if (job.tex[t]) {
                    float q[2];
                    for (int j = 0; j < 2; ++j) {
                        const float v = (t0[t][j]+tx[t][j]*f)*wide;
                        q[j] = v-float(back)*((tx[t][j]-v*qx)+(ty[t][j]-v*qy))*wide;
                    }
                    R[tex0+t] = sample(*job.tex[t],q[0],q[1],y.smooth);
                    R[tex0A+t] = spread(R[tex0+t]);
                }
                float speck = 0;
                if (job.uses & (1u << noise)) {
                    uint32_t v = uint32_t((from+i)/k)*0x9e3779b1u ^ uint32_t(row/k)*0x85ebca77u ^ frame*0xc2b2ae3du;
                    v ^= v>>15; v *= 0x2c1b3c6du; v ^= v>>12; v *= 0x297a2d39u; v ^= v>>15;
                    speck = float(v>>8)/float(1<<24);
                    R[noise] = _mm_set1_ps(speck);
                }
                R[mesh3d::last] = R[lastA] = zeros;
                auto L = zeros;
                for (int p = 0; p < job.stages; ++p) {
                    auto get = [&](int o) { const auto x = job.stage[p][o]; return x.color == x.alpha ? R[x.color] : join(R[x.color],R[x.alpha]); };
                    L = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(get(0),get(1)),get(2)),get(3));
                    L = _mm_min_ps(_mm_max_ps(L,zeros),ones);
                    R[mesh3d::last] = L; R[lastA] = spread(L);
                }
                const float a = alpha(L);
                switch (y.cut) {
                    case Style::Cut::none: break;
                    case Style::Cut::half: if (a < .5f) continue; break;
                    case Style::Cut::trace: if (a < .0625f) continue; break;
                    case Style::Cut::level: if (a < std::max(y.level,.002f)) continue; break;
                    case Style::Cut::noise: if (a <= speck) continue; break;
                }
                if (y.fog == Style::Fog::shade) L = mixed(L,job.fog,alpha(sh));
                else if (y.fog == Style::Fog::fixed) L = mixed(L,job.fog,alpha(job.fog));
                if (y.blend != Style::Blend::solid) {
                    const uint32_t old = pixel[i];
                    const auto under = _mm_mul_ps(_mm_set_ps(0,float(old&255),float(old>>8&255),float(old>>16&255)),_mm_set1_ps(1/255.f));
                    L = y.blend == Style::Blend::add ? _mm_add_ps(_mm_mul_ps(L,_mm_set1_ps(a)),under) : mixed(under,L,a);
                }
                if (z && y.write) deep[i] = at;
                L = _mm_min_ps(_mm_max_ps(L,zeros),ones);
                const auto whole = _mm_cvtps_epi32(_mm_mul_ps(_mm_shuffle_ps(L,L,_MM_SHUFFLE(3,0,1,2)),_mm_set1_ps(255)));
                const auto half = _mm_packs_epi32(whole,whole);
                pixel[i] = uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(half,half))) | 0xff000000u;
            }
        }
    }
    // Four texels around a point, as most hardware blends them.
    static __m128 four(const Texture& t, float u, float v, bool smooth) {
        u = std::min(std::max(u,-1e8f),1e8f); v = std::min(std::max(v,-1e8f),1e8f);
        // Nearly all artwork here has sides that are powers of two.
        auto turn = [](int v, int n, Wrap how) {
            if (n & (n-1)) return wrap(v,n,how);
            if (how == Wrap::repeat) return v & (n-1);
            if (how == Wrap::mirror) { v &= 2*n-1; return v < n ? v : 2*n-1-v; }
            return std::clamp(v,0,n-1);
        };
        auto down = [](float v) { const int i = int(v); return i-(float(i) > v); };
        __m128 c;
        if (!smooth) c = texel(t.px[size_t(turn(down(v),t.h,t.y))*t.w+turn(down(u),t.w,t.x)]);
        else {
            u -= .5f; v -= .5f;
            const int x = down(u), y = down(v);
            const int x0 = turn(x,t.w,t.x), x1 = turn(x+1,t.w,t.x);
            const auto* a = t.px.data()+size_t(turn(y,t.h,t.y))*t.w;
            const auto* b = t.px.data()+size_t(turn(y+1,t.h,t.y))*t.w;
            const float fu = u-float(x), fv = v-float(y);
            c = mixed(mixed(texel(a[x0]),texel(a[x1]),fu),mixed(texel(b[x0]),texel(b[x1]),fu),fv);
        }
        return _mm_mul_ps(c,_mm_set1_ps(1/255.f));
    }
    static float haze(const Fog2& f, float q) {
        float z = q*f.density;
        z = z >= 1 ? std::min(z,255.9999f) : 1; // nan becomes 1
        const int e = std::ilogb(z);
        const float m = std::ldexp(z,4-e)-16, low = std::floor(m);
        const auto& at = f.at[std::min(int(low)+e*16,127)];
        return at[1]+(at[0]-at[1])*(m-low);
    }
    static __m128 factor(int how, __m128 other, float a, float under) {
        const auto one = _mm_set1_ps(1);
        switch (how) {
            case 0: return _mm_setzero_ps();
            case 1: return one;
            case 2: return other;
            case 3: return _mm_sub_ps(one,other);
            case 4: return _mm_set1_ps(a);
            case 5: return _mm_set1_ps(1-a);
            case 6: return _mm_set1_ps(under);
            default: return _mm_set1_ps(1-under);
        }
    }
    // Both depths are -1/w. Layers that share a surface may come from meshes
    // that moved apart by a hair, so see-through ones get a little slack.
    static bool passes(int cmp, float at, float deep, float slack) {
        switch (cmp) {
            case 0: return false;
            case 1: return at > deep;
            case 2: return at == deep;
            case 3: return at >= deep;
            case 4: return at < deep;
            case 5: return at != deep;
            case 6: return at <= deep*(1-slack);
            default: return true;
        }
    }
    void fill2(const Job& job, const Shape& s, int top, int bottom) {
        const auto& y = *job.style;
        __m128 R[sources];
        const auto zeros = _mm_setzero_ps(), ones = _mm_set1_ps(1);
        for (auto& r : R) r = zeros;
        auto spread = [](__m128 v) { return _mm_shuffle_ps(v,v,0xff); };
        R[tex0] = R[tex0A] = R[one] = ones; R[flat] = job.flat; R[flatA] = spread(job.flat);
        const bool solid = y.src == 1 && !y.dst;
        const float slack = solid ? 0 : 1e-5f;
        for (int row = std::max(top,s.y0), last = std::min(bottom,s.y1); row < last; ++row) {
            int64_t from = s.x0, to = s.x1;
            if (!s.box) for (int e = 0; e < 3; ++e) {
                const int64_t at = s.a[e]*(int64_t(s.x0)*sub+sub/2)+s.b[e]*(int64_t(row)*sub+sub/2)+s.c[e], step = s.a[e]*sub;
                if (!step) { if (at < 0) to = from; }
                else if (step > 0) { if (at < 0) from = std::max(from,s.x0+(-at+step-1)/step); }
                else if (at < 0) to = from;
                else to = std::min(to,s.x0+at/-step+1);
            }
            if (from >= to) continue;
            const double dx = from+0.5-s.ox, dy = row+0.5-s.oy;
            const float q0 = s.q.at(dx,dy), qx = float(s.q.x), z0 = s.z.at(dx,dy), zx = float(s.z.x);
            auto four4 = [&](const Plane* p) { return _mm_set_ps(p[3].at(dx,dy),p[2].at(dx,dy),p[1].at(dx,dy),p[0].at(dx,dy)); };
            auto slope = [&](const Plane* p) { return _mm_set_ps(float(p[3].x),float(p[2].x),float(p[1].x),float(p[0].x)); };
            const auto c0 = four4(s.shade), cx = slope(s.shade);
            const auto d0 = y.second ? four4(s.second) : zeros, dx4 = y.second ? slope(s.second) : zeros;
            const float u0 = s.uv[0][0].at(dx,dy), ux = float(s.uv[0][0].x), v0 = s.uv[0][1].at(dx,dy), vx = float(s.uv[0][1].x);
            auto* pixel = color.data()+size_t(row)*W+from;
            auto* deep = depth.data()+size_t(row)*W+from;
            for (int i = 0, n = int(to-from); i < n; ++i) {
                const float f = float(i), at = z0+zx*f;
                if (!passes(y.cmp,at,deep[i],slack)) continue;
                const float q = q0+qx*f;
                const auto wide = _mm_set1_ps(1/q), step = _mm_set1_ps(f);
                const auto sh = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_add_ps(c0,_mm_mul_ps(cx,step)),wide),zeros),ones);
                R[shade] = sh; R[shadeA] = spread(sh);
                if (job.tex[0]) { R[tex0] = four(*job.tex[0],(u0+ux*f)/q,(v0+vx*f)/q,y.smooth); R[tex0A] = spread(R[tex0]); }
                auto L = zeros;
                R[mesh3d::last] = R[lastA] = zeros;
                // The second step only adds the second color, so it is done below.
                for (int p = 0; p < (y.second ? 1 : job.stages); ++p) {
                    auto get = [&](int o) { const auto x = job.stage[p][o]; return x.color == x.alpha ? R[x.color] : join(R[x.color],R[x.alpha]); };
                    L = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(get(0),get(1)),get(2)),get(3));
                    L = _mm_min_ps(_mm_max_ps(L,zeros),ones);
                    R[mesh3d::last] = L; R[lastA] = spread(L);
                }
                float a = alpha(L);
                if (y.cut == Style::Cut::level) { if (std::floor(a*255+.5f)/255 < y.level) continue; a = 1; }
                if (y.second) {
                    const auto two = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_add_ps(d0,_mm_mul_ps(dx4,step)),wide),zeros),ones);
                    L = _mm_min_ps(_mm_add_ps(L,two),ones);
                    if (y.vertex) L = mixed(L,_mm_loadu_ps(job.haze->vertex.data()),alpha(two));
                }
                if (y.table) L = mixed(L,_mm_loadu_ps(job.haze->table.data()),haze(*job.haze,q));
                L = join(L,_mm_set1_ps(a));
                if (!solid) {
                    const uint32_t old = pixel[i];
                    const auto under = _mm_mul_ps(_mm_set_ps(float(old>>24),float(old&255),float(old>>8&255),float(old>>16&255)),_mm_set1_ps(1/255.f));
                    const float ua = alpha(under);
                    L = _mm_add_ps(_mm_mul_ps(L,factor(y.src,under,a,ua)),_mm_mul_ps(under,factor(y.dst,L,a,ua)));
                }
                if (y.write) deep[i] = at;
                L = _mm_min_ps(_mm_max_ps(L,zeros),ones);
                const auto whole = _mm_cvtps_epi32(_mm_mul_ps(_mm_shuffle_ps(L,L,_MM_SHUFFLE(3,0,1,2)),_mm_set1_ps(255)));
                const auto half = _mm_packs_epi32(whole,whole);
                pixel[i] = uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(half,half)));
            }
        }
    }
    void dots(const Job& job, int top, int bottom) {
        for (const auto& d : *job.dots) {
            const double x = std::floor(double(d.x)+.5), y = std::floor(double(d.y)+.5);
            const auto& s = job.style->scissor;
            if (!(x >= s[0] && y >= s[1] && x < s[2] && y < s[3] && x >= 0 && y >= 0 && x < w && y < h)) continue;
            for (int j = std::max(top,int(y)*k); j < std::min(bottom,(int(y)+1)*k); ++j)
                std::fill_n(color.data()+size_t(j)*W+int(x)*k,k,0xff000000u|d.rgb);
        }
    }
    Job prepare(const Scene& scene, const Draw& d) {
        Job j{};
        j.style = &scene.styles.at(d.style);
        j.haze = &scene.fog;
        const auto& s = *j.style;
        if (s.kind == Style::clear) { j.clear = true; return j; }
        if (s.kind == Style::cloud) { j.dots = &scene.clouds[s.cloudAt]; return j; }
        j.x0 = rounded(double(s.scissor[0])*k,W); j.y0 = rounded(double(s.scissor[1])*k,H);
        j.x1 = rounded(double(s.scissor[2])*k,W); j.y1 = rounded(double(s.scissor[3])*k,H);
        j.flat = rgba(d.prim); j.env = rgba(d.env); j.fog = rgba(s.fogColor); j.mix = _mm_set1_ps(d.mix);
        j.stages = int(s.stages.size());
        for (int p = 0; p < j.stages; ++p) for (int o = 0; o < 4; ++o) {
            j.stage[p][o] = {s.stages[p].color[o],s.stages[p].alpha[o]};
            j.uses |= 1u << s.stages[p].color[o] | 1u << s.stages[p].alpha[o];
        }
        if (s.cut == Style::Cut::noise) j.uses |= 1u << noise;
        for (int t = 0; t < 2; ++t)
            if (d.tex[t] >= 0 && (j.uses & (1u << (tex0+t) | 1u << (tex0A+t)))) j.tex[t] = &scene.textures.at(uint32_t(d.tex[t]));
        return j;
    }
public:
    Raster(int width, int height, int scale, unsigned helpers) :
        w(width), h(height), k(scale), W(width*scale), H(height*scale),
        color(size_t(W)*H,0xff000000u), depth(size_t(W)*H,1.f), pool(helpers) {
        for (int i = 0; i < 256; ++i) bright[i] = uint8_t(std::lround(std::sqrt(i/255.0)*255));
    }
    size_t count() const { return shapes.size(); }
    // False if the deadline passed. The picture is then unfinished.
    bool draw(const Scene& scene, Clock::time_point deadline) {
        ++frame;
        inverse = scene.version > 1;
        jobs.clear(); shapes.clear(); order.clear();
        struct Run { size_t job, first, end; }; // sorted runs, by the job they start at
        std::vector<Run> runs;
        jobs.reserve(scene.draws.size());
        for (const auto& d : scene.draws) {
            auto& j = jobs.emplace_back(prepare(scene,d));
            j.first = shapes.size();
            if (!j.clear && !j.dots && j.x0 < j.x1 && j.y0 < j.y1) {
                if (d.mesh < 0) rectangle(j,d);
                else mesh(j,scene,d,scene.meshes.at(uint32_t(d.mesh)));
            }
            j.end = shapes.size();
            if (inverse && j.style->sort) {
                const size_t at = jobs.size()-1;
                if (at && jobs[at-1].style->sort && !runs.empty()) runs.back().end = j.end;
                else runs.push_back({at,j.first,j.end});
            }
            if (Clock::now() > deadline) return false;
        }
        // Faces in a sorted run are drawn farthest first, whatever they belong to.
        for (auto& r : runs) {
            const auto first = order.size();
            for (size_t i = r.first; i < r.end; ++i) order.push_back(uint32_t(i));
            std::stable_sort(order.begin()+first,order.end(),[&](uint32_t a, uint32_t b) { return shapes[a].sortDepth < shapes[b].sortDepth; });
            r.first = first; r.end = order.size();
        }
        if (inverse) std::fill(depth.begin(),depth.end(),0.f);
        std::atomic<int> next{0};
        std::atomic<bool> late{false};
        pool.run([&] {
            for (int y; (y = next.fetch_add(strip)) < H;) {
                const int end = std::min(H,y+strip);
                size_t run = 0;
                for (const auto& j : jobs) {
                    if (late.load(std::memory_order_relaxed)) return;
                    if (inverse) {
                        if (j.style->sort) {
                            if (run < runs.size() && size_t(&j-jobs.data()) == runs[run].job) {
                                for (size_t i = runs[run].first; i < runs[run].end; ++i) {
                                    const auto& s = shapes[order[i]];
                                    if (s.y0 < end && s.y1 > y) fill2(jobs[s.job],s,y,end);
                                    if (!(i & 255) && Clock::now() > deadline) { late = true; return; }
                                }
                                ++run;
                            }
                        } else for (size_t i = j.first; i < j.end; ++i)
                            if (shapes[i].y0 < end && shapes[i].y1 > y) fill2(j,shapes[i],y,end);
                        if (Clock::now() > deadline) late = true;
                        continue;
                    }
                    if (j.clear) std::fill(depth.begin()+size_t(y)*W,depth.begin()+size_t(end)*W,1.f);
                    else if (j.dots) dots(j,y,end);
                    else for (size_t i = j.first; i < j.end; ++i) {
                        if (shapes[i].y0 >= end || shapes[i].y1 <= y) continue;
                        fill(j,shapes[i],y,end);
                    }
                    if (Clock::now() > deadline) late = true;
                }
            }
        });
        return !late;
    }
    void show(bool gamma, Image& image) const {
        image.w = W; image.h = H;
        image.pixels = color;
        if (inverse) for (auto& c : image.pixels) c |= 0xff000000u;
        if (gamma) for (auto& c : image.pixels)
            c = 0xff000000u | uint32_t(bright[c>>16&255])<<16 | uint32_t(bright[c>>8&255])<<8 | bright[c&255];
    }
};
}
#pragma pop_macro("far")
#pragma pop_macro("near")
