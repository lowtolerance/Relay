// Hidden Win32 integration check driven by rbi-window.mjs. Compile with the
// same objects and resources as tests/window.cpp. Never use a real profile.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <iostream>
#include <zlib.h>

static HRESULT rbiTestFolder(HWND, int, HANDLE, DWORD, LPWSTR out) {
    auto n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW rbiTestFolder
#include "../src/main.cpp"
#undef SHGetFolderPathW

int main(int argc, char **argv) try {
    using namespace relay;
    if (argc != 2) return 2;
    Board target;
    target.host = L"127.0.0.1";
    target.setProtocol(Board::Telnet);
    target.port = std::stoi(argv[1]);
    check(target.valid() && target.port >= 1024, "loopback fixture port");
    check(std::filesystem::is_empty(std::filesystem::current_path()), "need an empty temporary profile");
    check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM");
    struct Com { ~Com() { CoUninitialize(); } } com;
    auto mod = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = mod;
    wc.lpfnWndProc = wndProc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Relay.Native";
    check(RegisterClassW(&wc), "window class");
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc), "surface class");
    App app;
    auto win = CreateWindowExW(WS_EX_NOACTIVATE, L"Relay.Native", L"Relay RBI test",
                               WS_POPUP | WS_CLIPCHILDREN, 0, 0, 960, 640, nullptr, nullptr, mod, &app);
    check(win && app.surface && !IsWindowVisible(win), "hidden native window");
    check(!resource(ID_RBI).empty() && !app.desk.failed, "bundled engines");
    // Each source pixel covers a whole square of pixels at every desktop DPI.
    app.zoom = 8;
    const int scale = std::clamp(MulDiv(app.zoom, GetDpiForWindow(win), 96), 5, 48);
    const int width = 96 * scale, height = 64 * scale;
    check(SetWindowPos(win, nullptr, 0, 0, width, height + app.bar,
                       SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE), "size hidden window");
    app.directory.current = target;
    app.audio.enabled = true;
    app.bell = false;
    app.start(false);
    check(app.link && app.size.cols == 96 && app.size.rows == 32 &&
          app.size.cw == scale && app.size.ch == 2 * scale, "call grid");
    auto until = [&](auto ready, const char *failure) {
        auto deadline = GetTickCount64() + 8000;
        while (!ready()) {
            check(app.link && GetTickCount64() < deadline, failure);
            app.waitUI(10);
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                check(msg.message != WM_QUIT, "unexpected window teardown");
                DispatchMessageW(&msg);
            }
        }
    };

    // The SentinelX service session may lack a Direct3D swap chain.
    // Check the normal surface and a separate offscreen D3D11 target.
    Renderer offscreen(app.surface,true);
    std::cout << "Window " << bytes(app.renderer->name()) << " / " << bytes(offscreen.name()) << std::endl;
    uint64_t submitted = 0;
    std::vector<uint32_t> pixels;
    for (unsigned seq = 1; seq <= 16; ++seq) {
        until([&] {
            auto &v = app.visible;
            return app.live && v.images.size() == 1 && v.images[0]->rbi && v.images[0]->rbi->sequence == seq;
        }, "RBI frame not delivered to the window");
        const auto &im = *app.visible.images.front();
        check(im.rbi->session == 1 && im.rbi->snapshot == (seq == 1) &&
              im.rbi->state == std::vector<uint8_t>{uint8_t(seq)}, "state and image pairing");
        check(!app.visible.cursor && !im.x && !im.y && im.cols == 96 && im.rows == 32 &&
              im.w == 96 && im.h == 64 && im.pixels.size() == 96 * 64, "scene coverage");
        check(app.sessionInfo().find(L"RBI1 sequence " + std::to_wstring(seq)) != std::wstring::npos,
              "RBI diagnostics");
        app.paint();
        check(app.renderer->capture(app.visible, app.size.cw, app.size.ch, pixels), "Win32 capture");
        check(pixels.size()==size_t(width)*height, "Win32 dimensions");
        std::vector<uint32_t> d3d;
        check(offscreen.capture(app.visible, app.size.cw, app.size.ch, d3d) &&
              offscreen.name().starts_with(L"D3D11"), "offscreen Direct3D capture");
        check(d3d == pixels, "offscreen and window pixels differ");
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x)
                check(pixels[size_t(y) * width + x] == im.pixels[(y / scale) * 96 + x / scale],
                      "incorrect rendered pixel");
        check(app.audioCommands == seq && !app.audio.audible && !app.audio.peak, "silent PCM handoff");
        if (seq == 8) {
            until([&] { return app.audio.submitted || app.audio.failed; }, "silent waveOut timeout");
            if (app.audio.failed) std::cout << "SKIP waveOut device unavailable in this session" << std::endl;
            else check(app.audio.submitted != 0, "waveOut submission");
            app.command(AudioOn); // Mute through the application's normal menu action.
            check(!app.audio.enabled, "mute");
            submitted = app.audio.submitted;
        } else if (seq > 8) {
            check(app.audio.submitted == submitted, "PCM submitted after mute");
        }
        auto sum = crc32(0, reinterpret_cast<const Bytef *>(im.pixels.data()), uInt(im.pixels.size() * 4));
        app.report("SEEN;" + std::to_string(seq) + ";" + std::to_string(sum) + "!");
    }
    until([&] {
        return app.visible.images.empty() && contents(app.visible).find(L"RBI-END") != std::wstring::npos;
    }, "return to text after RBI end");
    check(!IsWindowVisible(win) && !app.audio.audible && !app.audio.peak, "hidden and silent");
    app.report("END!");
    until([&] { return !app.link; }, "loopback teardown");
    std::cout << "PASS RBI Win32 App, Telnet, " << bytes(app.renderer->name()) << " " << width << "x"
              << height << " x 16 frames, " << submitted << " silent waveOut writes, mute and text return\n";
    DestroyWindow(win);
    return 0;
} catch (const std::exception &e) {
    std::cerr << "RBI Win32: " << e.what() << '\n';
    return 1;
}
