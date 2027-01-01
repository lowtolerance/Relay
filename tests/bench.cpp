#include "bench.hpp"
#include <fstream>
#include <iostream>
static std::string read(const char *name) {
    std::ifstream in(name, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}
int main() { std::cout << relay::parseBench(read("assets/grid.taf"), read("assets/bitmap.taf")); }
