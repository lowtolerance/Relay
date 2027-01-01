# Relay IDX1 decoder regression tests

Run from the repository root on Linux with a C++20 compiler and zlib development headers.

```sh
mkdir -p build
g++ -std=c++20 -O2 -Wall -Wextra tests/indexed.cpp src/terminal.cpp -lz -o build/test-indexed
build/test-indexed
```

The suite synthesizes TAF graphics packets directly and feeds the actual terminal decoder. It verifies all 64,000 expanded pixels, signed motion offsets, residuals, raw edge tiles, palette updates and sequence rollover. Invalid lengths, bounds, stale sequences and compressed payload errors must leave the accepted image unchanged. Deletion, resize, clear, reset or an ordinary RGB replacement must retire its reference. A subsequent keyframe must recover. No server, game assets or network access are needed.
