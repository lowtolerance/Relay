// RGB555 surface repair. All prediction and range state is local to one edit.
// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <stdexcept>
#include <vector>

namespace relay::rbi {
namespace rgb15_detail {
using Bytes = std::span<const std::uint8_t>;
using Pixels = std::vector<std::uint16_t>;

inline void require(bool valid) {
    if (!valid) throw std::invalid_argument("Invalid RGB15 surface repair");
}

inline std::uint32_t word(Bytes b) {
    return b[0] | (std::uint32_t(b[1]) << 8) | (std::uint32_t(b[2]) << 16) | (std::uint32_t(b[3]) << 24);
}

inline Pixels unpack(Bytes b) {
    Pixels out(b.size() / 2);
    for (std::size_t i = 0; i < out.size(); ++i)
        out[i] = static_cast<std::uint16_t>(b[2*i] | (b[2*i+1] << 8));
    return out;
}

inline std::uint32_t signature(const Pixels& pixels, std::uint32_t width, std::uint32_t height) {
    constexpr std::uint32_t prime = 0x01000193u;
    auto hash = ((0x811c9dc5u ^ width) * prime ^ height) * prime;
    for (auto p : pixels) {
        require(p < 0x8000);
        hash = (hash ^ p) * prime;
    }
    return hash;
}

class Reader {
    Bytes bytes;
    std::array<std::uint16_t, 4096> model;
    std::uint32_t range = 0xffffffffu, code = 0;

public:
    explicit Reader(Bytes input) : bytes(input) {
        require(bytes.size() >= 5 && bytes[0] == 0);
        for (int i = 1; i <= 4; ++i) code = (code << 8) | bytes[i];
        require(code < range);
        bytes = bytes.subspan(5);
        model.fill(2048);
    }

    int bit(int ctx) {
        auto& p = model[ctx];
        const auto split = (range >> 12) * p;
        const bool one = code >= split;
        if (one) {
            code -= split;
            range -= split;
            p = static_cast<std::uint16_t>(p - (p >> 4));
        } else {
            range = split;
            p = static_cast<std::uint16_t>(p + ((4096 - p) >> 4));
        }
        while (range < 0x1000000u) {
            require(!bytes.empty());
            range <<= 8;
            code = (code << 8) | bytes.front();
            bytes = bytes.subspan(1);
        }
        return one;
    }

    int channel(int ctx, int guess) {
        const int base = ctx * 64;
        if (!bit(base)) return guess & 31;
        if (!bit(base + 1)) return (guess + (bit(base + 2) ? -1 : 1)) & 31;
        int node = 1;
        for (int i = 0; i < 5; ++i) node = node * 2 + bit(base + 3 + node);
        const int v = node - 32;
        return (guess + ((v >> 1) ^ -(v & 1))) & 31;
    }

    void finish() const { require(code == 0 && bytes.empty()); }
};

inline int edge(int l, int t, int c) {
    if (c >= l && c >= t) return l < t ? l : t;
    if (c <= l && c <= t) return l > t ? l : t;
    return l + t - c;
}

inline int residual(Reader& io, int l, int t, int c) {
    const int lg = (l >> 5) & 31, tg = (t >> 5) & 31, cg = (c >> 5) & 31;
    const int gradient = std::abs(lg - cg) + std::abs(tg - cg);
    const int activity = t == l ? (c == l ? 0 : 1) :
        gradient == 0 ? 2 : gradient == 1 ? 3 : gradient <= 3 ? 4 :
        gradient <= 7 ? 5 : gradient <= 15 ? 6 : 7;
    const int pg = edge(lg, tg, cg);
    const int g = io.channel(1 + activity, pg);
    const int chroma = activity * 3 + (g == pg ? 0 : std::abs(g - pg) <= 2 ? 1 : 2);
    const int r = io.channel(9 + chroma, g + edge((l & 31) - lg, (t & 31) - tg, (c & 31) - cg));
    const int b = io.channel(33 + chroma, g + edge((l >> 10) - lg, (t >> 10) - tg, (c >> 10) - cg));
    return r | (g << 5) | (b << 10);
}

inline Pixels raster(Bytes encoded, const Pixels& prev, int w, int h) {
    Reader io(encoded);
    Pixels pixels(prev.size());
    for (int y = 0, i = 0; y < h; ++y) {
        int l = 0, c = 0, copied = 1, last = 0;
        for (int x = 0; x < w; ++x, ++i) {
            const int p = prev[i], t = y ? pixels[i - w] : 0;
            const int ctx = copied | ((y && prev[i-w] == t) << 1) |
                ((p == l) << 2) | ((p == t) << 3) | ((t == l) << 4);
            copied = io.bit(ctx);
            int color = p, source = 0;
            if (!copied) {
                const int eq = 3712 + ((t == l) << 3) + ((l == c) << 2) + ((t == c) << 1) + (p == c);
                // A negative sentinel marks neighbors outside the surface.
                const int candidates[] = {0, l, t, c, x >= 2 ? pixels[i-2] : -1,
                    y >= 2 ? pixels[i-2*w] : -1, x >= 4 ? pixels[i-4] : -1,
                    y >= 4 ? pixels[i-4*w] : -1, y && x+1 < w ? pixels[i-w+1] : -1};
                for (source = 1; source <= 8; ++source) {
                    const int v = candidates[source];
                    if (v < 0 || v == p || (source > 1 && v == l) ||
                        (source > 2 && v == t) || (source > 3 && v == c)) continue;
                    if (io.bit(eq + 32*source + (source == last ? 16 : 0))) {
                        color = v;
                        break;
                    }
                }
                if (source > 8) color = residual(io, l, t, c);
            }
            last = source;
            pixels[i] = static_cast<std::uint16_t>(color);
            c = t;
            l = color;
        }
    }
    io.finish();
    return pixels;
}
} // namespace rgb15_detail

inline std::vector<std::uint16_t> decodeRgb15(std::span<const std::uint8_t> prev,
        std::span<const std::uint8_t> packet, std::uint32_t width, std::uint32_t height) {
    using namespace rgb15_detail;
    const auto area = std::uint64_t(width) * height;
    require(area && area <= (1u << 18) && prev.size() == 2 * area);
    require(packet.size() >= 9 && packet.size() <= 9 + prev.size());
    const auto mode = packet[0];
    auto data = packet.subspan(9);
    require((mode == 0 && data.empty()) || (mode == 1 && data.size() == prev.size()) ||
            (mode == 2 && data.size() >= 5) || (mode == 3 && data.size() >= 7) ||
            (mode == 4 && data.size() == 2));
    auto pixels = unpack(prev);
    require(signature(pixels, width, height) == word(packet.subspan(1)));
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    if (mode == 1) pixels = unpack(data);
    if (mode == 3 || mode == 4) {
        const int dx = (data[0] ^ 128) - 128, dy = (data[1] ^ 128) - 128;
        require((dx || dy) && std::abs(dx) <= 16 && std::abs(dy) <= 16 &&
                std::abs(dx) < w && std::abs(dy) < h);
        const auto base = pixels;
        for (int y = dy < 0 ? -dy : 0; y < h && y + dy < h; ++y)
            for (int x = dx < 0 ? -dx : 0; x < w && x + dx < w; ++x)
                pixels[y*w + x] = base[(y+dy)*w + x+dx];
        data = data.subspan(2);
    }
    if (mode == 2 || mode == 3) pixels = raster(data, pixels, w, h);
    require(signature(pixels, width, height) == word(packet.subspan(5)));
    return pixels;
}
} // namespace relay::rbi
