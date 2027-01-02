// VECTOR1 against RBI's JavaScript client. Run node tests/vector.mjs first. Build with -fsanitize=address,undefined where that is available.
#include "mesh_engine.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
using namespace relay;
using Data = std::vector<uint8_t>;
namespace {
void check(bool ok, const std::string& why) { if (!ok) throw std::runtime_error(why); }
auto soon(int ms) { return std::chrono::steady_clock::now()+std::chrono::milliseconds(ms); }
Data unpack(const Data& in, const Data& past) {
    if (!in[0]) return {in.begin()+1,in.end()};
    z_stream z{}; inflateInit2(&z,-MAX_WBITS);
    if (!past.empty()) inflateSetDictionary(&z,past.data(),uInt(past.size()));
    Data out(4u<<20);
    z.next_in = const_cast<Bytef*>(in.data()+1); z.avail_in = uInt(in.size()-1); z.next_out = out.data(); z.avail_out = uInt(out.size());
    check(inflate(&z,Z_FINISH) == Z_STREAM_END,"fixture"); inflateEnd(&z); return {out.begin(),out.begin()+ptrdiff_t(z.total_out)};
}
struct Other final : rbi::Decoder { void reset() noexcept override {} void start(rbi::Bytes) override { throw std::runtime_error("engine"); } void draw(rbi::Bytes, Image&) override {} };
}
int main(int argc, char** argv) try {
    std::ifstream f("build/vector.bin",std::ios::binary); check(bool(f),"run node tests/vector.mjs first");
    const std::string file{std::istreambuf_iterator<char>(f),{}};
    const char* p = file.data(); const char* const end = p+file.size();
    auto bytes = [&](size_t n) { check(size_t(end-p) >= n,"fixture"); const auto* q = p; p += n; return q; };
    auto word = [&] { uint32_t v; std::memcpy(&v,bytes(4),4); return v; };
    auto real = [&] { double v; std::memcpy(&v,bytes(8),8); return v; };
    std::vector<std::vector<Data>> runs; // unpacked
    size_t pictures = 0, words = 0; int most = 0; double sum = 0, off = 0, area = 0;
    for (auto n = word(); n; n = word()) {
        if (n == 1) { runs.emplace_back(); }
        static std::unique_ptr<vector1::Scene> now, late; static std::unique_ptr<vector1::Raster> many, one; static Data past;
        if (n == 1) { now = std::make_unique<vector1::Scene>(); late = std::make_unique<vector1::Scene>(); many = std::make_unique<vector1::Raster>(3); one = std::make_unique<vector1::Raster>(0); past.clear(); continue; }
        const auto* q = reinterpret_cast<const uint8_t*>(bytes(n)); const Data packet(q,q+n);
        runs.back().push_back(unpack(packet,past)); const auto& raw = runs.back().back(); past.insert(past.end(),raw.begin(),raw.end()); if (past.size() > 32768) past.erase(past.begin(),past.end()-32768);
        now->next(packet); late->next(packet);
        const auto rows = word(); check(rows == now->rows.size(),"how many calls");
        check(!std::memcmp(bytes(rows*sizeof(vector1::Row)),now->rows.data(),rows*sizeof(vector1::Row)),"calls");
        check(many->draw(*now,soon(20000)),"time"); ++pictures;
        // The second client skips pictures, as a busy one would, and must end up with the same.
        const bool looks = pictures%4 == 0; if (looks) check(one->draw(*late,soon(20000)),"time");
        for (uint32_t id = 1; id <= 3; ++id) {
            const auto& s = *now->surfaces.at(id); const auto* want = reinterpret_cast<const uint8_t*>(bytes(s.px.size()*4)); const auto* got = reinterpret_cast<const uint8_t*>(s.px.data());
            for (size_t i = 0; i < s.px.size(); ++i) { int worst = std::abs(got[i*4+3]-want[i*4+3]); for (int c = 0; c < 3; ++c) worst = std::max(worst,std::abs(got[i*4+c]*got[i*4+3]-want[i*4+c]*want[i*4+3])/255); most = std::max(most,worst); sum += worst; off += worst > 2; area += 1; }
            if (looks) check(late->surfaces.at(id)->px == s.px,"skipping pictures changed one");
            const auto count = word(); check(count == s.words.size(),"how many words");
            for (const auto& w : s.words) { const auto len = word(); check(std::string(bytes(len),len) == w.text,"text"); const double v[] = {w.x,w.y,w.size}; for (double g : v) check(std::abs(real()-g) < 1e-6,"where a word is"); check(word() == w.side,"side"); const auto* c = reinterpret_cast<const uint8_t*>(bytes(3)); for (int k = 0; k < 3; ++k) check(std::abs(c[k]-w.color[size_t(k)]) <= 1,"color of a word"); ++words; }
        }
    }
    std::cout << pictures << " pictures and " << words << " words. Off by " << sum/area << " of 255 on average, by more than 2 in " << off/area*100 << "% of pixels, " << most << " at most\n";
    check(sum/area < .1 && off/area < .002,"pictures differ");

    // Through the setup, with a place on the grid.
    auto d = rbi::withScenes(std::make_unique<Other>());
    auto start = [&](std::string s) { d->start({reinterpret_cast<const uint8_t*>(s.data()),s.size()}); };
    start(R"({"setup":{"vector":1,"at":[10,2,60,20],"back":255},"images":[]})");
    auto packed = [](const Data& raw) { Data o{0}; o.insert(o.end(),raw.begin(),raw.end()); return o; };
    Image im; im.cols = 80; im.rows = 25; d->draw(packed(runs[0][0]),im);
    check(im.x == 10 && im.y == 2 && im.cols == 60 && im.rows == 20 && im.w == 90 && im.h == 60 && im.pixels.size() == 5400,"place");
    for (auto c : im.pixels) check(c >= 0xff000000u,"see-through");
    im = {}; im.cols = 30; im.rows = 10; d->draw(packed(runs[0][1]),im); check(im.x == 10 && im.cols == 20 && im.rows == 8,"small window");
    for (auto bad : {R"({"setup":{"vector":2}})",R"({"setup":{"vector":1,"at":[0,0,0,5]}})",R"({"setup":{"vector":1,"at":[0,0,5]}})",R"({"setup":{"vector":1,"back":-1}})"}) { bool no = false; try { start(bad); } catch (...) { no = true; } check(no,bad); }

    // Damage, after unpacking, where it can do most.
    std::mt19937 random(3); size_t refused = 0, drawn = 0; const size_t tries = argc > 1 ? std::stoul(argv[1]) : 4000;
    for (size_t i = 0; i < tries; ++i) {
        const auto& run = runs[random()%runs.size()]; const size_t good = random()%4;
        vector1::Scene s; vector1::Raster r(0);
        try {
            for (size_t k = 0; k < good; ++k) { s.next(packed(run[k])); r.draw(s,soon(500)); }
            auto raw = run[good];
            for (int k = int(random()%4)+1; k--;) { const auto at = random()%raw.size(); switch (random()%4) { case 0: raw[at] = uint8_t(random()); break; case 1: raw[at] ^= uint8_t(1u<<random()%8); break; case 2: raw.erase(raw.begin()+ptrdiff_t(at)); if (raw.empty()) raw.push_back(0); break; default: raw.insert(raw.begin()+ptrdiff_t(at),uint8_t(random()%3 ? 255 : 0)); } }
            s.next(packed(raw)); r.draw(s,soon(500)); Image out; vector1::Raster::show(s,0,out); ++drawn;
        } catch (const std::exception&) { ++refused; }
    }
    std::cout << tries << " damaged packets: " << refused << " refused, " << drawn << " drawn\n";
    std::cout << "VECTOR1 passed\n";
} catch (const std::exception& e) { std::cerr << "Failed: " << e.what() << '\n'; return 1; }
