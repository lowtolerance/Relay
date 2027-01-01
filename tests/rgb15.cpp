// Native half of rgb15.mjs. The test driver supplies trusted vectors only.
#include "../src/rgb15.hpp"
#include <fstream>
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream input(argv[1], std::ios::binary);
    input.exceptions(std::ios::badbit | std::ios::failbit);
    auto number = [&]() {
        std::uint32_t v = 0;
        for (int i = 0; i < 32; i += 8) v |= std::uint32_t(input.get()) << i;
        return v;
    };
    auto bytes = [&]() {
        std::vector<std::uint8_t> b(number());
        if (!b.empty()) input.read(reinterpret_cast<char*>(b.data()), b.size());
        return b;
    };
    for (int n = 1; input.peek() != std::char_traits<char>::eof(); ++n) {
        const auto w = number(), h = number();
        const auto prev = bytes(), packet = bytes(), expected = bytes();
        try {
            const auto pixels = relay::rbi::decodeRgb15(prev, packet, w, h);
            bool equal = !expected.empty() && pixels.size()*2 == expected.size();
            for (std::size_t i = 0; equal && i < pixels.size(); ++i)
                equal = pixels[i] == (expected[2*i] | (expected[2*i+1] << 8));
            if (equal) continue;
        } catch (const std::invalid_argument&) {
            if (expected.empty()) continue;
        }
        std::cerr << "RGB15 mismatch at case " << n << '\n';
        return 1;
    }
}
