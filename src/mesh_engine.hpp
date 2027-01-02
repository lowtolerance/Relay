// SPDX-License-Identifier: MIT
// Copyright (c) 2026 lowtolerance
// Puts SCENE1, SCENE2 and SCENE3 behind the ordinary RBI1 framing. A setup that asks for a
// scene gets the native decoder here. Any other goes to the RBI engine.
#pragma once
#include "mesh_raster.hpp"
#include "scene3_raster.hpp"
#include <opus/opus.h>
// Windows headers make these two words vanish. They come back at the end, because those headers need them.
#pragma push_macro("near")
#pragma push_macro("far")
#undef near
#undef far

namespace relay::rbi {
class SceneEngine final : public Decoder {
    static constexpr auto patience = std::chrono::milliseconds(200); // as for the engine
    std::unique_ptr<Decoder> engine;
    std::unique_ptr<mesh3d::Scene> model;
    std::unique_ptr<mesh3d::Raster> raster;
    std::unique_ptr<mesh3::Scene> model3;
    std::unique_ptr<mesh3::Raster> raster3;
    // Opus pieces of 20 ms, always 48 kHz stereo.
    static constexpr int rate = 48000, piece = 960;
    struct Free { void operator()(OpusDecoder* d) const { opus_decoder_destroy(d); } };
    std::unique_ptr<OpusDecoder,Free> opus;
    Audio audio;
    using Clock = std::chrono::steady_clock;
    Clock::time_point since;
    bool changed = false;
    int64_t played = 0; // samples a side since then
    int64_t cushion = rate*60/1000;

    void clear() {
        raster.reset(); model.reset(); raster3.reset(); model3.reset(); opus.reset();
        changed = false; played = 0; cushion = rate*60/1000;
    }
    // Reads the pieces at the front of a packet and returns what follows.
    Bytes listen(Bytes packet) {
        mesh3d::Reader r(packet);
        const auto count = r.many(8);
        std::vector<int16_t> pcm(count*piece*2);
        for (size_t i = 0; i < count; ++i) {
            const auto b = r.bytes(r.count(1275));
            mesh3d::require(!b.empty() && opus_decode(opus.get(),b.data(),opus_int32(b.size()),pcm.data()+i*piece*2,piece,0) == piece);
        }
        if (count && audio) {
            // Start a little late, and again after running dry, so that
            // ordinary delays do not leave holes.
            const auto elapsed = [&] { return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-since).count()*rate/1000000; };
            if (!played || elapsed() > played) {
                if (played) cushion = std::min<int64_t>(cushion+rate/50,rate/10); // a rougher line needs more
                const std::vector<int16_t> quiet(cushion*2);
                audio(quiet.data(),quiet.size(),rate,2);
                since = Clock::now(); played = cushion;
            }
            audio(pcm.data(),pcm.size(),rate,2);
            // The player holds 120 ms and drops the oldest beyond that.
            played = std::min(played+int64_t(count)*piece,elapsed()+rate*120/1000);
        }
        const auto left = r.left();
        return left > 1 ? r.bytes(left) : Bytes{};
    }

    static const mesh3d::Json* wants(const mesh3d::Json& j) {
        const auto* setup = j.find("setup");
        return setup && setup->find("scene") ? setup : nullptr;
    }
public:
    // Pictures come out at this size, under RBI's limit of 524,288 pixels.
    // A scene counts in its own units: 320 by 240, or 640 by 480.
    static constexpr int width = 640, height = 480;
    SceneEngine(std::unique_ptr<Decoder> other, Audio sink) : engine(std::move(other)), audio(std::move(sink)) {}
    void reset() noexcept override {
        clear();
        engine->reset();
    }
    void start(Bytes json) override {
        clear();
        const std::string_view text(reinterpret_cast<const char*>(json.data()),json.size());
        // Scene setups are tiny. Engine setups hold palettes and artwork.
        if (json.size() > 512 || text.find("\"scene\"") == text.npos) return engine->start(json);
        engine->reset();
        const auto j = mesh3d::Json::parse(text);
        const auto* setup = wants(j);
        mesh3d::require(setup);
        const auto* version = setup->find("scene");
        const auto* size = setup->find("size");
        mesh3d::require(version->kind == mesh3d::Json::number && (version->n == 1 || version->n == 2 || version->n == 3) &&
                       size && size->kind == mesh3d::Json::list && size->items.size() == 2 &&
                       (size->items[0].n == width || size->items[0].n == width/2) &&
                       size->items[1].n*4 == size->items[0].n*3);
        mesh3d::require(version->n == 1 || size->items[0].n == width); // later versions are always full size
        const int scale = width/int(size->items[0].n);
        if (const auto* sound = setup->find("sound")) {
            mesh3d::require(sound->kind == mesh3d::Json::number && sound->n == 2);
            int error{};
            opus.reset(opus_decoder_create(rate,2,&error));
            if (!opus) throw std::bad_alloc();
        }
        const unsigned cores = std::thread::hardware_concurrency();
        if (version->n == 3) {
            auto canvas = std::make_unique<mesh3::Raster>(std::min(3u,cores > 1 ? cores-1 : 0u));
            model3 = std::make_unique<mesh3::Scene>();
            raster3 = std::move(canvas);
            return;
        }
        auto canvas = std::make_unique<mesh3d::Raster>(width/scale,height/scale,scale,std::min(3u,cores > 1 ? cores-1 : 0u));
        model = std::make_unique<mesh3d::Scene>(int(version->n));
        raster = std::move(canvas);
    }
    bool advance(Bytes packet) override {
        // Versions 1 and 2 can depend on the previous color buffer.
        if (!model3) return false;
        if (opus) packet = listen(packet);
        if (!packet.empty()) {
            model3->next(packet);
            changed = true;
        }
        return true;
    }
    void present(Image& image) override {
        // The scene itself is fine when only drawing it was slow, as when the computer stalls, so that gets two more chances.
        for (int i = 0; changed; ++i) {
            if (raster3->draw(*model3,Clock::now()+patience)) break;
            if (i == 2) throw std::runtime_error("Scene took too long");
        }
        changed = false;
        raster3->show(image);
    }
    void draw(Bytes packet, Image& image) override {
        if (advance(packet)) return present(image);
        if (!model) return engine->draw(packet,image);
        const auto deadline = Clock::now()+patience;
        if (opus) packet = listen(packet);
        if (!packet.empty()) model->next(packet);
        if (!packet.empty() && !raster->draw(*model,deadline)) throw std::runtime_error("Scene took too long");
        raster->show(model->gamma,image);
    }
};
inline std::unique_ptr<Decoder> withScenes(std::unique_ptr<Decoder> engine, Audio sink = {}) {
    return engine ? std::make_unique<SceneEngine>(std::move(engine),std::move(sink)) : nullptr;
}
}
#pragma pop_macro("far")
#pragma pop_macro("near")
