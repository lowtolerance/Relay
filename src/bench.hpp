#pragma once
#include "terminal.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <stdexcept>
namespace relay {
using Timer = std::chrono::steady_clock;
inline void check(bool cond, const char *msg) {
    if (!cond)
        throw std::runtime_error(msg);
}
template <class F> std::string measure(std::string label, int count, F fn, size_t frameBytes = 0) {
    std::vector<double> costs;
    costs.reserve(count);
    for (int i = 0; i < 40; i++)
        fn(i);
    auto begin = Timer::now();
    for (int i = 0; i < count; i++) {
        auto start = Timer::now();
        fn(i);
        costs.push_back(std::chrono::duration<double, std::micro>(Timer::now() - start).count());
    }
    double sec = std::chrono::duration<double>(Timer::now() - begin).count();
    std::sort(costs.begin(), costs.end());
    std::ostringstream line;
    line << label << " n=" << count << " median=" << std::fixed << std::setprecision(2)
         << costs[count / 2] << "us p95=" << costs[static_cast<size_t>(.95 * count)]
         << "us p99=" << costs[static_cast<size_t>(.99 * count)] << "us";
    if (frameBytes)
        line << " bytes/frame=" << frameBytes
             << " MiB/s=" << (frameBytes * count / (1024. * 1024. * sec));
    line << '\n';
    return line.str();
}
inline std::string parseBench(std::string_view grid, std::string_view bitmap) {
    check(grid.size() > 10000 && bitmap.size() > 10000, "Missing reference streams");
    std::string result;
    for (auto packet : {grid, bitmap}) {
        Terminal vt({120, 40, 8, 16});
        Frame frame;
        bool pixels = packet.data() == bitmap.data();
        auto feed = [&](int) {
            for (size_t i = 0; i < packet.size(); i += 8192)
                vt.feed(packet.substr(i, 8192));
            vt.snapshot(frame);
        };
        feed(0);
        if (pixels) {
            check(frame.images.size() == 1 && frame.images[0]->w == 320 && frame.images[0]->h == 200 &&
                      frame.images[0]->pixels.size() == 64000,
                  "Kitty frame was not decoded");
            check(frame.images[0]->pixels[0] == 0xff000000 &&
                      frame.images[0]->pixels[319] != frame.images[0]->pixels[0],
                  "Kitty image has incorrect pixels");
        } else
            check(frame.cells[39 * 120].ch == U'R' && frame.cells[39 * 120 + 4].ch == U'Y',
                  "Grid was not decoded");
        result += measure(pixels ? "Kitty 320x200 decode + snapshot" : "ANSI 120x40 parse + snapshot",
                          600, feed, packet.size());
    }
    return result;
}
} // namespace relay
