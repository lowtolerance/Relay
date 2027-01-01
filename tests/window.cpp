// Run only from a fresh test directory. Redirect LocalAppData for this executable.
#include <windows.h>
#include <shlobj.h>
#include <iostream>
static HRESULT testFolder(HWND, int, HANDLE, DWORD, LPWSTR out) {
    auto n = GetCurrentDirectoryW(MAX_PATH, out);
    return n > 0 && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW testFolder
#include "../src/main.cpp"
#undef SHGetFolderPathW
#include "latency.hpp"
int main(int argc, char **argv) try {
    using namespace relay;
    if (argc == 4)
        return latency(argv[1], std::stoi(argv[2]), argv[3]);
    auto mod = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = mod;
    wc.lpfnWndProc = wndProc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Relay.Native";
    check(RegisterClassW(&wc), "Window class");
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc), "Surface class");
    App app;
    HWND h = CreateWindowExW(0, L"Relay.Native", L"Relay QA", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 0, 0,
                             1160, 760, nullptr, nullptr, mod, &app);
    check(h && app.surface && !IsWindowVisible(h), "Hidden window");
    check(app.visible.images.size() == 1 && app.visible.images[0]->w == app.visible.cols*4, "Cover art");
    check(!app.vsync, "VSync default");
    {
        Terminal term({120, 40, 8, 16});
        Frame one, two;
        auto data = resource(ID_BITMAP);
        term.feed("\033[?25l");
        term.snapshot(one);
        term.feed(data.substr(0, 8192));
        term.snapshot(two);
        check(App::samePicture(one, two), "Partial frame");
        term.feed(data.substr(8192));
        term.snapshot(two);
        check(!App::samePicture(one, two), "Completed bitmap");
        one = two;
        term.feed(data);
        term.snapshot(two);
        check(!App::samePicture(one, two), "Immutable image replacement");
        one = two;
        term.feed("\033[2J");
        term.snapshot(two);
        check(!App::samePicture(one, two), "Bitmap removal");
        one = two;
        term.feed("X");
        term.snapshot(two);
        check(!App::samePicture(one, two), "New text");
        one = two;
        two.cursor = true;
        one.cursor = true;
        two.cx++;
        check(!App::samePicture(one, two), "Cursor motion");
        std::cout << "PASS repaint checks" << std::endl;
    }
    {
        Terminal term({80, 25, 8, 16});
        term.feed("01234\r\nabcde\r\nhttps://example.org/\r\n\033]8;;https://example.org/"
                  "xyz\033\\test\033]8;;\033\\");
        Frame f;
        term.snapshot(f);
        Area rect{3, 1, 1, 0, true, false, true};
        check(rect.text(f) == L"123\r\nbcd", "Rectangle");
        check(linkAt(f, 3, 2) == L"https://example.org/" && linkAt(f, 0, 3) == L"https://example.org/xyz",
              "Hyperlink");
        for (int i = 0; i < 60; i++)
            term.feed("\r\n" + std::to_string(i));
        term.feed("\r\nABCDE");
        Search finder;
        finder.input = L"AbCdE";
        finder.find(h, true);
        auto hit = finder.scan(term);
        check(hit && hit->offset == 0 && hit->x == 0 && hit->n == 5, "Newest match");
        finder.find(h, true);
        hit = finder.scan(term);
        check(hit && hit->offset > 0 && hit->n == 5, "History match");
        check(encodeInput(L"ab\b", 4) == "AB\024" && encodeInput(L"\r", 5) == "\233" &&
                  encodeInput(L"\u00e9", 8) == "\351",
              "Classic input");
        std::cout << "PASS block selection, links, history search, classic input" << std::endl;
    }
    app.vsync = false;
    app.paint();
    check(app.framed && contents(app.visible).find(L"Nightline") != std::wstring::npos, "Home");
    auto before = app.size;
    MoveWindow(h, 0, 0, 750, 510, TRUE);
    app.paint();
    check(before != app.size && app.framed >= 2, "Resize");
    std::cout << "PASS Win32 startup, image, surface draw, resize via " << bytes(app.renderer->name())
              << std::endl;

    auto d = CreateDialogParamW(mod, MAKEINTRESOURCEW(ID_CALL), h, Directory::proc, (LPARAM)&app.directory);
    wchar_t host[256]{};
    GetDlgItemTextW(d, IN_HOST, host, 256);
    check(d && std::wstring_view(host) == L"nightlinebbs.com" &&
              GetDlgItemInt(d, IN_PORT, nullptr, FALSE) == 22,
          "Initial SSH");
    check(SendDlgItemMessageW(d, IN_MODE, CB_GETCOUNT, 0, 0) == 13, "Profile list");
    SendDlgItemMessageW(d, IN_PROTO, CB_SETCURSEL, 1, 0);
    SendMessageW(d, WM_COMMAND, MAKEWPARAM(IN_PROTO, CBN_SELCHANGE), 0);
    check(GetDlgItemInt(d, IN_PORT, nullptr, FALSE) == 23 && !IsWindowEnabled(GetDlgItem(d, IN_USER)),
          "Telnet defaults");
    check(SendDlgItemMessageW(d, IN_MODE, CB_GETCURSEL, 0, 0) == 3, "CP437");
    check(!IsWindowEnabled(GetDlgItem(d,IN_VAULT))&&IsWindowEnabled(GetDlgItem(d,IN_STEPS)),"Telnet has public steps only");
    SendDlgItemMessageW(d, IN_MODE, CB_SETCURSEL, 10, 0);
    SendMessageW(d, WM_COMMAND, MAKEWPARAM(IN_MODE, CBN_SELCHANGE), 0);
    check(SendDlgItemMessageW(d, IN_SIZE, CB_GETCURSEL, 0, 0) == 4, "PETSCII 40x25");
    Board pet;
    pet.profile = 10;
    Terminal text(pet.options(40, 25, 8, 8));
    text.feed("AB\x8e"
              "AB");
    Frame ff;
    text.snapshot(ff);
    check(rowText(ff, 0, 0, 3) == L"abAB", "Text start then graphics set");
    Board dos;
    dos.profile = 3;
    std::string response;
    Terminal ansi(dos.options(80, 25, 8, 16), [&](std::string_view s) { response += s; });
    ansi.feed("\033[c\033Pq#3~\033\\");
    ansi.snapshot(ff);
    check(response == "\033[?62;4;22c" && ff.images.size() == 1, "ANSI Sixel");
    app.rate = 300;
    app.lastRead = GetTickCount64() - 110;
    app.credit = 0;
    app.text(ansi, "0123456789");
    check(app.pendingStart >= 3 && app.pendingStart < 6, "300 baud");
    app.rate = 0;
    app.flushText(ansi);
    check(app.pendingText.empty(), "Baud catch-up");
    std::cout << "PASS C64 shift, ANSI Sixel and baud control" << std::endl;
    SetDlgItemTextW(d, IN_HOST, L"sample.invalid");
    SetDlgItemTextW(d, IN_NICK, L"Test Caller");
    SetDlgItemTextW(d, IN_GROUP, L"Classic");
    CheckDlgButton(d, IN_PIN, BST_CHECKED);
    SendMessageW(d, WM_COMMAND, IN_SAVE, 0);
    Directory reopened;
    check(reopened.current.favorite&&reopened.current.group==L"Classic"&&reopened.current.name==L"Test Caller","Favorite roundtrip");
    SetDlgItemTextW(d, IN_FILTER, L"ClaSsIC");
    check(SendDlgItemMessageW(d,IN_RECENT,CB_GETCOUNT,0,0)==1,"Group search");
    SetDlgItemTextW(d, IN_FILTER, L"nightline");
    GetDlgItemTextW(d, IN_HOST,host,256);
    check(std::wstring_view(host)==L"nightlinebbs.com","Filtered list mapping");
    SetDlgItemTextW(d, IN_FILTER, L"");
    check(IsDlgButtonChecked(d, IN_PIN)==BST_CHECKED,"Favorites first");
    SetDlgItemTextW(d, IN_FILTER, L"unmatched");
    check(!GetWindowTextLengthW(GetDlgItem(d, IN_HOST)),"No stale host");
    std::cout<<"PASS directory labels, groups, favorites, save and case-insensitive search\n";
    DestroyWindow(d);
    RipInput testField{"CITY","City?","London",6,true};
    App::Prompt prompt{L"sample.invalid",testField};
    d=CreateDialogParamW(mod,MAKEINTRESOURCEW(ID_RIPINPUT),h,App::Prompt::proc,(LPARAM)&prompt);
    check(d&&SendDlgItemMessageW(d,IN_FIND,EM_GETLIMITTEXT,0,0)==6,"RIP prompt length");
    GetDlgItemTextW(d,IN_FIND,host,256);check(std::wstring_view(host)==L"London","RIP prompt default");
    SetDlgItemTextW(d,IN_FIND,L"Paris");
    SendMessageW(d,WM_COMMAND,IDOK,0);check(testField.value=="Paris","RIP response");
    DestroyWindow(d);
    Board textTier;textTier.profile=12;
    response.clear();
    Terminal limited(textTier.options(80,25,8,16),[&](std::string_view s){response+=s;});
    limited.feed("\033[>q\033[c");limited.feed(resource(ID_BITMAP));limited.snapshot(ff);
    check(response.find("IDX1")==response.npos && response.find("?62;22c")!=response.npos && ff.images.empty(),"Text-only profile");
    check(app.sessionInfo().find(L"Display updates")!=std::wstring::npos,"Session report");
    std::cout<<"PASS RIP form, TAF text-only negotiation and session report\n";
    Challenge c{L"Fixture", {}};
    d = CreateDialogParamW(mod, MAKEINTRESOURCEW(ID_PASS), h, Challenge::proc, (LPARAM)&c);
    check(d && (GetWindowLongPtrW(GetDlgItem(d, IN_SECRET), GWL_STYLE) & ES_PASSWORD), "Password style");
    DestroyWindow(d);
    std::cout << "PASS Directory, profile defaults, masked prompt" << std::endl;

    app.desk.search = L"nightline telnet";
    app.desk.refresh();
    check(app.desk.matches.size() == 1 && !app.desk.target().ssh, "discovery selection");
    app.directory.opening = app.desk.target();
    d = CreateDialogParamW(mod, MAKEINTRESOURCEW(ID_CALL), h, Directory::proc, (LPARAM)&app.directory);
    GetDlgItemTextW(d, IN_HOST, host, 256);
    check(d && std::wstring_view(host) == L"nightlinebbs.com" &&
              GetDlgItemInt(d, IN_PORT, nullptr, FALSE) == 23 &&
              !IsWindowEnabled(GetDlgItem(d, IN_USER)), "selected Telnet route in directory");
    DestroyWindow(d);
    std::cout << "PASS TAF browser to native directory" << std::endl;
    std::string log;
    app.keys.send = [&](std::string_view s) { log.append(s); };
    app.keys.mode(11);
    auto key = [&](bool up, bool repeat) {
        MSG m{};
        m.message = up ? WM_KEYUP : WM_KEYDOWN;
        m.wParam = 'W';
        m.lParam = (17 << 16) | (repeat ? 1 << 30 : 0);
        check(app.key(m), "Missed W");
    };
    // The landing screen owns text until start() has left it for a call.
    check(app.localView(), "expected TAF home");
    key(false, false);
    check(log.empty(), "home key must not reach terminal");
    app.landing = false;
    app.live = true;
    key(false, false);
    key(false, true);
    key(true, false);
    check(log == "\x1b[119;1:1u\x1b[119;1:2u\x1b[119;1:3u", "Key phases");
    log.clear();
    key(false, false);
    SendMessageW(h, WM_KILLFOCUS, 0, 0);
    check(log == "\x1b[119;1:1u\x1b[119;1:3u", "Focus release");
    app.live = false;
    app.landing = true;
    {
        FilePanel panel;
        std::string ack;
        panel.reset([&](std::string_view bytes) { ack += bytes; }, L"local test");
        auto offer = xfer::header(0);
        for (auto c : offer)
            panel.receive(h, {&c, 1});
        check(panel.offered && !panel.active() && ack.empty(), "ZMODEM offer needs confirmation");
        MSG m{};
        check(PeekMessageW(&m, h, Offer, Offer, PM_REMOVE), "Offer notification");
        panel.offered = false;
        std::filesystem::create_directory("inbox");
        panel.choose(h, ReceiveBase, [] { return true; }, {"inbox"});
        panel.tick(true);
        check(panel.active() && ack == "C", "Start manual receive");
        panel.stop();
        panel.tick(true);
        check(!panel.active() && panel.status().find(L"cancelled") != std::wstring::npos, "Cancel transfer");
        std::cout << "PASS gated incoming ZMODEM, XMODEM handshake and cancellation" << std::endl;
    }
    DestroyWindow(h);
    std::cout << "PASS Kitty press, repeat, key-up, focus loss" << std::endl;
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << std::endl;
    return 1;
}
