#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "model.hpp"

namespace relay {
// Own and use on the window thread only. Frames can be prepared off thread.
class Renderer {
    struct Impl;
    std::unique_ptr<Impl> impl;
public:
    explicit Renderer(HWND hwnd, bool offscreen=false);
    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Call on WM_SIZE and before reusing a surface for a different session.
    void resize();
    // 0 system, 1 VGA, 2 EGA, 3 C64, 4 Amiga, 5 Atari ST.
    // CRT flags: 1 scanlines, 2 bloom, 4 persistence.
    void style(int font, unsigned crt);
    bool fading() const;
    bool draw(const Frame&, int cellWidth, int cellHeight, bool vsync);
    // Draw and read only Relay's terminal pixels into a top-down BGRA buffer.
    // The capture is synchronous, on demand, with no display presentation.
    bool capture(const Frame&, int cellWidth, int cellHeight, std::vector<uint32_t>& pixels);
    bool deferred() const;
    std::wstring name() const;
    uint32_t readPixel(int x, int y); // Offscreen diagnostic only, synchronizes GPU.
};
} // namespace relay
