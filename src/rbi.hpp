#pragma once
#include "model.hpp"
#include <span>

namespace relay::rbi {
using Bytes = std::span<const uint8_t>;
using Audio = std::function<void(const int16_t*, size_t, int, int)>;

// The parser has no JS dependency. Only terminals with a decoder advertise RBI1.
struct Decoder {
    virtual ~Decoder() = default;
    virtual void start(Bytes json) = 0;
    virtual void draw(Bytes packet, Image& target) = 0;
    virtual void reset() noexcept = 0;
};
}
