// g++ -std=c++20 -O2 tests/rbi_pcm.cpp -o build/rbi_pcm
#include "../src/rbi_pcm.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

using relay::RbiPcm;
using Samples = std::vector<int16_t>;

static void check(bool pass, const char *what) {
    if (!pass)
        throw std::runtime_error(what);
}

static Samples drain(RbiPcm &q) {
    Samples out(q.size() * 2);
    check(q.mix(out.data(), out.size() / 2) == out.size() / 2 && !q.size(), "drain");
    return out;
}

static void formatAndMix() {
    RbiPcm q;
    Samples in{-32768, 32767, 123, -456, 0, 17};
    check(q.push(in.data(), in.size(), 44100, 2), "stereo");
    auto expected = in;
    in.assign(in.size(), 0);
    check(drain(q) == expected, "device-rate copy, channel order and reader ownership");

    const int16_t mono[]{100, -100};
    check(q.push(mono, 2, 22050, 1), "mono");
    check(drain(q) == Samples{100, 100, 100, 100, 0, 0, -100, -100}, "linear interpolation");
    check(q.push(mono, 1, 22050, 1) && drain(q) == Samples{0, 0, 100, 100}, "carry across empty queue");
    q.clear();
    check(q.push(mono, 1, 22050, 1) && drain(q) == Samples(4, 100), "stop clears interpolation history");

    check(q.push(mono, 2, 44100, 1), "rate change");
    check(q.push(expected.data(), 4, 44100, 2), "channel change");
    Samples synth{-800, 800, 10, -10, 76, 78};
    check(q.mix(synth.data(), 3) == 2, "short final block");
    check(synth == Samples{-32768, 32767, 133, -466, 76, 78}, "saturation and untouched synth tail");
    check(!q.mix(synth.data(), 3), "underrun");

    check(q.push(mono, 2, 44100, 1), "good input");
    for (int r : {0, -1, 3999, 192001})
        check(!q.push(mono, 2, r, 1), "rate bounds");
    for (int c : {0, -1, 3})
        check(!q.push(mono, 2, 44100, c), "channel bounds");
    check(!q.push(nullptr, 2, 44100, 1) && !q.push(mono, 0, 44100, 1) &&
          !q.push(mono, 1, 44100, 2) && !q.push(mono, SIZE_MAX - 1, 44100, 2) &&
          !q.push(mono, 4001, 4000, 1), "invalid count");
    check(drain(q) == Samples{100, 100, -100, -100}, "invalid packets leave valid audio intact");
}

static void packetBoundaries() {
    for (int hz : {4000, 22050, 32000, 32768, 44100, 48000, 53267, 96000, 192000}) {
        const size_t count = size_t(hz) / 10;
        Samples data(count * 2);
        for (size_t i = 0; i < data.size(); ++i)
            data[i] = int16_t(int((i * 1171) % 65536) - 32768);
        RbiPcm batch, split;
        check(batch.push(data.data(), data.size(), hz, 2), "whole packet");
        Samples actual;
        for (size_t i = 0; i < count;) {
            size_t n = std::min(count - i, 1 + (i * 13) % 71);
            check(split.push(data.data() + 2 * i, 2 * n, hz, 2), "fragment");
            auto part = drain(split);
            actual.insert(actual.end(), part.begin(), part.end());
            i += n;
        }
        check(actual.size() == 2 * (count * RbiPcm::outputRate / hz), "fractional frame count");
        check(actual == drain(batch), "packet-independent phase");
    }
    RbiPcm q;
    std::array<int16_t, 800> data{};
    std::array<int16_t, 1024> out{};
    size_t total = 0;
    for (int i = 0; i < 3600; ++i) {
        check(q.push(data.data(), data.size(), 48000, 1), "60 fps source");
        total += q.mix(out.data(), 512);
        total += q.mix(out.data(), 512);
    }
    check(total == 60 * 44100 && !q.size(), "one minute without packet padding or clock drift");
}

static void overflowAndClear() {
    RbiPcm q;
    Samples burst(RbiPcm::capacity + 113);
    for (size_t i = 0; i < burst.size(); ++i)
        burst[i] = int16_t(i);
    check(q.push(burst.data(), burst.size(), 44100, 1) && q.size() == RbiPcm::capacity, "bounded backlog");
    auto out = drain(q);
    for (size_t i = 0; i < RbiPcm::capacity; ++i)
        check(out[2 * i] == burst[i + 113] && out[2 * i + 1] == burst[i + 113], "retain newest frames");
    check(q.push(burst.data(), burst.size(), 44100, 1), "requeue");
    q.clear();
    check(q.size() == 0 && !q.mix(out.data(), 512), "mute discards buffered audio");
}

int main() {
    formatAndMix();
    packetBoundaries();
    overflowAndClear();
    std::cout << "PASS RBI PCM queue, mixing, resampling, timing and reset\n";
}
