#pragma once
// Native host for the bundled, trusted TAF view. Neither downloaded scripts
// nor received terminal bytes are evaluated by QuickJS.
#include "model.hpp"
#include <quickjs.h>
#include <chrono>
#include <stdexcept>
#include <cstring>
#include <algorithm>
#include <optional>

namespace relay::desk {
struct Region {
    int id, x, y, right, bottom;
};
class Engine {
    JSRuntime *rt{};
    JSContext *ctx{};
    std::chrono::steady_clock::time_point deadline;
    struct Value {
        JSContext *ctx;
        JSValue value;
        ~Value() { JS_FreeValue(ctx, value); }
    };
    std::vector<std::shared_ptr<const Image>> scenes;
    void check(JSValueConst result) {
        if (!JS_IsException(result))
            return;
        Value error{ctx, JS_GetException(ctx)};
        const char *what = JS_ToCString(ctx, error.value);
        std::string detail = what ? what : "TAF view failed";
        if (what)
            JS_FreeCString(ctx, what);
        throw std::runtime_error(detail);
    }
    std::vector<uint32_t> call(const char *method, int argc, JSValue *args) {
        deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1250);
        Value global{ctx, JS_GetGlobalObject(ctx)};
        Value fn{ctx, JS_GetPropertyStr(ctx, global.value, method)};
        Value out{ctx, JS_Call(ctx, fn.value, JS_UNDEFINED, argc, args)};
        check(out.value);
        size_t size = 0;
        auto p = JS_GetArrayBuffer(ctx, &size, out.value);
        if (!p || size % 4 || size > 8 * 1024 * 1024)
            throw std::runtime_error("Invalid TAF output size");
        std::vector<uint32_t> data(size / 4);
        memcpy(data.data(), p, size);
        return data;
    }
    std::shared_ptr<const Image> skyline(int cols, int rows) {
        for (auto &i : scenes)
            if (i->cols == cols && i->rows == rows)
                return i;
        auto image = std::make_shared<Image>();
        image->id = 0x726c7900;
        image->w = cols * 4;
        image->h = rows * 8;
        image->cols = cols;
        image->rows = rows;
        JSValue args[] = {JS_NewInt32(ctx, cols), JS_NewInt32(ctx, rows)};
        image->pixels = call("horizon", 2, args);
        if (image->pixels.size() != size_t(image->w * image->h))
            throw std::runtime_error("TAF artwork");
        if (scenes.size() == 6)
            scenes.erase(scenes.begin());
        scenes.push_back(image);
        return image;
    }
    void close() {
        if (ctx)
            JS_FreeContext(ctx);
        if (rt)
            JS_FreeRuntime(rt);
    }

  public:
    explicit Engine(std::string code) {
        if (code.empty())
            throw std::runtime_error("Missing TAF bundle");
        rt = JS_NewRuntime();
        if (!rt)
            throw std::bad_alloc();
        JS_SetMemoryLimit(rt, 64 * 1024 * 1024);
        JS_SetMaxStackSize(rt, 512 * 1024);
        JS_SetInterruptHandler(
            rt,
            [](JSRuntime *, void *p) -> int {
                return std::chrono::steady_clock::now() > static_cast<Engine *>(p)->deadline;
            },
            this);
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        try {
            ctx = JS_NewContext(rt);
            if (!ctx)
                throw std::bad_alloc();
            Value result{ctx, JS_Eval(ctx, code.c_str(), code.size(), "relay.js", JS_EVAL_TYPE_GLOBAL)};
            check(result.value);
        } catch (...) {
            close();
            throw;
        }
    }
    Engine(const Engine &) = delete;
    ~Engine() { close(); }
    std::pair<int,int> transition(int width, int kind, double progress) {
        JS_UpdateStackTop(rt);
        Value time{ctx, JS_NewFloat64(ctx,progress)};
        JSValue args[] = {JS_NewInt32(ctx,width), JS_NewInt32(ctx,kind), time.value};
        auto data = call("transitionStep", 3, args);
        if (data.size()!=2 || data[0]>unsigned(width) || data[1]>255)
            throw std::runtime_error("Invalid transition step");
        return {int(data[0]),int(data[1])};
    }
    void draw(const std::string &json, Frame &frame, std::vector<Region> &regions, uint64_t generation) {
        JS_UpdateStackTop(rt);
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        Value model{ctx, JS_ParseJSON(ctx, json.c_str(), json.size(), "model")};
        check(model.value);
        auto out = call("render", 1, &model.value);
        if (out.size() < 4 || !out[0] || !out[1] || out[0] > 512 || out[1] > 220 || out[2] % 5 ||
            out[3] > 10 || out[3] > out[1] || out.size() != 4ull + out[0] * out[1] * 4ull + out[2])
            throw std::runtime_error("Bad TAF cell frame");
        Frame next;
        next.cols = int(out[0]);
        next.rows = int(out[1]);
        next.cursor = false;
        next.revisions.assign(next.rows, generation);
        next.cells.resize(size_t(next.cols) * next.rows);
        size_t k = 4;
        for (auto &cell : next.cells) {
            cell = {char32_t(out[k]), out[k + 1], out[k + 2], uint16_t(out[k + 3])};
            k += 4;
        }
        if (out[3])
            next.images.push_back(skyline(next.cols, int(out[3])));
        regions.clear();
        while (k < out.size()) {
            if (out[k + 3] <= out[0] && out[k + 4] <= out[1])
                regions.push_back(
                    {int(out[k]), int(out[k + 1]), int(out[k + 2]), int(out[k + 3]), int(out[k + 4])});
            k += 5;
        }
        frame = std::move(next);
    }
};
} // namespace relay::desk
