#pragma once
#include "rbi.hpp"
#include "rgb15.hpp"
#include <quickjs.h>
#include <zlib.h>
#include <opus/opus.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace relay::rbi {
class Runtime final : public Decoder {
    using Clock = std::chrono::steady_clock;
    static constexpr size_t limit = 4u << 20;
    std::string code;
    Audio audio;
    JSRuntime* rt{};
    JSContext* ctx{};
    Clock::time_point deadline;
    uint32_t info[4]{};
    struct Value {
        JSContext* ctx;
        JSValue v;
        ~Value() { JS_FreeValue(ctx, v); }
    };
    // The draft keeps rolling stream and clip packet histories separate.
    struct Channel {
        OpusDecoder* decoder{};
        int channels{}, rate{};
        void clear() noexcept {
            if (decoder) opus_decoder_destroy(decoder);
            decoder = nullptr;
        }
    } stream, clips;
    int opusCalls{};
    static JSValue repairSurface(JSContext* ctx, JSValueConst, int argc, JSValueConst* args) {
        int32_t w{}, h{};
        if (argc != 4 || JS_ToInt32(ctx,&w,args[2]) || JS_ToInt32(ctx,&h,args[3]) || w <= 0 || h <= 0)
            return JS_ThrowTypeError(ctx,"RGB15 dimensions");
        size_t baseSize{}, size{};
        auto* base = JS_GetArrayBuffer(ctx,&baseSize,args[0]);
        if (!base) return JS_EXCEPTION;
        auto* bytes = JS_GetArrayBuffer(ctx,&size,args[1]);
        if (!bytes) return JS_EXCEPTION;
        try {
            auto result = decodeRgb15({base,baseSize},{bytes,size},uint32_t(w),uint32_t(h));
            return JS_NewArrayBufferCopy(ctx,reinterpret_cast<const uint8_t*>(result.data()),
                                         result.size()*sizeof(uint16_t));
        } catch (const std::bad_alloc&) {
            return JS_ThrowOutOfMemory(ctx);
        } catch (...) {
            return JS_ThrowRangeError(ctx,"Invalid RGB15 repair");
        }
    }
    static JSValue decodeOpus(JSContext* ctx, JSValueConst, int argc, JSValueConst* args) {
        auto* self = static_cast<Runtime*>(JS_GetContextOpaque(ctx));
        int32_t channels{}, hz{};
        if (argc != 4 || !self || ++self->opusCalls > 64 ||
            JS_ToInt32(ctx,&channels,args[1]) || JS_ToInt32(ctx,&hz,args[2]) ||
            (channels != 1 && channels != 2) || !JS_IsBool(args[3]) ||
            (hz != 8000 && hz != 12000 && hz != 16000 && hz != 24000 && hz != 48000))
            return JS_ThrowTypeError(ctx,"RBI Opus parameters");
        size_t n = 0;
        auto* p = JS_GetArrayBuffer(ctx,&n,args[0]);
        if (!p || !n || n > 8192) return JS_ThrowTypeError(ctx,"RBI Opus size");
        auto& channel = JS_ToBool(ctx,args[3]) ? self->clips : self->stream;
        if (!channel.decoder) {
            int error{};
            channel.decoder = opus_decoder_create(hz,channels,&error);
            if (!channel.decoder) return JS_ThrowInternalError(ctx,"RBI Opus initialization");
            channel.channels = channels;
            channel.rate = hz;
        }
        if (channel.channels != channels || channel.rate != hz)
            return JS_ThrowRangeError(ctx,"RBI Opus format changed");
        try {
            const int frames = hz * 120 / 1000;
            std::vector<opus_int16> pcm(size_t(frames)*channels);
            int count = opus_decode(channel.decoder,p,opus_int32(n),pcm.data(),frames,0);
            if (count <= 0) return JS_ThrowRangeError(ctx,"RBI Opus packet");
            return JS_NewArrayBufferCopy(ctx,reinterpret_cast<uint8_t*>(pcm.data()),size_t(count)*channels*2);
        } catch (...) { return JS_ThrowOutOfMemory(ctx); }
    }
    static JSValue inflatePacket(JSContext* ctx, JSValueConst, int argc, JSValueConst* args) {
        if (argc != 2) return JS_ThrowTypeError(ctx, "RBI inflate arguments");
        size_t length = 0, history = 0;
        auto* src = JS_GetArrayBuffer(ctx, &length, args[0]);
        auto* dict = JS_GetArrayBuffer(ctx, &history, args[1]);
        if (!src || !length || length > limit || history > 32768 || (history && !dict))
            return JS_ThrowRangeError(ctx, "RBI inflate size");
        try {
            z_stream z{};
            z.next_in = src;
            z.avail_in = uInt(length);
            if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return JS_ThrowOutOfMemory(ctx);
            struct Close { z_stream* z; ~Close() { inflateEnd(z); } } close{&z};
            if (history && inflateSetDictionary(&z, dict, uInt(history)) != Z_OK)
                return JS_ThrowTypeError(ctx, "RBI dictionary");
            std::vector<uint8_t> bytes(8192);
            while (true) {
                z.next_out = bytes.data() + z.total_out;
                z.avail_out = uInt(bytes.size() - z.total_out);
                auto status = inflate(&z, Z_NO_FLUSH);
                if (status == Z_STREAM_END && !z.avail_in && z.total_out <= limit)
                    return JS_NewArrayBufferCopy(ctx, bytes.data(), z.total_out);
                if (status != Z_OK || z.avail_out || bytes.size() >= limit+1)
                    return JS_ThrowRangeError(ctx, "RBI invalid compressed packet");
                bytes.resize(std::min(limit+1, 2*bytes.size()));
            }
        } catch (...) { return JS_ThrowOutOfMemory(ctx); }
    }
    void check(JSValueConst v) {
        if (!JS_IsException(v)) return;
        Value e{ctx, JS_GetException(ctx)};
        auto* reason = JS_ToCString(ctx, e.v);
        std::string msg = reason ? reason : "RBI runtime failure";
        if (reason) JS_FreeCString(ctx, reason);
        throw std::runtime_error(msg);
    }
    JSValue invoke(const char* name, JSValue arg) {
        Value input{ctx, arg};
        check(arg);
        Value global{ctx, JS_GetGlobalObject(ctx)};
        Value fn{ctx, JS_GetPropertyStr(ctx, global.v, name)};
        auto v = JS_Call(ctx, fn.v, JS_UNDEFINED, 1, &input.v);
        check(v);
        return v;
    }
public:
    Runtime(std::string_view js, Audio sink) : code(js), audio(std::move(sink)) {}
    Runtime(const Runtime&) = delete;
    ~Runtime() override { close(); }
    void close() noexcept {
        stream.clear(); clips.clear();
        if (ctx) JS_FreeContext(ctx);
        if (rt) JS_FreeRuntime(rt);
        ctx = nullptr; rt = nullptr;
    }
    void reset() noexcept override {
        close();
        if (audio) { try { audio(nullptr, 0, 0, 0); } catch (...) {} }
    }
    void start(Bytes json) override {
        close();
        if (code.empty() || json.empty() || json.size() > limit) throw std::runtime_error("RBI setup");
        rt = JS_NewRuntime();
        if (!rt) throw std::bad_alloc();
        JS_SetMemoryLimit(rt, 64u << 20);
        JS_SetMaxStackSize(rt, 512u << 10);
        deadline = Clock::now() + std::chrono::milliseconds(750);
        JS_SetInterruptHandler(rt, [](JSRuntime*, void* p) -> int {
            return Clock::now() > static_cast<Runtime*>(p)->deadline;
        }, this);
        ctx = JS_NewContext(rt);
        if (!ctx) throw std::bad_alloc();
        Value global{ctx, JS_GetGlobalObject(ctx)};
        JS_SetContextOpaque(ctx,this);
        if (JS_SetPropertyStr(ctx, global.v, "repairSurface", JS_NewCFunction(ctx, repairSurface, "repairSurface", 4)) < 0)
            throw std::bad_alloc();
        if (JS_SetPropertyStr(ctx, global.v, "decodeOpus", JS_NewCFunction(ctx, decodeOpus, "decodeOpus", 4)) < 0)
            throw std::bad_alloc();
        if (JS_SetPropertyStr(ctx, global.v, "inflateRaw", JS_NewCFunction(ctx, inflatePacket, "inflateRaw", 2)) < 0)
            throw std::bad_alloc();
        // Only the reviewed local bundle is code. Setup and frames are data.
        Value init{ctx, JS_Eval(ctx, code.c_str(), code.size(), "rbi.js", JS_EVAL_TYPE_GLOBAL)};
        check(init.v);
        Value result{ctx, invoke("rbiInit", JS_NewStringLen(ctx, reinterpret_cast<const char*>(json.data()), json.size()))};
        size_t size = 0;
        auto* p = JS_GetArrayBuffer(ctx, &size, result.v);
        if (!p || size != sizeof info) throw std::runtime_error("RBI metadata");
        std::memcpy(info, p, size);
        auto [w,h,rate,channels] = info;
        if (!w || !h || w > 2048 || h > 2048 || w*h > 524288 || channels > 2 ||
            (channels ? rate < 8000 || rate > 192000 : rate != 0)) throw std::runtime_error("RBI dimensions");
    }
    void draw(Bytes packet, Image& image) override {
        if (!ctx || packet.size() < 2 || packet.size() > limit) throw std::runtime_error("RBI frame");
        opusCalls = 0;
        JS_UpdateStackTop(rt);
        deadline = Clock::now() + std::chrono::milliseconds(200);
        Value out{ctx, invoke("rbiFrame", JS_NewArrayBufferCopy(ctx, packet.data(), packet.size()))};
        auto [w,h,rate,channels] = info;
        const size_t rgb = size_t(w)*h*4;
        size_t size = 0;
        auto* data = JS_GetArrayBuffer(ctx, &size, out.v);
        if (!data || size < rgb || size > rgb + 131072 ||
            (channels ? (size-rgb) % (2*channels) : size-rgb)) throw std::runtime_error("RBI output");
        image.w = int(w); image.h = int(h);
        image.pixels.resize(w*h);
        std::memcpy(image.pixels.data(), data, rgb);
        for (auto& c : image.pixels) c |= 0xff000000u;
        if (size > rgb && audio) {
            std::vector<int16_t> samples((size-rgb)/2);
            std::memcpy(samples.data(), data+rgb, size-rgb);
            audio(samples.data(), samples.size(), int(rate), int(channels));
        }
    }
};
inline std::unique_ptr<Decoder> decoder(std::string_view code, Audio sink = {}) {
    return code.empty() ? nullptr : std::make_unique<Runtime>(code, std::move(sink));
}
}
