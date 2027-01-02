// SPDX-License-Identifier: MIT
// Copyright (c) 2027 lowtolerance
// Draws vector.hpp's calls on their surfaces, on the CPU, in bands of rows shared between threads.
// The arithmetic follows RBI's vector-raster.mjs, so that both clients show the same picture.
#pragma once
#include "vector.hpp"
#include "mesh_raster.hpp"
#include "retro.hpp"
#include <emmintrin.h>
#include <atomic>
#include <chrono>
#include <unordered_set>

namespace relay::vector1 {
class Raster {
    using Clock = std::chrono::steady_clock;
    static constexpr int sub = 4, band = 16;
    static constexpr double pi = 3.14159265358979323846;
    struct Point { double x, y; };
    struct Line { std::vector<Point> p; bool closed{}; };
    using Lines = std::vector<Line>;
    struct Edge { double y0, y1, x, k; int dir; };
    struct Box { double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY; };
    struct Job {
        const Call* call{};
        Surface* to{};
        std::shared_ptr<const Picture> from;
        const std::vector<float>* mask{};
        size_t first{}, count{};
        int top{}, bottom{}, left{}, right{}; // rows it may touch, and for plain boxes its columns
        bool even{}, whole{}, plain{}, paintable{};
        uint8_t mode{};
        Matrix back;
        int samples{1};
        double sx{}, sy{}, sw{}, sh{};
    };
    std::vector<Edge> edges;
    std::vector<Job> jobs;
    std::vector<Call> calls;
    std::unordered_set<uint32_t> written, read;
    std::atomic<int> turn{};
    std::atomic<bool> late{};
    int bands{};
    Clock::time_point until;
    mesh3d::Pool pool;

    static Point at(const Matrix& m, double x, double y) { return {m.a*x+m.c*y+m.e,m.b*x+m.d*y+m.f}; }
    static bool finite(const Point& p) { return std::isfinite(p.x) && std::isfinite(p.y); }

    // Curves to straight pieces, already on the surface.
    static Lines flatten(const std::vector<Command>& path, Matrix m) {
        Lines out;
        bool open = false;
        double x = 0, y = 0, sx = 0, sy = 0;
        int count = 0;
        const double scale = [&] { const double v = std::sqrt(std::abs(m.a*m.d-m.b*m.c)); return v ? v : 1; }();
        auto move = [&](double px, double py) { out.push_back({{at(m,px,py)},false}); open = true; x = sx = px; y = sy = py; };
        auto to = [&](double px, double py) { if (!open) move(px,py); else if (++count < 200000) out.back().p.push_back(at(m,px,py)); x = px; y = py; };
        auto arc = [&](double cx, double cy, double rx, double ry, double tilt, double a, double b, bool backward) {
            constexpr double full = pi*2;
            double sweep = b-a;
            if (!backward) { if (sweep >= full) sweep = full; else { sweep = std::fmod(sweep,full); if (sweep < 0) sweep += full; } }
            else if (-sweep >= full) sweep = -full; else { sweep = std::fmod(sweep,full); if (sweep > 0) sweep -= full; }
            const int n = int(std::max(2.0,std::min(200.0,std::ceil(std::abs(sweep)*std::sqrt(std::max(rx,ry)*scale)*1.2)+1)));
            const double c = std::cos(tilt), s = std::sin(tilt);
            for (int i = 0; i <= n; ++i) { const double t = a+sweep*i/n, px = rx*std::cos(t), py = ry*std::sin(t); to(cx+px*c-py*s,cy+px*s+py*c); }
        };
        auto hyp = [](double a, double b) { return std::sqrt(a*a+b*b); };
        const Matrix base = m;
        for (const auto& [op,v] : path) {
            if (op == 'M') {
                const auto p = at(m,x,y);
                m = times(base,{v[0],v[1],v[2],v[3],v[4],v[5]});
                if (Matrix b; invert(m,b)) { const auto q = at(b,p.x,p.y); x = q.x; y = q.y; }
                continue;
            }
            if (op == 'z') { if (open) { out.back().closed = true; open = false; x = sx; y = sy; } continue; }
            if (!open && (op == 'l' || op == 'q' || op == 'c') && !out.empty()) move(sx,sy);
            if (op == 'm') move(v[0],v[1]);
            else if (op == 'l') to(v[0],v[1]);
            else if (op == 'q') {
                const double x0 = x, y0 = y; const int n = int(std::max(2.0,std::min(60.0,std::ceil(std::sqrt((hyp(v[0]-x0,v[1]-y0)+hyp(v[2]-v[0],v[3]-v[1]))*scale)))));
                for (int i = 1; i <= n; ++i) { const double t = double(i)/n, u = 1-t; to(u*u*x0+2*u*t*v[0]+t*t*v[2],u*u*y0+2*u*t*v[1]+t*t*v[3]); }
            } else if (op == 'c') {
                const double x0 = x, y0 = y; const int n = int(std::max(2.0,std::min(80.0,std::ceil(std::sqrt((hyp(v[0]-x0,v[1]-y0)+hyp(v[2]-v[0],v[3]-v[1])+hyp(v[4]-v[2],v[5]-v[3]))*scale)*1.2))));
                for (int i = 1; i <= n; ++i) { const double t = double(i)/n, u = 1-t; to(u*u*u*x0+3*u*u*t*v[0]+3*u*t*t*v[2]+t*t*t*v[4],u*u*u*y0+3*u*u*t*v[1]+3*u*t*t*v[3]+t*t*t*v[5]); }
            } else if (op == 'a') arc(v[0],v[1],std::abs(v[2]),std::abs(v[3]),v[4],v[5],v[6],v[7] != 0);
            else if (op == 'r') { move(v[0],v[1]); to(v[0]+v[2],v[1]); to(v[0]+v[2],v[1]+v[3]); to(v[0],v[1]+v[3]); out.back().closed = true; open = false; x = sx = v[0]; y = sy = v[1]; }
            else if (op == 't') {
                const double ax = v[0], ay = v[1], bx = v[2], by = v[3], r = v[4];
                if (!open) { move(ax,ay); continue; }
                const double d0 = hyp(x-ax,y-ay), d1 = hyp(bx-ax,by-ay);
                if (!d0 || !d1 || !r) { to(ax,ay); continue; }
                const double ux = (x-ax)/d0, uy = (y-ay)/d0, vx = (bx-ax)/d1, vy = (by-ay)/d1, cross = ux*vy-uy*vx, half = std::acos(std::clamp(ux*vx+uy*vy,-1.0,1.0))/2;
                if (std::abs(cross) < 1e-9 || !half) { to(ax,ay); continue; }
                const double near_ = r/std::tan(half), k = r/std::sin(half), mx = ux+vx, my = uy+vy, ml = hyp(mx,my), cx = ax+mx/ml*k, cy = ay+my/ml*k;
                arc(cx,cy,r,r,0,std::atan2(ay+uy*near_-cy,ax+ux*near_-cx),std::atan2(ay+vy*near_-cy,ax+vx*near_-cx),cross > 0);
            }
        }
        return out;
    }

    // Lines to shapes as wide as the pen. Worked out before the matrix, so that a leaning pen leans.
    static Lines outline(const Lines& lines, const Style& s, const Matrix& m) {
        Lines out;
        Matrix back;
        if (!invert(m,back)) return out;
        const double half = std::max(s.width,.0001)/2;
        size_t points = 0;
        auto put = [&](std::vector<Point> p) {
            for (auto& q : p) q = at(m,q.x,q.y);
            double area = 0;
            for (size_t i = 0; i < p.size(); ++i) { const auto& a = p[i]; const auto& b = p[(i+1)%p.size()]; area += a.x*b.y-b.x*a.y; }
            if (area < 0) std::reverse(p.begin(),p.end()); // one direction, so overlaps add up
            require((points += p.size()) < 4000000);
            out.push_back({std::move(p),true});
        };
        auto disc = [&](double x, double y) { const int n = int(std::max(8.0,std::min(40.0,std::ceil(half*2)))); std::vector<Point> p(static_cast<size_t>(n)); for (int i = 0; i < n; ++i) p[size_t(i)] = {x+half*std::cos(i*2*pi/n),y+half*std::sin(i*2*pi/n)}; put(std::move(p)); };
        auto far_ = [](const Point& a, const Point& b) { return std::hypot(a.x-b.x,a.y-b.y); };
        for (const auto& line : lines) {
            std::vector<Point> pts;
            for (const auto& q : line.p) { const auto p = at(back,q.x,q.y); if (pts.empty() || far_(p,pts.back()) > 1e-6) pts.push_back(p); }
            bool closed = line.closed;
            if (closed && pts.size() > 1 && far_(pts.front(),pts.back()) > 1e-6) pts.push_back(pts.front());
            if (pts.size() < 2) {
                if (!pts.empty() && s.cap) { const auto [x,y] = pts[0]; if (s.cap == 1) disc(x,y); else put({{x-half,y-half},{x+half,y-half},{x+half,y+half},{x-half,y+half}}); }
                continue;
            }
            std::vector<std::vector<Point>> runs;
            double total = 0;
            for (auto d : s.dash) total += d;
            if (total > 0) {
                double off = std::fmod(std::fmod(s.dashAt,total)+total,total);
                size_t i = 0;
                while (off >= s.dash[i]) { off -= s.dash[i]; i = (i+1)%s.dash.size(); }
                double left = s.dash[i]-off;
                bool on = i%2 == 0;
                std::vector<Point> run;
                if (on) run.push_back(pts[0]);
                size_t steps = 0;
                for (size_t k = 1; k < pts.size() && runs.size() < 20000; ++k) {
                    auto [x0,y0] = pts[k-1];
                    const auto [x1,y1] = pts[k];
                    double d = std::hypot(x1-x0,y1-y0);
                    while (d > left && runs.size() < 20000 && ++steps < 60000) {
                        const double t = left/d; x0 += (x1-x0)*t; y0 += (y1-y0)*t; d -= left;
                        if (on) { run.push_back({x0,y0}); runs.push_back(std::move(run)); run.clear(); } else run = {{x0,y0}};
                        on = !on; i = (i+1)%s.dash.size(); left = std::max(s.dash[i],1e-4);
                    }
                    left -= d;
                    if (on) run.push_back({x1,y1});
                }
                if (run.size() > 1) runs.push_back(std::move(run));
                closed = false;
            } else runs.push_back(std::move(pts));
            for (const auto& p : runs) {
                const size_t n = p.size();
                for (size_t k = 1; k < n; ++k) {
                    double x0 = p[k-1].x, y0 = p[k-1].y, x1 = p[k].x, y1 = p[k].y;
                    double d = std::hypot(x1-x0,y1-y0); if (!d) d = 1;
                    const double dx = (x1-x0)/d*half, dy = (y1-y0)/d*half;
                    if (s.cap == 2 && !closed) { if (k == 1) { x0 -= dx; y0 -= dy; } if (k == n-1) { x1 += dx; y1 += dy; } }
                    put({{x0-dy,y0+dx},{x1-dy,y1+dx},{x1+dy,y1-dx},{x0+dy,y0-dx}});
                    const Point* next = k+1 < n ? &p[k+1] : closed ? &p[1] : nullptr;
                    if (!next || half <= .6) continue;
                    const auto [ax,ay] = p[k];
                    double e = std::hypot(next->x-ax,next->y-ay); if (!e) e = 1;
                    const double ex = (next->x-ax)/e*half, ey = (next->y-ay)/e*half, cross = dx*ey-dy*ex;
                    if (s.join == 1) disc(ax,ay);
                    else if (std::abs(cross) > 1e-9) {
                        const double side = cross > 0 ? 1 : -1;
                        const Point a{ax+dy*side,ay-dx*side}, b{ax+ey*side,ay-ex*side};
                        const double mx = a.x+b.x-2*ax, my = a.y+b.y-2*ay, ml = mx*mx+my*my, reach = ml ? 2*half*half/ml : INFINITY;
                        if (s.join == 0 && reach*std::sqrt(ml) <= s.miter*half) put({{ax,ay},a,{ax+mx*reach,ay+my*reach},b}); else put({{ax,ay},a,b});
                    }
                }
                if (s.cap == 1 && !closed) { disc(p.front().x,p.front().y); disc(p.back().x,p.back().y); }
            }
        }
        return out;
    }
    static Lines box(const Matrix& m, double w, double h) { return {{{at(m,0,0),at(m,w,0),at(m,w,h),at(m,0,h)},true}}; }
    static Box bounds(const Lines& lines) { Box b; for (auto& l : lines) for (auto& p : l.p) { b.x0 = std::min(b.x0,p.x); b.y0 = std::min(b.y0,p.y); b.x1 = std::max(b.x1,p.x); b.y1 = std::max(b.y1,p.y); } return b; }

    static void sides(const Lines& lines, int h, std::vector<Edge>& out, int& top, int& bottom) {
        const size_t first = out.size();
        top = h; bottom = 0;
        for (const auto& l : lines) for (size_t i = 0; i < l.p.size(); ++i) {
            Point a = l.p[i], b = l.p[(i+1)%l.p.size()];
            int dir = 1;
            if (a.y == b.y || !finite(a) || !finite(b)) continue;
            if (a.y > b.y) { std::swap(a,b); dir = -1; }
            if (b.y <= 0 || a.y >= h) continue;
            out.push_back({a.y,b.y,a.x,(b.x-a.x)/(b.y-a.y),dir});
            top = std::min(top,int(std::floor(std::max(0.0,a.y)))); bottom = std::max(bottom,int(std::ceil(std::min(double(h),b.y))));
        }
        std::stable_sort(out.begin()+ptrdiff_t(first),out.end(),[](const Edge& a, const Edge& b) { return a.y0 < b.y0; });
    }

    struct Space { std::vector<float> acc; std::vector<const Edge*> live; std::vector<std::pair<double,int>> hits; std::vector<float> line; };
    // How much of each pixel a shape covers, a row at a time.
    template<class F> static void cover(const Edge* e, size_t n, int w, bool even, int from, int to, Space& s, F row) {
        if (s.acc.size() < size_t(w)+2) s.acc.assign(size_t(w)+2,0);
        auto* acc = s.acc.data();
        s.live.clear();
        size_t next = 0;
        while (next < n && e[next].y0 < from) { if (e[next].y1 > from) s.live.push_back(e+next); ++next; }
        for (int y = from; y < to; ++y) {
            int lo = w, hi = 0;
            while (next < n && e[next].y0 < y+1) s.live.push_back(e+next++);
            std::erase_if(s.live,[&](const Edge* q) { return q->y1 <= y; });
            for (int j = 0; j < sub; ++j) {
                const double sy = y+(j+.5)/sub;
                s.hits.clear();
                for (const auto* q : s.live) if (sy >= q->y0 && sy < q->y1) s.hits.push_back({q->x+(sy-q->y0)*q->k,q->dir});
                if (s.hits.size() < 2) continue;
                std::stable_sort(s.hits.begin(),s.hits.end(),[](auto& a, auto& b) { return a.first < b.first; });
                int wind = 0;
                for (size_t i = 0; i+1 < s.hits.size(); ++i) {
                    wind += even ? 1 : s.hits[i].second;
                    if (even ? !(wind&1) : !wind) continue;
                    const double a = std::clamp(s.hits[i].first,0.0,double(w)), b = std::clamp(s.hits[i+1].first,0.0,double(w));
                    if (!(b > a)) continue;
                    const int ia = int(a), ib = int(b);
                    lo = std::min(lo,ia); hi = std::max(hi,std::min(w,ib+1));
                    if (ia == ib) { acc[ia] += float(b-a); acc[ia+1] -= float(b-a); }
                    else { acc[ia] += float(ia+1-a); acc[ia+1] += float(1-(ia+1-a)); acc[ib] -= float(1-(b-ib)); acc[ib+1] -= float(b-ib); }
                }
            }
            if (hi > lo) {
                float sum = 0;
                for (int x = lo; x < hi; ++x) { sum += acc[x]; acc[x] = std::min(1.f,sum/sub); }
                row(y,lo,hi,acc);
            }
            std::fill(acc+std::max(0,lo),acc+std::min(w+2,std::max(hi+2,lo)),0.f);
        }
    }

    const std::vector<float>* mask(const std::shared_ptr<const Clip>& c, const Surface& s, int depth = 0) {
        if (!c) return nullptr;
        require(depth < 512);
        if (c->w == s.w && c->h == s.h) return &c->mask;
        const auto* old = mask(c->parent,s,depth+1);
        std::vector<Edge> e; int top, bottom; Space space;
        sides(flatten(c->shape->path,c->m),s.h,e,top,bottom);
        // The same clip at another size. Calls that wait for a thread may still use the old one.
        if (!c->mask.empty()) flush();
        Clip::total -= c->mask.size(); c->mask.clear(); c->w = 0;
        require(Clip::total+size_t(s.w)*s.h <= Limits::masks);
        std::vector<float> out(size_t(s.w)*s.h);
        cover(e.data(),e.size(),s.w,c->even,top,bottom,space,[&](int y, int lo, int hi, const float* acc) { for (int x = lo; x < hi; ++x) { const auto i = size_t(y)*s.w+x; out[i] = acc[x]*(old ? (*old)[i] : 1); } });
        c->mask = std::move(out); Clip::total += c->mask.size(); c->w = s.w; c->h = s.h;
        return &c->mask;
    }

    // ---- pixels
    static float blend(uint8_t mode, float s, float d) {
        switch (mode) {
            case multiply: return s*d/255;
            case screen: return s+d-s*d/255;
            case overlay: return d < 128 ? 2*s*d/255 : 255-2*(255-s)*(255-d)/255;
            case darken: return std::min(s,d);
            case lighten: return std::max(s,d);
            case difference: return std::abs(s-d);
            case exclusion: return s+d-2*s*d/255;
            case dodge: return !d ? 0 : s >= 255 ? 255 : std::min(255.f,d*255/(255-s));
            case burn: return d >= 255 ? 255 : !s ? 0 : 255-std::min(255.f,(255-d)*255/s);
            case hardLight: return s < 128 ? 2*s*d/255 : 255-2*(255-s)*(255-d)/255;
            case softLight: { const float a = s/255, b = d/255; return 255*((1-2*a)*b*b+2*a*b); }
            default: return s;
        }
    }
    static __m128 open(uint32_t c) { const auto z = _mm_setzero_si128(); return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(c)),z),z)); }
    static uint32_t shut(__m128 v) { const auto i = _mm_cvtps_epi32(v), w = _mm_packs_epi32(i,i); return uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(w,w))); }
    static void mix(uint32_t& at, uint8_t mode, __m128 c, float a) {
        if (a <= 0 && (mode == over || mode >= lighter)) return;
        if (mode == over && a >= .999f) { at = shut(c) | 0xff000000u; return; }
        const uint32_t under = at;
        if (under >= 0xff000000u && (mode == over || mode == lighter)) {
            const auto d = open(under), s = _mm_mul_ps(c,_mm_set1_ps(a));
            at = shut(_mm_add_ps(s,mode == over ? _mm_mul_ps(d,_mm_set1_ps(1-a)) : d)) | 0xff000000u;
            return;
        }
        alignas(16) float s[4], d[4];
        _mm_store_ps(s,c); _mm_store_ps(d,open(under));
        const float da = d[3]/255;
        if (mode >= multiply) for (int i = 0; i < 3; ++i) s[i] = (1-da)*s[i]+da*blend(mode,s[i],d[i]);
        float fs = 1, fd = 1-a;
        switch (mode) {
            case destOver: fs = 1-da; fd = 1; break;
            case srcIn: fs = da; fd = 0; break;
            case destIn: fs = 0; fd = a; break;
            case srcOut: fs = 1-da; fd = 0; break;
            case destOut: fs = 0; fd = 1-a; break;
            case srcAtop: fs = da; fd = 1-a; break;
            case destAtop: fs = 1-da; fd = a; break;
            case xorMode: fs = 1-da; fd = 1-a; break;
            case copyMode: fs = 1; fd = 0; break;
            case lighter: fs = 1; fd = 1; break;
            default: break;
        }
        const float sa = a*fs, ka = da*fd, all = std::min(1.f,sa+ka);
        if (all <= 0) { at = 0; return; }
        at = shut(_mm_set_ps(all*255,(s[2]*sa+d[2]*ka)/all,(s[1]*sa+d[1]*ka)/all,(s[0]*sa+d[0]*ka)/all));
    }
    // The color of a paint at a place, and its strength. False for none.
    static bool sample(const Job& j, double X, double Y, __m128& c, float& a) {
        const auto& p = *j.call->paint;
        double x = j.back.a*X+j.back.c*Y+j.back.e, y = j.back.b*X+j.back.d*Y+j.back.f, t = 0;
        switch (p.kind) {
            case Paint::pattern: {
                const auto& s = *j.from;
                const double u = x/s.w, v = y/s.h;
                if ((!(p.repeat&1) && !(u >= 0 && u < 1)) || (!(p.repeat&2) && !(v >= 0 && v < 1)) || !std::isfinite(u) || !std::isfinite(v)) return false;
                const auto q = s.px[size_t(std::min(s.h-1,int((v-std::floor(v))*s.h)))*s.w+std::min(s.w-1,int((u-std::floor(u))*s.w))];
                c = open(q); a = float(q>>24)/255;
                return true;
            }
            case Paint::linear: { const double l = p.v[2]*p.v[2]+p.v[3]*p.v[3]; if (!l) return false; t = (x*p.v[2]+y*p.v[3])/l; break; }
            case Paint::conic: t = (std::atan2(y,x)-p.v[2])/(2*pi); t -= std::floor(t); break;
            case Paint::radial: {
                const double r0 = p.v[2], cx = p.v[3], cy = p.v[4], dr = p.v[5]-r0, A = cx*cx+cy*cy-dr*dr, B = x*cx+y*cy+r0*dr, C = x*x+y*y-r0*r0;
                if (std::abs(A) < 1e-9) { if (!B) return false; t = C/(2*B); }
                else { const double q = B*B-A*C; if (!(q >= 0)) return false; const double r = std::sqrt(q); t = std::max((B+r)/A,(B-r)/A); if (r0+t*dr < 0) t = std::min((B+r)/A,(B-r)/A); }
                if (!(r0+t*dr >= 0)) return false;
            }
        }
        const auto& q = p.ramp[size_t(!(t >= 0) ? 0 : t > 1 ? 1024 : int(t*1024))];
        c = _mm_loadu_ps(q.data()); a = q[3];
        return true;
    }

    void work(const Job& j, int from, int to, Space& space) {
        const auto& c = *j.call;
        auto& s = *j.to;
        from = std::max(from,j.top); to = std::min(to,j.bottom);
        if (from >= to) return;
        const int w = s.w;
        if (c.kind == put) {
            const int x = int(std::floor(c.m.e+.5)), y = int(std::floor(c.m.f+.5));
            for (int Y = from; Y < to; ++Y) std::copy_n(j.from->px.begin()+ptrdiff_t(Y-y)*j.from->w+(j.left-x),j.right-j.left,s.px.begin()+ptrdiff_t(Y)*w+j.left);
            return;
        }
        if (j.plain) {
            const uint32_t v = c.kind == clear ? 0 : shut(_mm_set_ps(0,c.color[2],c.color[1],c.color[0])) | 0xff000000u;
            for (int Y = from; Y < to; ++Y) std::fill_n(s.px.begin()+ptrdiff_t(Y)*w+j.left,j.right-j.left,v);
            return;
        }
        const __m128 flat = _mm_set_ps(0,c.color[2],c.color[1],c.color[0]);
        const auto* e = edges.data()+j.first;
        if (j.whole) space.line.assign(size_t(w),0);
        auto rest = [&](int y) { // these ways of blending reach beyond the shape
            auto* px = s.px.data()+size_t(y)*w;
            for (int x = 0; x < w; ++x) { if (space.line[size_t(x)] <= .003f && (!j.mask || (*j.mask)[size_t(y)*w+x] > 0)) mix(px[x],j.mode,_mm_setzero_ps(),0); space.line[size_t(x)] = 0; }
        };
        int done = from;
        cover(e,j.count,w,j.even,from,to,space,[&](int y, int lo, int hi, const float* acc) {
            auto* px = s.px.data()+size_t(y)*w;
            const float* clip = j.mask ? j.mask->data()+size_t(y)*w : nullptr;
            if (j.whole) while (done < y) rest(done++);
            if (c.kind == clear) {
                for (int x = lo; x < hi; ++x) { const float a = acc[x]*(clip ? clip[x] : 1); if (a > .99f) px[x] = 0; else if (a > 0) px[x] = (px[x] & 0xffffff) | uint32_t(std::lrint(float(px[x]>>24)*(1-a))) << 24; }
                return;
            }
            if (c.kind == image || c.kind == copy) {
                const auto& f = *j.from; const auto& b = j.back; const int n = j.samples;
                const double ux = j.sw/c.n[4], uy = j.sh/c.n[5];
                for (int x = lo; x < hi; ++x) {
                    float a = acc[x];
                    if (a <= .003f) continue;
                    if (clip) a *= clip[x];
                    __m128 sum = _mm_setzero_ps(); float t = 0;
                    for (int q = 0; q < n; ++q) for (int p = 0; p < n; ++p) {
                        const double X = x+(p+.5)/n, Y = y+(q+.5)/n;
                        const double u = j.sx+(b.a*X+b.c*Y+b.e)*ux, v = j.sy+(b.b*X+b.d*Y+b.f)*uy;
                        if (!(u >= 0 && v >= 0 && u < f.w && v < f.h)) continue;
                        const auto o = f.px[size_t(int(v))*f.w+size_t(int(u))]; const float k = float(o>>24);
                        sum = _mm_add_ps(sum,_mm_mul_ps(open(o),_mm_set1_ps(k))); t += k;
                    }
                    if (t) mix(px[x],j.mode,_mm_div_ps(sum,_mm_set1_ps(t)),t/float(n*n*255)*a*c.alpha);
                }
                return;
            }
            for (int x = lo; x < hi; ++x) {
                float a = acc[x];
                if (a <= .003f) continue;
                if (clip) a *= clip[x];
                if (j.whole) space.line[size_t(x)] = a;
                __m128 color = flat; float k = 1;
                if (c.paint && (!j.paintable || !sample(j,x+.5,y+.5,color,k))) k = 0;
                mix(px[x],j.mode,color,k*c.alpha*a);
            }
        });
        if (j.whole) while (done < to) rest(done++);
    }

    void flush() {
        if (!jobs.empty() && !late) {
            turn = 0;
            const std::function<void()> f = [&] {
                // Nothing here may throw, and only running out of memory could.
                try {
                    Space space;
                    for (int b; (b = turn++) < bands;) for (const auto& j : jobs) {
                        if (late) return;
                        if (Clock::now() > until) { late = true; return; }
                        work(j,b*band,(b+1)*band,space);
                    }
                } catch (...) { late = true; }
            };
            pool.run(f);
        }
        jobs.clear(); edges.clear(); written.clear(); read.clear(); bands = 0;
    }

    static void wipe(Surface& s, const Box& b) { if (b.x0 <= 0 && b.y0 <= 0 && b.x1 >= s.w && b.y1 >= s.h) s.words.clear(); else std::erase_if(s.words,[&](const Word& w) { return w.x >= b.x0-1 && w.x <= b.x1+1 && w.y >= b.y0-1 && w.y <= b.y1+1; }); }
    void add(Scene& scene, const Call& c) {
        if (c.kind == size) {
            if (written.count(c.surface) || read.count(c.surface)) flush();
            const int w = int(c.n[0]), h = int(c.n[1]);
            auto& s = scene.surfaces[c.surface];
            if (s && s->w == w && s->h == h) { std::fill(s->px.begin(),s->px.end(),0u); s->words.clear(); } else s = std::make_shared<Surface>(w,h);
            return;
        }
        if (c.kind == kinds) { flush(); scene.surfaces.erase(c.surface); return; }
        auto& s = *scene.surfaces.at(c.surface);
        const auto* through = c.kind == put || c.kind == text ? nullptr : mask(c.clip,s); // may flush, so it comes first
        const bool draws = c.kind == copy || (c.paint && c.paint->kind == Paint::pattern && c.paint->surface);
        if (read.count(c.surface) || (draws && written.count(c.source))) flush();
        Job j;
        j.call = &c; j.to = &s; j.from = c.picture; j.mask = through;
        std::shared_ptr<Surface> source;
        if (draws) {
            source = scene.surfaces.at(c.source);
            if (source.get() == &s) j.from = std::make_shared<Picture>(static_cast<const Picture&>(s)); // as it was before
            else { j.from = source; read.insert(c.source); }
        }
        if (c.style) j.mode = c.style->mode;
        j.even = c.kind == fill && c.style->even;
        if (c.paint) {
            j.paintable = invert(c.paintM,j.back) && (c.paint->kind == Paint::pattern || !c.paint->ramp.empty());
            if (c.paint->inner) { Matrix in; if (j.paintable && invert(c.paint->m,in)) j.back = times(in,j.back); }
        }
        if (c.kind == text) {
            auto color = _mm_set_ps(0,c.color[2],c.color[1],c.color[0]); float a = 1;
            if (c.paint && (!j.paintable || !sample(j,c.m.e,c.m.f,color,a))) return;
            if (a*c.alpha < .1f) return;
            static constexpr double lift[] = {-.35,.5,.4,0,-.4,-.5};
            const double y = lift[c.style->base]*c.n[0];
            const auto rgb = shut(color);
            s.words.push_back({*c.words,c.m.c*y+c.m.e,c.m.d*y+c.m.f,c.n[0]*std::hypot(c.m.c,c.m.d),uint8_t(c.style->align == 2 ? 2 : c.style->align == 1 || c.style->align == 4 ? 1 : 0),{uint8_t(rgb),uint8_t(rgb>>8),uint8_t(rgb>>16)}});
            if (s.words.size() > 3000) s.words.erase(s.words.begin());
            return;
        }
        if (c.kind == put) {
            const int64_t x = int64_t(std::floor(c.m.e+.5)), y = int64_t(std::floor(c.m.f+.5)), sx = int64_t(c.n[0]), sy = int64_t(c.n[1]), w = int64_t(c.n[2]), h = int64_t(c.n[3]);
            wipe(s,{double(x+sx),double(y+sy),double(x+sx+w),double(y+sy+h)});
            j.left = int(std::clamp<int64_t>(x+std::max<int64_t>(0,sx),0,s.w)); j.right = int(std::clamp<int64_t>(x+std::min<int64_t>(j.from->w,sx+w),0,s.w));
            j.top = int(std::clamp<int64_t>(y+std::max<int64_t>(0,sy),0,s.h)); j.bottom = int(std::clamp<int64_t>(y+std::min<int64_t>(j.from->h,sy+h),0,s.h));
            if (j.right <= j.left) return;
        } else {
            Lines lines;
            if (c.kind == rect || c.kind == clear) lines = box(c.m,c.n[0],c.n[1]);
            else if (c.kind == fill) lines = flatten(c.shape->path,c.m);
            else if (c.kind == stroke) lines = outline(flatten(c.shape->path,c.m),*c.style,c.m);
            else {
                j.sx = c.n[0]; j.sy = c.n[1]; j.sw = c.n[2]; j.sh = c.n[3];
                if (j.sw < 0) { j.sx += j.sw; j.sw = -j.sw; } if (j.sh < 0) { j.sy += j.sh; j.sh = -j.sh; }
                if (!j.sw || !j.sh || !c.n[4] || !c.n[5] || !invert(c.m,j.back)) return;
                if (c.style->smooth) {
                    const double a = std::hypot(j.back.a/c.n[4]*j.sw,j.back.b/c.n[5]*j.sh), b = std::hypot(j.back.c/c.n[4]*j.sw,j.back.d/c.n[5]*j.sh);
                    j.samples = int(std::clamp(std::floor(std::max(a,b)+.5),1.0,4.0));
                }
                lines = box(c.m,c.n[4],c.n[5]);
            }
            const auto b = bounds(lines);
            if (c.kind == clear || (c.alpha > .6f && (c.kind == rect || (c.kind == fill && c.shape->path.size() <= 6) || ((c.kind == image || c.kind == copy) && j.mode == over)))) wipe(s,b);
            if (source) for (const auto& q : std::vector<Word>(source->words)) if (c.kind == copy && s.words.size() < 3000 && q.x >= j.sx && q.x <= j.sx+j.sw && q.y >= j.sy && q.y <= j.sy+j.sh) {
                auto o = q; const auto p = at(c.m,(q.x-j.sx)/j.sw*c.n[4],(q.y-j.sy)/j.sh*c.n[5]);
                o.x = p.x; o.y = p.y; o.size *= std::abs(c.n[5]/j.sh)*std::hypot(c.m.c,c.m.d); s.words.push_back(std::move(o));
            }
            j.whole = c.kind != clear && c.kind != image && c.kind != copy && (j.mode == srcIn || j.mode == srcOut || j.mode == destIn || j.mode == destAtop || j.mode == copyMode);
            // Straight, solid and on whole pixels is most of what games draw.
            const double x0 = std::floor(b.x0+.5), y0 = std::floor(b.y0+.5), x1 = std::floor(b.x1+.5), y1 = std::floor(b.y1+.5);
            if (!c.clip && !c.m.b && !c.m.c && (c.kind == clear || (c.kind == rect && !c.paint && c.alpha >= .999f && j.mode == over)) && std::abs(b.x0-x0)+std::abs(b.y0-y0)+std::abs(b.x1-x1)+std::abs(b.y1-y1) < .01) {
                j.plain = true;
                j.left = int(std::clamp(x0,0.0,double(s.w))); j.right = int(std::clamp(x1,0.0,double(s.w))); j.top = int(std::clamp(y0,0.0,double(s.h))); j.bottom = int(std::clamp(y1,0.0,double(s.h)));
                if (j.right <= j.left) return;
            } else {
                j.first = edges.size();
                sides(lines,s.h,edges,j.top,j.bottom);
                j.count = edges.size()-j.first;
                // Cover draws nothing for a shape outside the surface, but what lies beyond it still changes.
                if (j.whole) { j.top = 0; j.bottom = s.h; }
            }
        }
        if (j.bottom <= j.top) return;
        written.insert(c.surface);
        bands = std::max(bands,(j.bottom+band-1)/band);
        jobs.push_back(std::move(j));
        if (edges.size() > 1000000) flush();
    }
    // What can still be seen. Read backward: once a surface is covered, what was drawn
    // on it before only matters if something in between took a copy.
    static std::vector<Call> live(std::vector<Call> list) {
        std::unordered_set<uint32_t> covered, sized;
        std::vector<Call> kept;
        for (size_t i = list.size(); i--;) {
            auto& c = list[i];
            if (c.kind != kinds && covered.count(c.surface) && (c.kind != size || sized.count(c.surface))) continue;
            if (c.kind == size) sized.insert(c.surface); else sized.erase(c.surface);
            if (c.covers || c.kind == kinds) covered.insert(c.surface);
            if (c.kind == copy || (c.paint && c.paint->kind == Paint::pattern && c.paint->surface)) covered.erase(c.source);
            kept.push_back(std::move(c));
        }
        std::reverse(kept.begin(),kept.end());
        return kept;
    }
public:
    explicit Raster(unsigned helpers) : pool(helpers) {}
    // Draws what waits. False if it took too long, which leaves surfaces half drawn.
    bool draw(Scene& scene, Clock::time_point deadline) {
        until = deadline; late = false;
        calls = live(std::move(scene.waiting));
        scene.waiting.clear(); scene.heavy = 0;
        jobs.clear(); edges.clear(); written.clear(); read.clear(); bands = 0;
        for (const auto& c : calls) { if (late || Clock::now() > until) { late = true; break; } add(scene,c); }
        flush();
        calls.clear();
        return !late;
    }

    // The surface on view over a plain color, with its words in Relay's own letters.
    static void show(const Scene& scene, uint32_t back, Image& image) {
        static constexpr size_t most = 2359296;
        const auto it = scene.shown.empty() ? scene.surfaces.end() : scene.surfaces.find(scene.shown[0]);
        if (it == scene.surfaces.end()) { image.w = image.h = 1; image.pixels.assign(1,0xff000000u | back); return; }
        const auto& s = *it->second;
        int n = 1;
        while (size_t((s.w+n-1)/n)*((s.h+n-1)/n) > most) ++n;
        image.w = (s.w+n-1)/n; image.h = (s.h+n-1)/n;
        image.pixels.resize(size_t(image.w)*image.h);
        const uint32_t ground[] = {back>>16&255,back>>8&255,back&255};
        for (int y = 0; y < image.h; ++y) for (int x = 0; x < image.w; ++x) {
            auto& out = image.pixels[size_t(y)*image.w+x];
            if (n == 1) { const auto c = s.px[size_t(y)*s.w+x]; if (c >= 0xff000000u) { out = 0xff000000u | (c&255) << 16 | (c&0xff00) | (c>>16&255); continue; } }
            uint32_t sum[3]{}, count = 0;
            for (int j = y*n; j < std::min(s.h,(y+1)*n); ++j) for (int i = x*n; i < std::min(s.w,(x+1)*n); ++i) {
                const auto c = s.px[size_t(j)*s.w+i]; const auto a = c>>24; ++count;
                for (int k = 0; k < 3; ++k) sum[k] += ((c>>(k*8)&255)*a+ground[k]*(255-a)+127)/255;
            }
            out = 0xff000000u | (sum[0]+count/2)/count << 16 | (sum[1]+count/2)/count << 8 | (sum[2]+count/2)/count;
        }
        for (const auto& w : s.words) letters(w,1.0/n,image);
    }
private:
    static void letters(const Word& w, double scale, Image& image) {
        std::u32string text;
        for (size_t i = 0; i < w.text.size() && text.size() < 300;) {
            const auto b = uint8_t(w.text[i++]);
            char32_t c = b < 128 ? b : b >= 240 ? b&7 : b >= 224 ? b&15 : b&31;
            for (int k = b < 192 ? 0 : b < 224 ? 1 : b < 240 ? 2 : 3; k-- && i < w.text.size();) c = c<<6 | (uint8_t(w.text[i++])&63);
            text.push_back(c);
        }
        const double size = std::clamp(w.size*scale,0.0,2000.0), cell = size*.55, row = size*.072, wide = cell*double(text.size());
        if (size < 3) return;
        // The middle of the capitals is on the seventh row of sixteen.
        const double left = w.x*scale-(w.side == 1 ? wide : w.side == 2 ? wide/2 : 0), top = w.y*scale-row*7;
        const int y0 = int(std::clamp(std::floor(top),0.0,double(image.h))), y1 = int(std::clamp(std::ceil(top+row*16),0.0,double(image.h)));
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] == U' ' || text[i] == 0xa0) continue;
            auto glyph = retro::lookup(1,text[i]);
            if (!glyph.row) glyph = retro::lookup(1,U'?');
            const double x = left+cell*double(i);
            const int x0 = int(std::clamp(std::floor(x),0.0,double(image.w))), x1 = int(std::clamp(std::ceil(x+cell),0.0,double(image.w)));
            for (int Y = y0; Y < y1; ++Y) for (int X = x0; X < x1; ++X) {
                int in = 0;
                for (int q = 0; q < 4; ++q) for (int p = 0; p < 4; ++p) {
                    const double u = (X+(p+.5)/4-x)/cell*8, v = (Y+(q+.5)/4-top)/row;
                    if (u >= 0 && u < 8 && v >= 0 && v < 16) in += glyph.row[int(v)]>>(7-int(u)) & 1;
                }
                if (!in) continue;
                auto& out = image.pixels[size_t(Y)*image.w+X];
                const uint32_t to = uint32_t(w.color[0])<<16 | uint32_t(w.color[1])<<8 | w.color[2];
                uint32_t v = 0xff000000u;
                for (int k = 0; k < 24; k += 8) v |= (((to>>k&255)*uint32_t(in)+(out>>k&255)*uint32_t(16-in)+8)/16) << k;
                out = v;
            }
        }
    }
};
}
