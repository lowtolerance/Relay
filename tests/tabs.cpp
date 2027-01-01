// Isolated Win32 tab and replay integration. Link as for board.cpp, without
// main.o. No remote addresses are contacted and no system input is injected.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <iostream>
#include <random>
namespace fs = std::filesystem;
static fs::path privateRoot;
static HRESULT isolated(HWND, int, HANDLE, DWORD, LPWSTR out) {
    if (privateRoot.empty() || privateRoot.native().size() >= MAX_PATH)
        return E_FAIL;
    lstrcpyW(out, privateRoot.c_str());
    return S_OK;
}
#define SHGetFolderPathW isolated
#include "../src/main.cpp"
#undef SHGetFolderPathW

using namespace relay;
namespace {
struct Lab {
    Lab() {
        auto path = fs::temp_directory_path() / (L"Relay-tabs-" + std::to_wstring(std::random_device{}()));
        check(fs::create_directory(path), "Create temporary profile");
        privateRoot = std::move(path);
    }
    ~Lab() {
        std::error_code ec;
        fs::remove_all(privateRoot, ec);
    }
};
struct Apartment {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~Apartment() {
        if (SUCCEEDED(hr))
            CoUninitialize();
    }
};
void classes(HINSTANCE mod) {
    WNDCLASSW wc{};
    wc.hInstance = mod;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = wndProc;
    wc.lpszClassName = L"Relay.Native";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    check(RegisterClassW(&wc) != 0, "Session class");
    wc.hbrBackground = nullptr;
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc) != 0, "Terminal surface class");
    wc.lpfnWndProc = TabHost::proc;
    wc.lpszClassName = L"Relay.Tabs";
    check(RegisterClassW(&wc) != 0, "Tab frame class");
}
bool drain(TabHost &host) {
    MSG msg{};
    bool quit = false;
    for (unsigned n = 0; n < 512 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); ++n) {
        if (msg.message == WM_QUIT) {
            quit = true;
            continue;
        }
        if (host.key(msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return quit;
}
void click(TabHost &host, int x, bool middle = false) {
    auto point = MAKELPARAM(x, host.bar() / 2);
    SendMessageW(host.hwnd, middle ? WM_MBUTTONDOWN : WM_LBUTTONDOWN, middle ? MK_MBUTTON : MK_LBUTTON,
                 point);
    SendMessageW(host.hwnd, middle ? WM_MBUTTONUP : WM_LBUTTONUP, 0, point);
    check(!drain(host), "Unexpected process exit on tab click");
}
void shortcut(TabHost &host, int key, unsigned modifiers, bool repeat = false) {
    // SetKeyboardState affects this UI thread's input queue only. Restore it
    // before reading more messages. Pass the MSG to Relay's actual key router.
    BYTE saved[256]{}, keys[256]{};
    check(GetKeyboardState(saved) != 0, "Read test thread keyboard state");
    keys[VK_CONTROL] = (modifiers & 4) ? 128 : 0;
    keys[VK_MENU] = (modifiers & 2) ? 128 : 0;
    keys[VK_SHIFT] = (modifiers & 1) ? 128 : 0;
    keys[key] = 128;
    MSG msg{};
    msg.hwnd = host.active()->hwnd;
    msg.message = (modifiers & 2) ? WM_SYSKEYDOWN : WM_KEYDOWN;
    msg.wParam = WPARAM(key);
    msg.lParam = repeat ? (LPARAM(1) << 30) : 1;
    check(SetKeyboardState(keys) != 0, "Set test thread modifiers");
    bool handled = host.key(msg);
    check(SetKeyboardState(saved) != 0, "Restore thread modifiers");
    check(handled, "Tab shortcut was not handled");
    check(!drain(host), "Closing a tab quit the application");
}
void selected(TabHost &host, App *app) {
    check(host.active() == app, "Wrong active tab");
    check(GetFocus() == app->hwnd || GetFocus() == app->surface, "Focus did not follow tab");
    for (auto &page : host.tabs) {
        check(IsWindow(page->hwnd) && GetParent(page->hwnd) == host.hwnd, "Detached session");
        check(IsWindow(page->surface) && GetParent(page->surface) == page->hwnd, "Detached terminal");
        check(bool(GetWindowLongPtrW(page->hwnd, GWL_STYLE) & WS_VISIBLE) == (page.get() == app),
              "Only the selected session should be shown");
        check(!page->link && !page->live, "Unexpected network session");
    }
}
Frame page(char32_t marker) {
    Frame f;
    f.cols = 80;
    f.rows = 25;
    f.cursor = false;
    f.cells.resize(f.cols * f.rows);
    f.cells[0] = {marker, 0x11eecc, 0x032150};
    f.cells[1] = {U'Ø', 0xffffff, 0x101010};
    f.revisions.assign(f.rows, 1);
    return f;
}
} // namespace
int main() try {
    Lab lab;
    Apartment apartment;
    check(SUCCEEDED(apartment.hr), "COM");
    auto mod = GetModuleHandleW(nullptr);
    classes(mod);
    TabHost host;
    // A genuine off-screen window tree keeps paint, focus and destroy handling
    // active without putting a test window in the user's taskbar.
    auto frame = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"Relay.Tabs", L"Relay tabs test",
                                 WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, -30000, -30000, 1120, 700, nullptr,
                                 nullptr, mod, &host);
    check(frame && host.tabs.size() == 1 && host.active(), "Create initial tab");
    ShowWindow(frame, SW_SHOWNOACTIVATE);
    SetFocus(host.active()->hwnd);
    UpdateWindow(frame);
    check(!drain(host), "Initial message loop");
    auto *first = host.active();
    selected(host, first);
    check(fs::path(ini()).parent_path().parent_path() == privateRoot, "Isolated settings");
    first->landing = false;
    first->board.host = L"first.invalid";
    first->board.name = L"First tab";
    first->visible = page(U'A');
    first->finder.needle = L"First";
    first->keys.held[19].value = 111;
    auto path = privateRoot / L"sample.rly";
    check(first->recorder.start(path, first->visible, 1), "Start sample recording");
    host.update();
    check(host.title.find(L"REC") != std::wstring::npos, "Recording indicator");
    Sleep(70);
    Frame end = page(U'B');
    ++end.revisions[0];
    first->recorder.capture(end, 2);
    check(first->recorder.stop() && !first->recorder.dropped() && fs::file_size(path) > 0,
          "Finalize recording");
    click(host, host.width() + host.px(20));
    check(host.tabs.size() == 2 && host.active() != first, "Add via plus button");
    auto *second = host.active();
    selected(host, second);
    check(first->keys.held[19].value == 0, "Release held key on switch");
    check(second->landing && second->finder.needle.empty() && second->renderer.get() != first->renderer.get(),
          "New session inherited state");
    first->unread = true;
    click(host, host.width() / 2);
    selected(host, first);
    check(!first->unread, "Read indicator");
    shortcut(host, VK_TAB, 4);
    selected(host, second);
    shortcut(host, VK_TAB, 5);
    selected(host, first);
    shortcut(host, '2', 2);
    selected(host, second);
    std::cout << "PASS tabs: mouse and keyboard switching, focus and isolated state\n";

    shortcut(host, 'X', 5);
    check(host.primary == second && host.secondary == first && IsWindowVisible(first->hwnd) &&
              IsWindowVisible(second->hwnd),
          "Both panes visible");
    RECT a{}, b{};
    GetWindowRect(first->hwnd, &a);
    GetWindowRect(second->hwnd, &b);
    check(a.left > b.right && a.top == b.top, "Side by side");
    auto r = host.divider;
    SendMessageW(frame, WM_LBUTTONDOWN, 0, MAKELPARAM(r.left + 1, r.top + 4));
    SendMessageW(frame, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(r.left / 2, r.top + 4));
    SendMessageW(frame, WM_LBUTTONUP, 0, MAKELPARAM(r.left / 2, r.top + 4));
    check(host.ratio < 400 && !host.dragging, "Adjust split");
    shortcut(host, 'K', 5);
    check(host.active() == first && GetFocus() == first->hwnd, "Keyboard pane focus");
    SendMessageW(second->surface, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 2));
    if (GetCapture() == second->surface)
        ReleaseCapture();
    check(host.active() == second && GetFocus() == second->hwnd, "Click pane focus");
    shortcut(host, 'Y', 5);
    GetWindowRect(first->hwnd, &a);
    GetWindowRect(second->hwnd, &b);
    check(a.top > b.bottom && a.left == b.left, "Top/bottom");
    shortcut(host, 'T', 5);
    check(host.primary == host.active() && host.secondary == first && !IsWindowVisible(second->hwnd),
          "Replace focused pane");
    shortcut(host, 'Q', 5);
    selected(host, first);
    shortcut(host, 'X', 5);
    shortcut(host, 'K', 5);
    shortcut(host, 'Z', 5);
    selected(host, second);
    std::cout << "PASS pane geometries, divider, focus by click/key, replacement and survivor\n";
    check(second->openReplay(path), "Open isolated sample recording");
    check(second->replay.active() && !second->landing, "Open replay in second tab");
    second->replay.pause(true);
    check(second->replay.seek(0), "Seek start");
    second->playTick();
    check(second->visible.cells.size() == 2000 && second->visible.cells[0].ch == U'A' &&
              second->replay.face() == 1,
          "Initial replay frame");
    second->replay.speed(8);
    second->replay.pause(false);
    auto deadline = GetTickCount64() + 2500;
    while (GetTickCount64() < deadline && !second->replay.paused()) {
        second->playTick();
        check(!drain(host), "Replay interrupted");
        Sleep(5);
    }
    check(second->replay.paused() && second->visible.cells[0].ch == U'B' && second->replay.face() == 2,
          "Timed replay and pause at end");
    shortcut(host, VK_HOME, 0);
    check(second->visible.cells[0].ch == U'A' && second->replay.paused(), "Keyboard seek start");
    shortcut(host, VK_END, 0);
    check(second->visible.cells[0].ch == U'B' && second->replay.paused(), "Keyboard seek end");
    SetWindowPos(frame, nullptr, 0, 0, 1030, 610, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE);
    check(!drain(host) && second->size.cols == 80 && second->size.rows == 25,
          "Keep replay grid during resize");
    check(!first->replay.active() && first->visible.cells[0].ch == U'A' && first->finder.needle == L"First",
          "Replay mutated another session");
    check(!second->link && !second->files.active() && !second->audioCommands.load(),
          "Replay must remain inert");
    std::cout << "PASS replay: synthetic recording, seek, playback and isolation\n";

    shortcut(host, 'T', 5);
    check(host.tabs.size() == 3 && host.current == 2, "Create via Ctrl+Shift+T");
    auto *third = host.active();
    selected(host, third);
    shortcut(host, 'T', 5, true);
    check(host.tabs.size() == 3, "Key autorepeat created another tab");
    shortcut(host, 'Q', 5);
    check(host.tabs.size() == 2, "Close via Ctrl+Shift+Q");
    selected(host, second);
    check(second->visible.cells[0].ch == U'B', "Retain replay after adjacent tab closes");
    click(host, host.width() / 2);
    selected(host, first);
    click(host, host.width() + host.width() / 2, true);
    check(host.tabs.size() == 1 && fs::remove(path),
          "Middle click must close background replay and its file");
    selected(host, first);
    check(first->visible.cells[0].ch == U'A' && first->board.host == L"first.invalid",
          "Preserve original tab");
    click(host, host.width() + host.px(20));
    check(host.tabs.size() == 2, "Reopen after closure");
    click(host, 2 * host.width() - host.px(12));
    check(host.tabs.size() == 1, "Mouse close button");
    selected(host, first);
    // The session menu posts HostDrop asynchronously. Switching before its
    // delivery must not redirect a close request to the new active tab.
    shortcut(host, 'T', 5);
    host.active()->command(CloseTab);
    click(host, host.width() / 2);
    check(host.tabs.size() == 1, "Deferred close request");
    selected(host, first);
    // Destroy adjacent pages before either queued HostGone is dispatched.
    shortcut(host, 'T', 5);
    shortcut(host, 'T', 5);
    shortcut(host, '2', 2);
    SendMessageW(frame, WM_MBUTTONUP, 0, MAKELPARAM(host.width() * 3 / 2, host.bar() / 2));
    SendMessageW(frame, WM_MBUTTONUP, 0, MAKELPARAM(host.width() * 5 / 2, host.bar() / 2));
    check(!drain(host) && host.tabs.size() == 1, "Two pending closes");
    selected(host, first);
    // Manager uses per-transfer IDs, not list positions or HWNDs.
    auto other = host.add();
    check(other != nullptr, "Create transfer tab");
    auto noOp = [](std::string_view) {};
    first->files.reset(noOp, L"Alpha");
    other->files.reset(noOp, L"Beta");
    auto dir1 = privateRoot / "alpha", dir2 = privateRoot / "beta";
    fs::create_directory(dir1);
    fs::create_directory(dir2);
    first->files.queueApproved(Protocol::Xmodem, false, false, {dir1});
    other->files.queueApproved(Protocol::Zmodem, false, false, {dir2});
    first->files.tick(true);
    other->files.tick(true);
    shortcut(host, 'J', 5);
    auto &manager = host.manager;
    check(manager.window && ListView_GetItemCount(manager.list) == 2, "Two manager rows");
    auto findID = [&](App *page) {
        for (auto &r : manager.rows)
            if (r.tab == page->tabID && r.active())
                return r.id;
        return uint64_t(0);
    };
    auto stale = findID(first);
    check(stale && findID(other), "Tab identity");
    check(first->files.cancelIf(stale), "Cancel first transfer");
    first->files.tick(true);
    manager.refresh(true);
    check(other->files.active() && !first->files.active(), "Cancel is scoped to one tab");
    check(manager.rows.size() == 2 && manager.rows.back().phase == TransferPhase::Cancelled,
          "Cancelled status");
    CheckDlgButton(manager.window, MG_ACTIVE, BST_CHECKED);
    manager.command(MG_ACTIVE);
    check(manager.rows.size() == 1 && manager.rows.front().tab == other->tabID, "Active filter");
    first->files.queueApproved(Protocol::Kermit, false, false, {dir1});
    check(!first->files.cancelIf(stale) && first->files.active(), "Stale cancellation rejected");
    manager.command(MG_CLEAR);
    check(host.transfers->snapshot().size() == 2, "Clearing history preserves running jobs");
    first->files.finish();
    other->files.finish();
    manager.refresh(true);
    check(manager.rows.empty(), "Disconnect removes pending and active jobs from filter");
    CheckDlgButton(manager.window, MG_ACTIVE, BST_UNCHECKED);
    manager.command(MG_ACTIVE);
    check(manager.rows.size() == 2 && manager.rows.front().phase == TransferPhase::Interrupted,
          "Interrupted job retained");
    auto copy = manager.rows.front();
    auto before = manager.page(copy);
    check(before != nullptr, "Resolve original tab");
    ListView_SetItemState(manager.list, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    manager.command(MG_SWITCH);
    check(host.active() == before, "Switch from manager");
    before->files.reset(noOp, L"Another connection");
    check(!manager.page(copy), "New session cannot impersonate the original");
    host.close(1);
    drain(host);
    check(host.tabs.size() == 1 && host.transfers->snapshot().size() == 2, "Keep history when tab closes");
    manager.command(MG_CLEAR);
    check(manager.rows.empty(), "Clear completed results");
    std::cout << "PASS manager UI, parallel jobs, targeted cancellation, session isolation, filtering, clear "
                 "and retained history\n";
    SendMessageW(frame, WM_CLOSE, 0, 0);
    bool quit = drain(host);
    check(quit && !IsWindow(frame) && host.tabs.empty() && !host.active(), "Final frame cleanup");
    std::cout << "PASS tab closure: hotkey, middle click, close button and final shutdown\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL tabs: " << e.what() << "\n";
    return 1;
}
