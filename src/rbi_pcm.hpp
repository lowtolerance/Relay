#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace relay {
// The reader and waveOut worker share this queue under AudioPlayer's lock.
// Store device-rate stereo frames so the latency bound is independent of the
// scene. Bursts displace the oldest audio instead of stalling the reader.
class RbiPcm {
  public:
    static constexpr int outputRate = 44100;
    static constexpr size_t capacity = outputRate * 120 / 1000;

    size_t size() const { return used; }
    void clear() {
        first = used = 0;
        rate = channels = phase = 0;
        previous = {};
    }

    // count denotes individual interleaved samples. Accept at most a second
    // per call and validate the entire format before touching the old queue.
    bool push(const int16_t *samples, size_t count, int hz, int sides) {
        if (!samples || !count || hz < 4000 || hz > 192000 || (sides != 1 && sides != 2) ||
            count % sides || count / sides > size_t(hz))
            return false;
        if (rate != hz || channels != sides) {
            clear();
            rate = hz;
            channels = sides;
            previous = {samples[0], samples[sides - 1]};
            phase = hz;
        }
        // Each input frame spans outputRate ticks. The next output is due
        // every 'rate' ticks. Carry the remainder and the last source frame
        // across packets, even when the output queue drained in between.
        for (size_t i = 0; i < count; i += sides) {
            Stereo current{samples[i], samples[i + sides - 1]};
            while (phase <= outputRate) {
                auto interpolate = [&](int a, int b) {
                    return int16_t((a * (outputRate - phase) + b * phase) / outputRate);
                };
                frames[(first + used) % capacity] = {interpolate(previous.left, current.left),
                                                    interpolate(previous.right, current.right)};
                if (used == capacity)
                    first = (first + 1) % capacity;
                else
                    ++used;
                phase += rate;
            }
            phase -= outputRate;
            previous = current;
        }
        return true;
    }

    // Add to the existing synth output, preserving any tail on underrun.
    size_t mix(int16_t *stereo, size_t maxFrames) {
        const size_t n = std::min(used, maxFrames);
        for (size_t i = 0; i < n; ++i) {
            const auto &frame = frames[first];
            first = (first + 1) % capacity;
            stereo[2 * i] = int16_t(std::clamp(int(stereo[2 * i]) + frame.left, -32768, 32767));
            stereo[2 * i + 1] = int16_t(std::clamp(int(stereo[2 * i + 1]) + frame.right, -32768, 32767));
        }
        used -= n;
        return n;
    }

  private:
    struct Stereo { int16_t left, right; };
    std::array<Stereo, capacity> frames{};
    Stereo previous{};
    size_t first = 0, used = 0;
    int rate = 0, channels = 0, phase = 0;
};
} // namespace relay
