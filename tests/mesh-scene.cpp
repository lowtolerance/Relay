// Run node tests/mesh-scene.mjs first. Build with -fsanitize=address,undefined
// where that is available.
#include "terminal.hpp"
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
void put(Data& b, uint64_t v) { while (v > 127) { b.push_back(uint8_t(v|128)); v >>= 7; } b.push_back(uint8_t(v)); }
bool refused(mesh3d::Scene& s, const Data& b) {
    try { s.apply(b); return false; } catch (const std::runtime_error&) { return true; }
}
}
int main() try {
    const auto file = contents("build/mesh-scene.bin");
    std::vector<Data> raw;
    Data past;
    mesh3d::Scene scene;
    size_t matrices = 0, held = 0, retired = 0;
    const char* p = file.data(); const char* const end = p+file.size();
    auto word = [&] { uint32_t v; check(end-p >= 4,"fixture"); std::memcpy(&v,p,4); p += 4; return v; };
    while (p != end) {
        const auto n = word(), nodes = word(), draws = word();
        Data packet(p,p+n); p += n;
        raw.push_back(unpack(packet,past));
        past.insert(past.end(),raw.back().begin(),raw.back().end());
        if (past.size() > 32768) past.erase(past.begin(),past.end()-32768);
        scene.next(packet);
        check(scene.nodes.size() == nodes && scene.draws.size() == draws,"scene shape");
        for (const auto& m : scene.nodes) {
            const bool there = *p++;
            check(there == m.has_value(),"live matrices");
            if (there) { check(!std::memcmp(p,m->data(),64),"matrix bits"); p += 64; ++matrices; }
        }
        const auto now = scene.textures.size()+scene.meshes.size()+scene.styles.size();
        retired += now < held;
        held = now;
    }
    check(raw.size() == 120 && retired,"retired artwork");
    std::cout << "PASS " << raw.size() << " scenes, " << matrices << " matrices match JavaScript bit for bit\n";

    // Broken copies of good packets, each against the scene it belongs to.
    // Anything accepted is also drawn.
    std::mt19937 random(1);
    size_t tried = 0, kept = 0;
    mesh3d::Raster canvas(320,240,1,1);
    auto attack = [&](const mesh3d::Scene& before, const Data& b) {
        auto copy = before;
        ++tried;
        if (refused(copy,b)) return;
        ++kept;
        canvas.draw(copy,std::chrono::steady_clock::now()+std::chrono::milliseconds(50));
    };
    mesh3d::Scene at;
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

    // Limits.
    {
        mesh3d::Scene s;
        bool full = false;
        int packets = 0;
        while (!full && packets < 100) { // 16 textures of 512 by 512
            Data b; put(b,0); put(b,16);
            for (int i = 0; i < 16; ++i) { put(b,512); put(b,512); put(b,0); put(b,1); put(b,0); b.insert(b.end(),4,255); b.insert(b.end(),512*512,0); }
            for (int i = 0; i < 4; ++i) put(b,0);
            put(b,3); put(b,0); put(b,0); put(b,0); put(b,0);
            full = refused(s,b); ++packets;
        }
        check(full && packets == 3,"texture memory");
        Data bomb(deflateBound(nullptr,8u<<20)), zeros(8u<<20);
        z_stream z{}; deflateInit2(&z,9,Z_DEFLATED,-15,9,Z_DEFAULT_STRATEGY);
        z.next_in = zeros.data(); z.avail_in = uInt(zeros.size()); z.next_out = bomb.data(); z.avail_out = uInt(bomb.size());
        deflate(&z,Z_FINISH); bomb.resize(z.total_out); deflateEnd(&z);
        bool stopped = false;
        try { mesh3d::Scene().next(bomb); } catch (const std::runtime_error&) { stopped = true; }
        check(stopped && bomb.size() < 20000,"inflate limit");
        for (const char* text : {"[[[[[[[[[[1]]]]]]]]]]","{\"a\":1e999}","{\"a\":","\"\\u0041\"","nul","1 2"}) {
            bool bad = false;
            try { mesh3d::Json::parse(text); } catch (const std::runtime_error&) { bad = true; }
            check(bad,std::string("JSON ")+text);
        }
        mesh3d::Raster slow(320,240,1,1);
        check(!slow.draw(at,std::chrono::steady_clock::now()-std::chrono::seconds(1)),"deadline");
    }
    std::cout << "PASS texture, inflate, JSON and time limits\n";

    // Sound: a tone beside a scene, a tone alone, then broken pieces.
    {
        int error{};
        OpusEncoder* coder = opus_encoder_create(48000,2,OPUS_APPLICATION_AUDIO,&error);
        check(coder,"encoder");
        opus_encoder_ctl(coder,OPUS_SET_BITRATE(32000));
        int at = 0;
        auto tone = [&](int pieces) {
            Data b; put(b,uint64_t(pieces));
            while (pieces--) {
                int16_t pcm[1920]; uint8_t out[1275];
                for (int i = 0; i < 960; ++i, ++at) { pcm[i*2] = int16_t(9000*std::sin(at*440*6.283185307/48000)); pcm[i*2+1] = 0; }
                const int n = opus_encode(coder,pcm,960,out,sizeof out);
                put(b,uint64_t(n)); b.insert(b.end(),out,out+n);
            }
            return b;
        };
        std::vector<int16_t> heard;
        auto make = [&] { return rbi::SceneEngine(rbi::decoder(contents("rbi/engine.js")),[&](const int16_t* p, size_t n, int hz, int sides) {
            if (!n) return;
            check(hz == 48000 && sides == 2,"sound format");
            heard.insert(heard.end(),p,p+n);
        }); };
        const std::string setup = "{\"setup\":{\"scene\":1,\"size\":[320,240],\"sound\":2},\"images\":[]}";
        auto engine = make();
        engine.start({reinterpret_cast<const uint8_t*>(setup.data()),setup.size()});
        // The first packet in the fixture follows three words.
        uint32_t n; std::memcpy(&n,file.data(),4);
        auto joined = tone(3);
        joined.insert(joined.end(),file.begin()+12,file.begin()+12+n);
        Image a, b;
        engine.draw(joined,a);
        check(a.pixels != std::vector<uint32_t>(a.pixels.size(),0xff000000u),"scene beside sound");
        engine.draw(tone(5),b);
        check(a.pixels == b.pixels,"sound alone leaves the picture");
        check(heard.size() == (2880+8*960)*2,"cushion and sound");
        double left[2]{}, right = 0, all = 0;
        for (size_t i = 2880+2880; i < 2880+8*960; ++i) {
            const double v = heard[i*2];
            left[0] += v*std::cos(double(i)*440*6.283185307/48000); left[1] += v*std::sin(double(i)*440*6.283185307/48000);
            all += v*v; right = std::max(right,std::abs(double(heard[i*2+1])));
        }
        const double count = 5*960, part = 2*(left[0]*left[0]+left[1]*left[1])/count/all;
        check(part > .98 && right < 600 && std::abs(std::sqrt(2*all/count)-9000) < 900,"tone on the left");
        for (const Data& bad : {Data{9,0},Data{1,5,1},Data{1,0},Data{1,3,255,255,255},Data{255,255,255,255,255,255,255,255}}) {
            auto other = make();
            other.start({reinterpret_cast<const uint8_t*>(setup.data()),setup.size()});
            bool stopped = false;
            try { other.draw(bad,b); } catch (const std::runtime_error&) { stopped = true; }
            check(stopped,"broken sound");
        }
        opus_encoder_destroy(coder);
    }
    std::cout << "PASS sound beside a scene, alone and broken\n";

    // Through the terminal, with the RBI engine still behind it.
    std::ifstream in("build/mesh-scene.txt",std::ios::binary);
    std::vector<std::string> wire;
    for (std::string s; std::getline(in,s);) wire.push_back(std::move(s));
    check(wire.size() == 9,"wire fixture");
    std::ifstream engine("build/rbi-cases.txt",std::ios::binary);
    std::string setup, first;
    check(bool(std::getline(engine,setup)) && bool(std::getline(engine,first)),"run node tests/rbi-cases.mjs");
    std::string reply;
    Terminal t({},[&](std::string_view s) { reply += s; });
    t.setRbi(rbi::withScenes(rbi::decoder(contents("rbi/engine.js"))));
    Frame f;
    auto feed = [&](std::string_view s) { reply.clear(); t.feed(s); t.snapshot(f); };
    const std::string ack = "\033_RBI1;A;7;0\033\\", nack = "\033_RBI1;N;7;";
    feed("\033[>q");
    check(reply.find(" SCENE1\033") != reply.npos,"advertised");
    feed(wire[0]);
    check(reply == ack,"scene setup");
    for (int i = 1; i <= 4; ++i) {
        feed(wire[i]);
        check(reply.empty() && f.images.size() == 1 && f.images[0]->w == 640 && f.images[0]->h == 480 &&
              f.images[0]->pixels.size() == 307200 && int(f.images[0]->rbi->sequence) == i,"scene frame");
    }
    feed(wire[5]); check(reply.starts_with(nack),"unknown version");
    feed(wire[6]); check(reply.starts_with(nack),"unsupported size");
    feed(wire[0]+wire[1]+wire[7]); check(reply.find(nack+"1\033") != reply.npos,"broken frame asks for a reset");
    feed(wire[2]); check(reply.starts_with(nack),"no frames until then");
    feed(wire[0]+wire[1]); check(reply == ack && f.images[0]->rbi->sequence == 1,"recovered");
    feed(setup+first); check(f.images.size() == 1 && f.images[0]->w != 640,"RBI engine after a scene");
    feed(wire[0]+wire[1]); check(f.images[0]->w == 640,"scene after the RBI engine");
    const auto half = f.images[0]->pixels;
    feed(wire[8]+wire[1]); check(reply == ack && f.images[0]->pixels.size() == 307200 && f.images[0]->pixels != half,"640 by 480 scene");
    std::cout << "PASS negotiation, framing, recovery and switching between engines\n";
} catch (const std::exception& e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
