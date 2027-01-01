// Opt-in live smoke driver only. Never included in the production executable.
// Use a separate writable working directory per call.
#include <windows.h>
#include <shlobj.h>
#include <iostream>
#include <set>
static HRESULT isolated(HWND, int, HANDLE, DWORD, LPWSTR out) {
    auto n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW isolated
#include "../src/main.cpp"
#undef SHGetFolderPathW
using namespace relay;

static std::string answer, pin;
static bool accepted = false;
static LRESULT CALLBACK testProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == Verify)
        return accepted = (!pin.empty() && *reinterpret_cast<std::string *>(l) == pin);
    if (m == Ask) {
        if (accepted)
            reinterpret_cast<Challenge *>(l)->answer = std::exchange(answer, {});
        return 0;
    }
    if (m == Offer)
        return 0; // public checks never interact with files
    return wndProc(h, m, w, l);
}
int main(int argc, char **argv) try {
    if (argc < 4)
        return 1;
    auto mod = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = mod;
    wc.lpfnWndProc = testProc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Relay.Native";
    check(RegisterClassW(&wc), "Class");
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc), "Surface");
    App app;
    Board b;
    b.host = wide(argv[1]);
    b.port = std::stoi(argv[2]);
    b.ssh = argc == 6;
    b.profile = std::stoi(argv[3]);
    b.grid = Board::defaultGrid(b.profile);
    if (b.ssh) {
        b.user = wide(argv[4]);
        pin = argv[5];
        std::getline(std::cin, answer);
    }
    check(b.valid(), "Board");
    app.directory.current = app.board = b;
    HWND h =
        CreateWindowExW(0, L"Relay.Native", L"Relay 0.4  /  compatibility test",
                        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0, 940, 665, nullptr, nullptr, mod, &app);
    check(h && app.surface, "Window");
    app.audio.enabled = false;
    app.vsync = false;
    app.bell = false;
    ShowWindow(h, SW_SHOWNA);
    app.start(false);
    ULONGLONG start = GetTickCount64(), last = 0;
    std::set<std::string> seen;
    size_t peak = 0, hi = 0, palette = 0;
    bool entered = false, sent = false, search = false;
    for (;;) {
        MSG msg{};
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else
            app.waitUI(5);
        auto now = GetTickCount64();
        bool finished = !app.link;
        if (!finished && now - start > 18500 && !app.stopping) {
            app.stopping = true;
            app.link->stop();
        }
        if (!finished && (now - last < 10 || !app.live))
            continue;
        if (finished && !entered)
            break;
        last = now;
        entered = true;
        auto &f = app.visible;
        auto s = contents(f);
        CharLowerBuffW(s.data(), DWORD(s.size()));
        std::set<uint32_t> colors;
        size_t chars = 0, ext = 0;
        for (auto &c : f.cells) {
            colors.insert(c.fg);
            colors.insert(c.bg);
            if (c.ch > 32)
                chars++;
            if (c.ch >= 128)
                ext++;
        }
        peak = std::max(peak, chars);
        hi = std::max(hi, ext);
        palette = std::max(palette, colors.size());
        for (auto key : {"synchronet",    "mystic",          "agency",       "a-net",
                         "nightline",     "login",           "logon",        "log in",
                         "your name",     "user name",       "username",     "alias",
                         "password",      "handle",          "guest",        "main menu",
                         "games",         "press",           "ansi",         "terminal",
                         "connecting",    "verifying",       "welcome",      "banned",
                         "blocked",       "invalid",         "unavailable",  "refused",
                         "error",         "try again",       "captcha",      "detected",
                         "vertrauen",     "graphics",        "color",        "new user",
                         "access denied", "key to continue", "bbs",          "support",
                         "system",        "escape",          "enter",        "registration",
                         "caller",        "connection",      "country",      "human",
                         "code",          "robot",           "correct",      "security",
                         "timeout",       "testing",         "not allowed",  "log on",
                         "timeout",       "continue",        "authenticate", "network",
                         "disconnected",  "bad ip",          "address",      "javascript",
                         "notice",        "who are you",     "game server",  "confirm",
                         "port",          "press any key",   "cottonwood",   "commodore",
                         "citadel",       "return",          "hit",          "c/g",
                         "terminal",      "ascii",           "graph",        "mode",
                         "carriage",      "petscii",         "p2i",          "64",
                         "amis",          "atari",           "atascii",      "southern",
                         "baud"})
            if (s.find(wide(key)) != s.npos)
                seen.insert(key);
        if (finished)
            break;
        if (b.profile == 5 && !sent && !peak && now - start > 2500) {
            app.send(encodeInput(L"\r", 5));
            sent = true;
            seen.insert("ATARI_RETURN");
        }
        if (b.profile == 0 && !sent && seen.count("press any key") && s.find(L"press any key") != s.npos &&
            now - start > 1800) {
            app.send(" ");
            sent = true;
        }
        if (b.ssh && s.find(L"main menu") != s.npos && !search) {
            search = true;
            app.finder.input = L"Main Menu";
            app.finder.find(h, true);
        }
        if (app.selection.set)
            seen.insert("FIND_OK");
    }
    std::ofstream out("result");
    out << "connected=" << entered << " bytes=" << app.received.load() << " frames=" << app.presentedSerial
        << " display=" << bytes(app.renderer->name()) << " size=" << app.size.cols << "x" << app.size.rows
        << " colors=" << palette << " chars=" << peak << " extended=" << hi
        << " scrollback=" << app.history.load() << " pinned=" << accepted << "\n";
    for (auto &s : seen)
        out << "[" << s << "]";
    out << "\n";
    if (!entered)
        out << app.reason << "\n";
    return entered && peak ? 0 : 2;
} catch (...) {
    return 3;
}
