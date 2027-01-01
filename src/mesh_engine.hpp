// Puts SCENE1 behind the ordinary RBI1 framing. A setup that asks for a
// scene gets the native decoder here. Any other goes to the RBI engine.
#pragma once
#include "mesh_raster.hpp"

namespace relay::rbi {
class SceneEngine final : public Decoder {
    static constexpr auto patience = std::chrono::milliseconds(200); // as for the engine
    std::unique_ptr<Decoder> engine;
    std::unique_ptr<mesh3d::Scene> model;
    std::unique_ptr<mesh3d::Raster> raster;

    static const mesh3d::Json* wants(const mesh3d::Json& j) {
        const auto* setup = j.find("setup");
        return setup && setup->find("scene") ? setup : nullptr;
    }
public:
    // Pictures come out at this size, under RBI's limit of 524,288 pixels.
    // A scene counts in its own units: 320 by 240, or 640 by 480.
    static constexpr int width = 640, height = 480;
    explicit SceneEngine(std::unique_ptr<Decoder> other) : engine(std::move(other)) {}
    void reset() noexcept override {
        raster.reset(); model.reset();
        engine->reset();
    }
    void start(Bytes json) override {
        raster.reset(); model.reset();
        const std::string_view text(reinterpret_cast<const char*>(json.data()),json.size());
        // Scene setups are tiny. Engine setups hold palettes and artwork.
        if (json.size() > 512 || text.find("\"scene\"") == text.npos) return engine->start(json);
        engine->reset();
        const auto j = mesh3d::Json::parse(text);
        const auto* setup = wants(j);
        mesh3d::require(setup);
        const auto* version = setup->find("scene");
        const auto* size = setup->find("size");
        mesh3d::require(version->kind == mesh3d::Json::number && version->n == 1 &&
                       size && size->kind == mesh3d::Json::list && size->items.size() == 2 &&
                       (size->items[0].n == width || size->items[0].n == width/2) &&
                       size->items[1].n*4 == size->items[0].n*3);
        const int scale = width/int(size->items[0].n);
        const unsigned cores = std::thread::hardware_concurrency();
        auto canvas = std::make_unique<mesh3d::Raster>(width/scale,height/scale,scale,std::min(3u,cores > 1 ? cores-1 : 0u));
        model = std::make_unique<mesh3d::Scene>();
        raster = std::move(canvas);
    }
    void draw(Bytes packet, Image& image) override {
        if (!model) return engine->draw(packet,image);
        const auto deadline = std::chrono::steady_clock::now()+patience;
        model->next(packet);
        if (!raster->draw(*model,deadline)) throw std::runtime_error("Scene took too long");
        raster->show(model->gamma,image);
    }
};
inline std::unique_ptr<Decoder> withScenes(std::unique_ptr<Decoder> engine) {
    return engine ? std::make_unique<SceneEngine>(std::move(engine)) : nullptr;
}
}
