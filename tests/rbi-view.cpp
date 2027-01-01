// Hidden Win32 selection and copy check driven by rbi-view.mjs. Compile with the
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
    auto win = CreateWindowExW(WS_EX_NOACTIVATE, L"Relay.Native", L"Relay RBI view test",
                               WS_POPUP | WS_CLIPCHILDREN, 0, 0, 960, 640, nullptr, nullptr, mod, &app);
    check(win && app.surface && !IsWindowVisible(win), "hidden native window");
    app.directory.current = target;
    app.audio.enabled = false;
    app.bell = false;
    app.start(false);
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

    auto picture = [&] { return app.visible.images.size() == 1 && app.visible.images[0]->rbi; };
    auto mouse = [&](UINT msg, int x, int y) {
        SendMessageW(app.surface, msg, msg == WM_LBUTTONUP ? 0 : MK_LBUTTON,
                     MAKELPARAM(x * app.size.cw + app.size.cw / 2, y * app.size.ch + app.size.ch / 2));
    };
    auto clipboard = [&] { return getText(win); };
    until([&] { return app.live && picture() && app.visible.rbiText; }, "picture with text behind it");
    check(contents(app.visible).find(L"Before") != std::wstring::npos && !app.visible.rbiTexts, "text starts out of date");

    mouse(WM_LBUTTONDOWN, 0, 0);
    mouse(WM_MOUSEMOVE, 4, 0);
    check(app.selection.set && !app.textView && app.selected().images.size() == 1, "picture stays until text arrives");
    until([&] { return app.textView; }, "text after a selection starts");
    check(picture(), "the picture itself is kept");
    check(app.selected().images.empty(), "selected text is visible");
    app.paint();
    std::vector<uint32_t> marked, plain;
    check(app.renderer->capture(app.selected(), app.size.cw, app.size.ch, marked) &&
          app.renderer->capture(app.visible, app.size.cw, app.size.ch, plain) && marked != plain, "drawn selection");
    mouse(WM_LBUTTONUP, 4, 0);
    app.command(Copy);
    check(clipboard() == L"After", "copied selection");

    // The host draws again. The selection keeps its text, and clearing it brings the picture back.
    app.report("NEXT!");
    until([&] { return picture() && app.visible.images[0]->rbi->sequence == 3; }, "another frame");
    check(app.textView && app.selected().images.empty() && app.selection.text(app.visible) == L"After", "steady selection");
    app.clearSelection();
    check(!app.selection.set && picture(), "picture returns");

    // Without a selection, Copy asks first and finishes when the text arrives.
    app.command(Copy);
    until([&] { return !app.copyBy && clipboard().find(L"Later") != std::wstring::npos; }, "copied screen");
    check(clipboard().find(L"After") == std::wstring::npos, "copied screen is current");
    app.report("END!");
    until([&] { return !app.link; }, "loopback teardown");
    std::cout << "PASS RBI selection and copy, " << bytes(app.renderer->name()) << std::endl;
    DestroyWindow(win);
    return 0;
} catch (const std::exception &e) {
    std::cerr << "RBI view: " << e.what() << '\n';
    return 1;
}
