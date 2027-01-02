// The real application, hidden, on a live VECTOR1 host: vector-window port picture.bmp, in an empty folder.
// Start Carrier's experiments/canvas-by-instruction/live.mjs first. Compile as rbi-window.cpp. Never use a real profile.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <iostream>
static HRESULT testFolder(HWND, int, HANDLE, DWORD, LPWSTR out) { auto n = GetCurrentDirectoryW(MAX_PATH,out); return n && n < MAX_PATH ? S_OK : E_FAIL; }
#define SHGetFolderPathW testFolder
#include "../src/main.cpp"
#undef SHGetFolderPathW

int main(int argc, char** argv) try {
    using namespace relay;
    if (argc != 3) return 2;
    Board target; target.host = L"127.0.0.1"; target.setProtocol(Board::Raw); target.port = std::stoi(argv[1]);
    check(std::filesystem::is_empty(std::filesystem::current_path()),"need an empty temporary profile");
    check(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)),"COM");
    auto mod = GetModuleHandleW(nullptr);
    WNDCLASSW wc{}; wc.hInstance = mod; wc.lpfnWndProc = wndProc; wc.hCursor = LoadCursorW(nullptr,IDC_ARROW); wc.lpszClassName = L"Relay.Native"; check(RegisterClassW(&wc),"window class");
    wc.lpszClassName = L"Relay.Surface"; check(RegisterClassW(&wc),"surface class");
    App app;
    auto win = CreateWindowExW(WS_EX_NOACTIVATE,L"Relay.Native",L"Relay VECTOR1 test",WS_POPUP | WS_CLIPCHILDREN,0,0,1100,760,nullptr,nullptr,mod,&app);
    check(win && app.surface && !IsWindowVisible(win),"hidden native window");
    app.directory.current = target; app.bell = false; app.start(false); check(bool(app.link),"call");
    auto until = [&](auto ready, const char* failure) {
        const auto deadline = GetTickCount64()+15000;
        while (!ready()) { check(app.link && GetTickCount64() < deadline,failure); app.waitUI(10); MSG msg{}; while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg); }
    };
    auto sequence = [&]() -> uint32_t { auto& v = app.visible; return v.images.size() == 1 && v.images[0]->rbi ? v.images[0]->rbi->sequence : 0; };
    until([&] { return app.live && contents(app.visible).find(L"Bricks") != std::wstring::npos; },"menu");
    app.report("1");
    until([&] { return sequence() > 20; },"pictures");
    app.report("\x1b[32;1:1u"); app.report("\x1b[32;1:3u");
    const auto from = sequence(); const auto at = GetTickCount64();
    until([&] { return sequence() > from+120; },"pictures after serving");
    const auto ms = GetTickCount64()-at; const auto got = sequence()-from;
    const auto& im = *app.visible.images[0];
    check(im.w == 640 && im.h == 400 && im.x >= 0 && im.cols > 20 && im.x+im.cols <= app.size.cols && im.y+im.rows <= app.size.rows-1,"place");
    std::vector<uint32_t> pixels; app.paint(); check(app.renderer->capture(app.visible,app.size.cw,app.size.ch,pixels),"capture");
    const int w = app.size.cols*app.size.cw, h = app.size.rows*app.size.ch; check(pixels.size() == size_t(w)*h,"capture size");
    BITMAPFILEHEADER f{}; BITMAPINFOHEADER i{}; i.biSize = sizeof i; i.biWidth = w; i.biHeight = -h; i.biPlanes = 1; i.biBitCount = 32; f.bfType = 0x4d42; f.bfOffBits = sizeof f+sizeof i; f.bfSize = DWORD(f.bfOffBits+pixels.size()*4);
    { std::ofstream o(argv[2],std::ios::binary); o.write(reinterpret_cast<char*>(&f),sizeof f); o.write(reinterpret_cast<char*>(&i),sizeof i); o.write(reinterpret_cast<char*>(pixels.data()),std::streamsize(pixels.size()*4)); }
    app.report("\x1b[27;1:1u");
    until([&] { return app.visible.images.empty() && contents(app.visible).find(L"Bricks") != std::wstring::npos; },"back to the menu");
    app.report("q");
    until([&] { return !app.link; },"hanging up");
    std::cout << "PASS VECTOR1 in Relay's window, " << bytes(app.renderer->name()) << ", " << got*1000/std::max<uint64_t>(1,ms) << " pictures a second\n";
    DestroyWindow(win);
    return 0;
} catch (const std::exception& e) { std::cerr << "VECTOR1 window: " << e.what() << '\n'; return 1; }
