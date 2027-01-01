#include "bench.hpp"
#include "vault.hpp"
#include "login.hpp"
#include "recording.hpp"
#include "rip_icons.hpp"
#include "indexed.hpp"
#include "rbi_engine.hpp"
#include "capture.hpp"
#include "desktop.hpp"
#include "playback.hpp"
#include "file_panel.hpp"
#include "network.hpp"
#include "ssh_key.hpp"
#include "import.hpp"
#include <commctrl.h>
#include "renderer.hpp"
#include "calling.hpp"
#include "workspace.hpp"
#include <atomic>
#include <chrono>
#include <dwmapi.h>
#include <fstream>
#include <mutex>
#include <shellapi.h>
#include <thread>
#include <utility>
using namespace std::literals;
namespace relay {
constexpr UINT Update = WM_APP + 1, Verify = WM_APP + 2, Ask = WM_APP + 3, Online = WM_APP + 4,
               Done = WM_APP + 5, BeepMsg = WM_APP + 6;
constexpr UINT HostPane = WM_APP + 27, HostFocus = WM_APP + 28;
constexpr UINT AskKey = WM_APP + 25, HostTransfers = WM_APP + 26;
constexpr UINT HostAdd = WM_APP + 20, HostDrop = WM_APP + 21, HostFull = WM_APP + 22, HostGone = WM_APP + 23,
               UseSaved = WM_APP + 24;
struct Size {
    int cols = 80, rows = 25, cw = 10, ch = 20;
    bool operator==(const Size &) const = default;
};
enum Cmd {
    Open = 1000,
    Quit,
    Drop,
    Full,
    More,
    Less,
    Reset,
    Copy,
    Paste,
    History,
    Top,
    Bottom,
    NewWindow,
    AddTab,
    CloseTab,
    RecordCall,
    PlayFile,
    Passwords,
    KeyFile,
    ScriptEditor,
    LoginEditor,
    PauseLogin,
    AbortLogin,
    Info,
    Present,
    Bell,
    Reconnect,
    SaveText,
    SaveAnsi,
    SavePng,
    Inspect,
    Quiet,
    FindTextCmd,
    FindAgain,
    AudioOn,
    VoiceFM,
    ScreenLines,
    Glow,
    AfterImage,
    SplitAcross,
    SplitDown,
    OtherPane,
    OnePane,
    ArtViewer,
    BoardPrefs,
    Face = 1300,
    Rate = 1400
};
struct App {
    HWND hwnd{}, surface{};
    HWND host{};
    uint64_t tabID = 0;
    wchar_t surrogate = 0;
    bool unread = false, writing = false;
    Recorder recorder;
    Replay replay;
    login::Runner loginFlow;
    std::string verifiedPin;
    std::atomic<bool> stopping{};
    Directory directory;
    desk::Workspace desk;
    script::Runner scriptFlow;
    Board board;
    prefs::Profile preferences;
    uint64_t connectedAt{};
    bool previewThisCall = false;
    struct Display {
        int face, rate;
        unsigned effects;
        bool sound, fm, bell, vsync;
    };
    std::optional<Display> defaults;
    void loadSettings() {
        if (!defaults)
            defaults = Display{face, rate.load(), effects, bool(audio.enabled), bool(audio.fm), bell, vsync};
        preferences = prefs::load(board);
        auto &p = preferences;
        Display d =
            p.overrideStyle ? Display{p.face, p.rate, p.effects, p.sound, p.fm, p.bell, p.vsync} : *defaults;
        if (!p.overrideStyle)
            defaults.reset();
        face = d.face;
        rate = d.rate;
        effects = d.effects;
        audio.enabled = d.sound;
        audio.fm = d.fm;
        bell = d.bell;
        vsync = d.vsync;
        if (!d.sound)
            audio.silence();
    }
    std::unique_ptr<Renderer> renderer;
    std::unique_ptr<Network> link;
    std::thread reader;
    Keys keys;
    Size size, requested;
    AudioPlayer audio;
    std::atomic<uint64_t> audioCommands{0};
    std::mutex actionLock;
    std::deque<RipRegion> actions;
    uint64_t callId = 0, startedAt = 0, endedAt = 0;
    unsigned iconsLoaded = 0;
    void processRip(Terminal &terminal) {
        if (board.profile != 6)
            return;
        std::deque<RipRegion> batch;
        {
            std::lock_guard g(actionLock);
            batch.swap(actions);
        }
        if (files.active() || offset.load())
            return;
        for (auto &action : batch)
            if (terminal.activateRip(action))
                dirty = true;
    }
    struct Prompt {
        std::wstring from;
        RipInput &field;
        static INT_PTR CALLBACK proc(HWND d, UINT msg, WPARAM w, LPARAM l) {
            if (msg == WM_INITDIALOG) {
                SetWindowLongPtrW(d, DWLP_USER, l);
                auto &self = *reinterpret_cast<Prompt *>(l);
                auto &q = self.field;
                SetDlgItemTextW(d, IN_BOARDNAME, self.from.c_str());
                SetDlgItemTextW(d, IN_LABEL, wide(q.question.empty() ? q.name : q.question).c_str());
                SendDlgItemMessageW(d, IN_FIND, EM_SETLIMITTEXT, std::clamp(q.width, 1, 60), 0);
                SetDlgItemTextW(d, IN_FIND, wide(q.value).c_str());
                return TRUE;
            }
            if (msg != WM_COMMAND)
                return FALSE;
            if (LOWORD(w) == IDCANCEL) {
                EndDialog(d, 0);
                return TRUE;
            }
            if (LOWORD(w) != IDOK)
                return FALSE;
            auto &self = *reinterpret_cast<Prompt *>(GetWindowLongPtrW(d, DWLP_USER));
            wchar_t text[61]{};
            GetDlgItemTextW(d, IN_FIND, text, 61);
            auto value = bytes(text);
            if ((self.field.required && value.find_first_not_of(' ') == std::string::npos) ||
                std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c > 126; })) {
                MessageBoxW(d, L"Supply the requested value using printable ASCII.", L"RIP form", MB_OK);
                return TRUE;
            }
            self.field.value = std::move(value);
            EndDialog(d, 1);
            return TRUE;
        }
    };
    std::optional<RipRegion> ripDown;
    std::shared_ptr<const Image> pressed;
    bool canRip() const {
        return live && !stopping && !files.active() && !offset && board.profile == 6 &&
               !visible.regions.empty();
    }
    void releaseRip() {
        ripDown.reset();
        pressed.reset();
        if (surface && GetCapture() == surface && !selection.drag)
            ReleaseCapture();
        InvalidateRect(surface, nullptr, FALSE);
    }
    void activateRip(const RipRegion &region) {
        if (!canRip())
            return;
        auto action = region;
        auto call = callId;
        if (!action.inputs.empty()) {
            releaseRip();
            for (auto &field : action.inputs) {
                Prompt prompt{board.address(), field};
                if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_RIPINPUT), hwnd,
                                    Prompt::proc, (LPARAM)&prompt) != 1 ||
                    call != callId || !canRip())
                    return;
            }
            if (MessageBoxW(hwnd, (L"Send these form answers to " + board.address() + L"?").c_str(),
                            L"Submit RIP form", MB_YESNO | MB_DEFBUTTON2) != IDYES ||
                call != callId || !canRip())
                return;
        }
        std::lock_guard g(actionLock);
        if (actions.size() < 32)
            actions.push_back(std::move(action));
    }
    const RipRegion *regionAt(POINT pt) const {
        if (!canRip())
            return nullptr;
        RECT r{};
        GetClientRect(surface, &r);
        return ripClick(visible, pt.x, pt.y, r.right, r.bottom);
    }
    bool ripMouse(UINT msg, POINT pt) {
        if (ripDown) {
            if (msg == WM_LBUTTONUP) {
                if (auto hit = regionAt(pt); hit && *hit == *ripDown)
                    activateRip(*hit);
                releaseRip();
            }
            if (msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE || msg == WM_LBUTTONDOWN)
                return true;
        }
        if (msg != WM_LBUTTONDOWN || down(VK_SHIFT) || down(VK_CONTROL) || down(VK_MENU))
            return false;
        auto hit = regionAt(pt);
        if (!hit)
            return false;
        ripDown = *hit;
        SetCapture(surface);
        if ((hit->invert || hit->hot) && visible.images.size() == 1 && visible.images[0]->w == 640 &&
            visible.images[0]->h == 350) {
            auto pic = std::make_shared<Image>(*visible.images[0]);
            if (hit->hot)
                hit->hot->stampHeld(pic->pixels, hit->hotX, hit->hotY, visible.ripPalette, hit->right,
                                    hit->bottom);
            else
                for (int y = std::max(0, hit->top); y <= std::min(349, hit->bottom); ++y)
                    for (int x = std::max(0, hit->left); x <= std::min(639, hit->right); ++x)
                        pic->pixels[y * 640 + x] ^= 0xffffff;
            pressed = pic;
            InvalidateRect(surface, nullptr, FALSE);
        }
        return true;
    }
    FilePanel files;
    Area selection;
    // While a picture drawn by instruction is showing, selecting switches this
    // window to the text behind it. The host sends that text when asked.
    bool textView = false, textWait = false;
    uint32_t textSeen = 0;
    ULONGLONG copyBy = 0;
    void askText() {
        if (!live || stopping || !link || !visible.rbiText)
            return;
        textSeen = visible.rbiTexts;
        textWait = true;
        link->send("\033_RBI1;T;" + std::to_string(visible.rbiText) + "\033\\");
    }
    void copyNow() {
        copyBy = 0;
        copyText(hwnd, selection.set ? selection.text(visible) : contents(visible));
    }
    Search finder;
    std::optional<Search::Hit> found;
    int face = std::clamp(_wtoi(readConfig(L"Display", L"Face").c_str()), 0, 6);
    unsigned effects = unsigned(_wtoi(readConfig(L"Display", L"CRT").c_str())) & 7;
    static constexpr int speeds[] = {0, 300, 1200, 2400, 9600, 14400, 28800, 57600, 115200};
    std::atomic<int> rate{};
    std::string pendingText;
    size_t pendingStart = 0;
    ULONGLONG lastRead = 0;
    unsigned credit = 0;
    int resolvedFace() const {
        if (replay.active())
            return replay.face();
        return face                                                              ? face - 1
               : landing                                                         ? 0
               : Board::commodore(board.profile)                                 ? 3
               : board.profile == 5                                              ? 5
               : board.profile == 3 || board.profile == 6 || board.profile == 11 ? 1
                                                                                 : 0;
    }
    void applyStyle() {
        renderer->style(resolvedFace(), effects);
        if (effects & 4)
            SetTimer(hwnd, 3, 33, nullptr);
        else
            KillTimer(hwnd, 3);
        InvalidateRect(surface, nullptr, FALSE);
    }
    void flushText(Terminal &t, bool all = false) {
        auto now = GetTickCount64();
        unsigned baud = rate.load();
        if (!baud || all)
            credit = 0;
        else
            credit += unsigned(std::min<ULONGLONG>(now - lastRead, 150)) * baud;
        size_t n = pendingText.size() - pendingStart;
        if (baud && !all) {
            n = std::min(n, size_t(credit / 10000));
            credit %= 10000;
        }
        lastRead = now;
        if (n) {
            t.feed(std::string_view(pendingText).substr(pendingStart, n));
            dirty = true;
            pendingStart += n;
        }
        if (pendingStart == pendingText.size()) {
            pendingText.clear();
            pendingStart = 0;
        } else if (pendingStart >= 65536) {
            pendingText.erase(0, pendingStart);
            pendingStart = 0;
        }
    }
    void text(Terminal &t, std::string_view b) {
        if (!rate && pendingText.empty()) {
            t.feed(b);
            dirty = true;
            return;
        }
        if (pendingText.size() + b.size() > 1048576) {
            rate = 0;
            flushText(t, true);
        }
        pendingText.append(b);
        flushText(t);
    }
    std::shared_ptr<Terminal> archive;
    bool choosing = false;
    void clearSelection() {
        if (ripDown)
            releaseRip();
        if (selection.drag && GetCapture() == surface)
            ReleaseCapture();
        if (selection.set) {
            selection = {};
            InvalidateRect(surface, nullptr, FALSE);
        }
        if (notice.starts_with(L"Match ") || notice == L"No matching line") {
            notice.clear();
            statusBar();
        }
    }
    void receiveFiles(int cmd, std::vector<std::filesystem::path> paths = {}) {
        endRecord();
        scriptFlow.abort();
        loginFlow.abort();
        if (choosing)
            return;
        choosing = true;
        auto session = link.get();
        files.choose(
            hwnd, cmd, [&] { return live && link && link.get() == session && !stopping; }, std::move(paths));
        choosing = false;
        statusBar();
    }
    void dropped(HDROP d) {
        if (desk.overlay) {
            DragFinish(d);
            return;
        }
        std::vector<std::filesystem::path> paths;
        UINT n = DragQueryFileW(d, 0xffffffff, nullptr, 0);
        if (live && n && n <= 256)
            for (UINT i = 0; i < n; i++) {
                std::wstring path(DragQueryFileW(d, i, nullptr, 0) + 1, 0);
                path.resize(DragQueryFileW(d, i, path.data(), UINT(path.size())));
                if (path.empty() || GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) {
                    paths.clear();
                    break;
                }
                paths.emplace_back(path);
            }
        DragFinish(d);
        if (paths.empty()) {
            alert(L"Connect first and drop up to 256 regular files.");
            return;
        }
        auto m = CreatePopupMenu();
        for (int i = 0; i < 5; i++)
            AppendMenuW(m, MF_STRING | (i == 0 && paths.size() > 1 ? MF_GRAYED : 0), SendBase + i,
                        protocolNames[i]);
        POINT pt;
        GetCursorPos(&pt);
        auto id = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (id)
            receiveFiles(id, std::move(paths));
    }
    Frame visible, back;
    Modes mode, nextMode;
    std::mutex guard;
    std::atomic<int> offset{}, history{};
    std::atomic<bool> visibleUpdate{};
    std::atomic<uint64_t> received{};
    std::string reason;
    bool live = false, closing = false, fullscreen = false, vsync = false, bell = true, landing = true,
         dirty = true;
    int zoom = 10, bar = 28, framed = 0, fps = 0, mouseButton = -1;
    uint64_t sampleTime = 0, sampleBytes = 0, kibPerSecond = 0;
    DWORD lastBell = 0;
    WINDOWPLACEMENT placement{sizeof(placement)};
    HFONT font{};
    std::wstring notice;
    std::shared_ptr<const Image> cover;
    uint64_t generation = 0;
    App() {
        keys.send = [this](std::string_view b) { send(b); };
        board = directory.current;
        desk.update(directory);
        audio.enabled = readConfig(L"Sound", L"Enabled") == L"1";
        audio.fm = readConfig(L"Sound", L"FM") == L"1";
    }
    ~App() {
        if (retryClock)
            CloseHandle(retryClock);
        if (reader.joinable()) {
            link->stop();
            reader.join();
        }
        if (font)
            DeleteObject(font);
    }
    void alert(std::wstring message) {
        MessageBoxW(hwnd, message.c_str(), L"TAF Relay Native", MB_OK | MB_ICONINFORMATION);
    }
    void report(std::string_view s) {
        if (live && !stopping && link && !files.active())
            link->send(s);
    }
    void send(std::string_view s) {
        if (desk.overlay)
            return;
        scriptFlow.abort();
        if (live && !stopping && link && !files.active()) {
            clearSelection();
            if (offset != 0)
                offset = 0;
            link->send(s);
        }
    }
    void statusBar() {
        RECT r;
        GetClientRect(hwnd, &r);
        r.top = std::max<LONG>(0, r.bottom - bar);
        InvalidateRect(hwnd, &r, FALSE);
    }
    void status(HDC dc) {
        if (!bar)
            return;
        RECT r;
        GetClientRect(hwnd, &r);
        r.top = r.bottom - bar;
        auto bg = CreateSolidBrush(RGB(15, 22, 35));
        FillRect(dc, &r, bg);
        DeleteObject(bg);
        auto before = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        std::wstring state = notice.empty() ? (live ? board.display() : L"TAF Relay   /   Native") : notice;
        if (offset)
            state =
                L"History   " + std::to_wstring(offset.load()) + L" lines back     ·     Shift+End to return";
        auto progress = files.status();
        if (live && !progress.empty())
            state = progress;
        if (live && audio.failed && audio.enabled)
            state = L"Audio unavailable   ·   " + state;
        if (live && rate)
            state = std::to_wstring(rate.load()) + L" baud   ·   " + state;
        if (live) {
            if (auto login = loginFlow.status(); !login.empty())
                state = login + L"   ·   " + state;
            if (auto step = scriptFlow.status(); !step.empty())
                state = step + L"   ·   " + state;
            if (writing)
                state = L"● REC   " + state;
        }
        if (replay.active()) {
            auto clock = [](uint64_t ms) {
                auto sec = ms / 1000;
                return std::to_wstring(sec / 60) + (sec % 60 < 10 ? L":0" : L":") + std::to_wstring(sec % 60);
            };
            state = (replay.paused() ? L"Paused   " : L"Replay   ") + clock(replay.position()) + L" / " +
                    clock(replay.duration()) + L"   " +
                    std::to_wstring(replay.speed()).substr(0, replay.speed() == 0.125 ? 5 : 4) +
                    L"×    Space   pause     ← →   skip     ↑ ↓   speed";
        }
        if (localView())
            state = desk.overlay     ? L"Local script review    /    Esc  Return to session"
                    : desk.page == 4 ? L"Appearance    /    Local settings"
                    : desk.page == 3 ? L"Art    /    ANSI browser"
                    : desk.page == 1 ? L"Offline mail    /    QWK reader"
                    : desk.page == 2 ? L"Scripts    /    Local preview"
                                     : L"TAF Relay   /   0.11.0    ·    Local directory";
        std::wstring tech = std::to_wstring(size.cols) + L" × " + std::to_wstring(size.rows) + L"     " +
                            imageType() + L"     " + renderer->name();
        if (live)
            tech += L"     " + std::to_wstring(fps) + L" updates/s     " + std::to_wstring(kibPerSecond) +
                    L" KiB/s";
        SIZE t{};
        GetTextExtentPoint32W(dc, tech.c_str(), int(tech.size()), &t);
        r.left += 12;
        r.right -= 12;
        RECT left = r;
        left.right = std::max<LONG>(left.left + 100, left.right - t.cx - 20);
        SetTextColor(dc, RGB(96, 229, 195));
        DrawTextW(dc, state.c_str(), -1, &left, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX | DT_VCENTER);
        r.left = left.right + 5;
        SetTextColor(dc, RGB(169, 185, 207));
        DrawTextW(dc, tech.c_str(), -1, &r,
                  DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX | DT_VCENTER | DT_RIGHT);
        SelectObject(dc, before);
    }
    void init() {
        BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        font = CreateFontW(-MulDiv(14, GetDpiForWindow(hwnd), 96), 0, 0, 0, FW_MEDIUM, 0, 0, 0,
                           DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        surface = CreateWindowExW(0, L"Relay.Surface", L"", WS_VISIBLE | WS_CHILD, 0, 0, 1, 1, hwnd, nullptr,
                                  GetModuleHandleW(nullptr), this);
        if (!surface)
            throw std::runtime_error("Could not create terminal surface");
        renderer = std::make_unique<Renderer>(surface);
        Terminal t({80, 13, 8, 16});
        t.feed(resource(ID_COAST));
        Frame f;
        t.snapshot(f);
        if (!f.images.empty())
            cover = f.images[0];
        SetTimer(hwnd, 1, 250, nullptr);
        DragAcceptFiles(hwnd, TRUE);
        applyStyle();
        layout();
    }
    void layout() {
        if (!renderer || IsIconic(hwnd) || (host && IsIconic(host)))
            return;
        RECT r;
        GetClientRect(hwnd, &r);
        auto dpi = GetDpiForWindow(hwnd);
        bar = fullscreen ? 0 : MulDiv(29, dpi, 96);
        int w = r.right, h = r.bottom - bar;
        if (w < 10 || h < 10)
            return;
        Size next;
        if ((replay.active() || (!link && archive && !landing)) && visible.cols > 0 && visible.rows > 0) {
            next.cols = visible.cols;
            next.rows = visible.rows;
            int aspect = next.cols <= 40 ? 1 : 2;
            next.cw = std::clamp(std::min(w / next.cols, h / (next.rows * aspect)), 1, 48);
            next.ch = aspect * next.cw;
        } else if (board.grid > 0 && !landing) {
            next.cols = board.grid >= 4 ? 40 : board.grid == 3 ? 132 : 80;
            next.rows = board.grid == 4   ? 25
                        : board.grid == 5 ? 24
                        : board.grid == 1 ? 25
                        : board.grid == 2 ? 50
                                          : 43;
            int aspect = board.grid >= 4 ? 1 : 2;
            next.cw = std::clamp(std::min(w / next.cols, h / (next.rows * aspect)), 1, 48);
            next.ch = aspect * next.cw;
        } else {
            next.cw = std::clamp(MulDiv(zoom, dpi, 96), 5, 48);
            if (landing)
                next.cw = std::max(3, std::min({next.cw, w / 48, h / 38}));
            next.ch = 2 * next.cw;
            next.cols = std::clamp(w / next.cw, 4, 512);
            next.rows = std::clamp(h / next.ch, 2, 220);
        }
        const int sw = next.cw * next.cols, sh = next.ch * next.rows;
        MoveWindow(surface, (w - sw) / 2, (h - sh) / 2, sw, sh, TRUE);
        clearSelection();
        size = next;
        renderer->resize();
        if (link) {
            {
                std::lock_guard lock(guard);
                requested = size;
            }
            link->resize(size.cols, size.rows, sw, sh);
        }
        if (landing || desk.overlay)
            welcome();
        InvalidateRect(hwnd, nullptr, TRUE);
        InvalidateRect(surface, nullptr, FALSE);
    }
#include "dashboard.inc"
    void fallback() {
        auto &f = visible;
        f = {};
        f.cursor = false;
        f.cols = size.cols;
        f.rows = size.rows;
        f.cells.assign(f.cols * f.rows, {U' ', 0xdce6fa, 0x0a101b});
        f.revisions.assign(f.rows, ++generation);
        auto line = [&](int x, int y, std::u32string_view text, uint32_t color, bool bold = false) {
            if (y < 0 || y >= f.rows)
                return;
            for (auto ch : text) {
                if (x >= 0 && x < f.cols)
                    f.cells[y * f.cols + x] = {ch, color, 0x0a101b, uint16_t(bold)};
                x++;
            }
        };
        int width = std::min({116, f.cols - 6, std::max(18, (f.rows - 13) * 6)});
        int left = (f.cols - width) / 2, ht = std::max(3, int(width * .162)),
            top = std::max(1, (f.rows - ht - 10) / 2);
        line(left, top, U"▟▙  TAF RELAY", 0x54f6ca, true);
        line(left + 16, top, U"/  NATIVE   0.11.0", 0x8c9bbd);
        if (cover) {
            auto art = std::make_shared<Image>(*cover);
            art->x = left;
            art->y = top + 2;
            art->cols = width;
            art->rows = ht;
            f.images.push_back(art);
        }
        int base = top + ht + 3;
        line(left, base, U"BOARD DIRECTORY", 0x8aa2bc);
        auto destination = directory.current.display();
        line(left, base + 1, std::u32string(destination.begin(), destination.end()).substr(0, width),
             0xeff6ff, true);
        line(left, base + 3, U"[ ENTER ]", 0x60f3cf, true);
        line(left + 12, base + 3, U"Choose a board and connect", 0xe4eaff);
        line(left, base + 5, U"Ctrl+Shift+T    New tab     Ctrl+Tab    Switch", 0xa4bacd);
        line(left, base + 6, U"Ctrl+Shift+O    Replay      Ctrl+Shift+H    Help", 0xa4bacd);
        line(left, base + 7, U"Right-click for recording, sound and transfers", 0x8aa2bc);
        if (width >= 82) {
            int x = left + width - 27;
            line(x, base + 3, U"╔═══╗  ░▒▓█  ▞▚  ▀▄  ▌▐", 0x70deff);
            for (int i = 0; i < 24; i++)
                line(x + i, base + 5, U"█", ((63 + 7 * i) << 16) | ((227 - 5 * i) << 8) | 210);
        }
        statusBar();
    }
    void publish(Terminal &terminal, bool force = false, std::optional<Search::Hit> hit = {}) {
        if (!force && terminal.synchronized())
            return;
        bool signal = false;
        {
            std::lock_guard lock(guard);
            if (hit) {
                found = hit;
                if (hit->offset >= 0)
                    offset = hit->offset;
            }
            terminal.snapshot(back, offset.load());
            nextMode = terminal.modes();
            history = terminal.historySize();
            signal = !visibleUpdate.exchange(true);
        }
        if (signal)
            PostMessageW(hwnd, Update, 0, 0);
    }
    static bool samePicture(const Frame &a, const Frame &b) {
        // Image storage is immutable. Revisions belong to the same Terminal
        // until start() clears both buffers, including when changing boards.
        return a.cols == b.cols && a.rows == b.rows && a.cursor == b.cursor &&
               (!a.cursor || (a.cx == b.cx && a.cy == b.cy)) && a.images == b.images &&
               a.revisions == b.revisions && a.rbiTexts == b.rbiTexts;
    }
    void take() {
        bool changed, arrived = false;
        {
            std::lock_guard lock(guard);
            if (!visibleUpdate.exchange(false))
                return;
            changed = !samePicture(visible, back);
            std::swap(visible, back);
            mode = nextMode;
            arrived = textWait && visible.rbiTexts != textSeen;
            if (arrived) {
                textWait = false;
                textView = selection.set;
            }
            if (found) {
                auto h = *found;
                found.reset();
                if (h.offset >= 0) {
                    selection = {h.x, h.y, h.x + h.n - 1, h.y, true, false, false};
                    notice = L"Match   ·   Ctrl+Shift+G for earlier";
                } else {
                    selection = {};
                    notice = L"No matching line";
                }
                changed = true;
                statusBar();
            }
        }
        if (copyBy && (arrived || !visible.rbiText)) {
            if (GetTickCount64() <= copyBy) {
                copyNow();
                notice = L"Copied";
                statusBar();
            }
            copyBy = 0;
        }
        if (ripDown && changed)
            releaseRip();
        keys.mode(mode.kitty);
        if (changed) {
            InvalidateRect(surface, nullptr, FALSE);
            if (writing) {
                if (files.active() || loginFlow.active())
                    endRecord();
                else
                    recorder.capture(visible, resolvedFace());
            }
            if (host && (!IsWindowVisible(hwnd) || IsIconic(host))) {
                unread = true;
                return;
            }
            // WM_PAINT has lower priority than queued messages. Draw a new
            // game image immediately after releasing the handoff lock.
            if (!vsync && !visible.images.empty() && visible.images.back() &&
                visible.images.back()->indexed && !IsIconic(hwnd))
                UpdateWindow(surface);
        }
    }
    uint64_t presentedSerial = 0, deferredCount = 0;
    bool retryPending = false;
    // Per-window, one-shot clock. No global timer resolution change.
    HANDLE retryClock =
        CreateWaitableTimerExW(nullptr, nullptr, 2 /* HIGH_RESOLUTION */, TIMER_MODIFY_STATE | SYNCHRONIZE);
    void retryLater() {
        if (retryPending)
            return;
        LARGE_INTEGER delay{};
        delay.QuadPart = -20000; // 2 ms
        retryPending = (retryClock && SetWaitableTimer(retryClock, &delay, 0, nullptr, nullptr, FALSE)) ||
                       SetTimer(surface, 2, 10, nullptr) != 0;
    }
    void waitUI(DWORD timeout) {
        DWORD n = retryClock && retryPending ? 1 : 0;
        auto result = MsgWaitForMultipleObjectsEx(n, n ? &retryClock : nullptr, timeout, QS_ALLINPUT,
                                                  MWMO_INPUTAVAILABLE);
        if (n && result == WAIT_OBJECT_0)
            retryPaint();
    }
    void retryPaint() {
        if (retryPending) {
            retryPending = false;
            KillTimer(surface, 2);
            // A newer frame takes precedence over a retry.
            if (!visibleUpdate.load()) {
                InvalidateRect(surface, nullptr, FALSE);
                UpdateWindow(surface);
            } else
                InvalidateRect(surface, nullptr, FALSE);
        }
    }
    // The display while something is selected. Text replaces a picture that
    // was drawn by instruction once the board has sent its current text.
    Frame selected() const {
        Frame marked = visible;
        selection.mark(marked);
        if (textView)
            std::erase_if(marked.images, [](const auto &image) { return image && image->rbi; });
        return marked;
    }
    void paint() {
        if (!renderer || visible.cells.empty())
            return;
        if (desk.overlay) {
            if (!desk.review.cells.empty() && renderer->draw(desk.review, size.cw, size.ch, false) &&
                renderer->deferred())
                retryLater();
            return;
        }
        if(landing && desk.scene.active() && !desk.scene.blended.cells.empty()){
            if(renderer->draw(desk.scene.blended,size.cw,size.ch,false) && renderer->deferred())retryLater();
            return;
        }
        Frame marked;
        if (selection.set)
            marked = selected();
        if (pressed) {
            marked = visible;
            marked.images = {pressed};
        }
        if (renderer->draw((pressed || selection.set) ? marked : visible, size.cw, size.ch, vsync)) {
            if (renderer->deferred()) {
                ++deferredCount;
                retryLater();
                return;
            }
            if (retryPending) {
                if (retryClock)
                    CancelWaitableTimer(retryClock);
                KillTimer(surface, 2);
                retryPending = false;
            }
            ++presentedSerial;
            framed++;
        } else {
            notice = L"Display unavailable. Resize the window to retry.";
            statusBar();
        }
    }
    bool canRecord() const {
        return live && !stopping && !files.active() && !loginFlow.active() && !offset &&
               !visible.cells.empty();
    }
    bool beginRecord(const std::filesystem::path &path) {
        if (writing || !canRecord())
            return false;
        writing = recorder.start(path, visible, resolvedFace());
        statusBar();
        return writing;
    }
    void endRecord() {
        if (!writing)
            return;
        writing = false;
        bool success = recorder.stop();
        statusBar();
        if (!success)
            alert(L"Recording ended early. " + wide(recorder.error()));
        else if (recorder.dropped())
            notice = L"Recorded with " + std::to_wstring(recorder.dropped()) + L" skipped updates";
    }
    void endReplay() {
        KillTimer(hwnd, 7);
        replay.close();
    }
    void playTick() {
        if (!replay.active())
            return;
        auto old = resolvedFace();
        if (replay.tick(visible)) {
            if (visible.cols != size.cols || visible.rows != size.rows || resolvedFace() != old)
                layout();
            if (old != resolvedFace())
                applyStyle();
            InvalidateRect(surface, nullptr, FALSE);
        } else if (!replay.active()) {
            auto error = wide(replay.error());
            stop(false);
            notice = L"Playback stopped   " + error;
        }
        statusBar();
    }
    bool openReplay(const std::filesystem::path &path) {
        if (link || closing)
            return false;
        if (replay.active())
            stop(false);
        if (!replay.open(path))
            return false;
        endTransition();
        desk.drawnPage=-1;
        landing = false;
        offset = 0;
        history = 0;
        archive.reset();
        mode = {};
        notice.clear();
        clearSelection();
        playTick();
        if (!replay.active())
            return false;
        applyStyle();
        layout();
        SetTimer(hwnd, 7, 16, nullptr);
        return true;
    }
    bool replayKey(WPARAM v) {
        auto pos = replay.position();
        switch (v) {
        case VK_SPACE:
            if (replay.paused() && pos >= replay.duration())
                replay.seek(0);
            replay.pause(!replay.paused());
            break;
        case VK_HOME:
            replay.seek(0);
            break;
        case VK_END:
            replay.seek(replay.duration());
            break;
        case VK_LEFT:
            replay.seek(pos > 5000 ? pos - 5000 : 0);
            break;
        case VK_RIGHT:
            replay.seek(std::min<uint64_t>(replay.duration(), pos + 5000));
            break;
        case VK_UP:
        case VK_ADD:
            replay.speed(replay.speed() * 2);
            break;
        case VK_DOWN:
        case VK_SUBTRACT:
            replay.speed(replay.speed() / 2);
            break;
        case VK_ESCAPE:
            stop(false);
            return true;
        default:
            return false;
        }
        playTick();
        return true;
    }
    void chooseRecording(bool save) {
        auto original = callId;
        if (!save && link) {
            alert(L"Open a new tab to play a recording during a call.");
            return;
        }
        if (save) {
            if (!canRecord()) {
                alert(L"Return to a live call after login and transfers finish.");
                return;
            }
            if (MessageBoxW(
                    hwnd,
                    L"Start recording this screen? Anyone with the file can see the displayed text and "
                    L"graphics, including any echoed passwords. Start after signing in and stop before "
                    L"typing sensitive information. No audio or input log is saved.",
                    L"Relay   /   Record session", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
                return;
        }
        wchar_t file[32768]{};
        OPENFILENAMEW of{sizeof(of)};
        of.hwndOwner = hwnd;
        of.lpstrFile = file;
        of.nMaxFile = std::size(file);
        of.lpstrFilter = L"Relay recording (*.rly)\0*.rly\0\0";
        of.lpstrDefExt = L"rly";
        of.Flags = OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
                   (save ? 0 : OFN_FILEMUSTEXIST);
        if (save) {
            if (GetSaveFileNameW(&of) && (callId != original || !beginRecord(file)))
                alert(L"Could not start recording. Use a new file name in a writable folder and check the "
                      L"call.");
        } else if (GetOpenFileNameW(&of) && !openReplay(file))
            alert(L"Could not open recording. " + wide(replay.error()));
    }

    void start(bool prompt = true, std::optional<Board> opening = {}) {
        if (!link && !closing && prompt) {
            directory = Directory{};
            directory.opening = opening;
            directory.artwork = calling::panel;
            directory.preferences = [](HWND h, const Board &b) { prefs::edit(h, b); };
            directory.credentials = [](HWND h, const Board &b) { Vault::manage(h, b); };
            directory.importBoards = [](HWND h, Directory &d) { return importDirectory(h, d); };
            directory.keys = [](HWND h, const Board &b) { SshKey::manage(h, b); };
            directory.automate = [](HWND h, const Board &b) { login::edit(h, b); };
            directory.eraseUser = [](const Board &b) {
                bool ok = !b.ssh || b.user.empty() || Vault::forget(b);
                bool removed = SshKey::forget(b);
                return login::forget(b) && removed && ok && prefs::forget(b) && calling::forget(b);
            };
        }
        if (link || closing)
            return;
        if (prompt && !directory.choose(host ? host : hwnd)) {
            if (landing) {
                board = directory.current;
                desk.update(directory);
                layout();
            }
            return;
        }
        endReplay();
        verifiedPin.clear();
        surrogate = 0;
        unread = false;
        board = directory.current;
        loadSettings();
        connectedAt = 0;
        previewThisCall = calling::enabled(board);
        offset = 0;
        history = 0;
        archive.reset();
        endTransition();
        desk.drawnPage=-1;
        landing = false;
        scriptFlow.reset();
        applyStyle();
        finder.previous = -1;
        finder.needle.clear();
        finder.request.clear();
        selection = {};
        found.reset();
        pendingText.clear();
        pendingStart = 0;
        lastRead = GetTickCount64();
        credit = 0;
        {
            std::lock_guard g(actionLock);
            actions.clear();
        }
        ++callId;
        startedAt = GetTickCount64();
        endedAt = 0;
        deferredCount = presentedSerial = iconsLoaded = 0;
        audioCommands = 0;
        files.reset([this](std::string_view data) { link->send(data); }, board.display());
        dirty = true;
        received = 0;
        sampleBytes = kibPerSecond = framed = fps = 0;
        sampleTime = GetTickCount64();
        mode = {};
        mouseButton = -1;
        keys.mode(0);
        back = {};
        visible = {};
        layout();
        requested = size;
        notice = L"Connecting   " + board.display();
        statusBar();
        stopping = false;
        SetWindowTextW(hwnd, (board.display() + L"   ·   TAF Relay Native").c_str());
        const auto initial = size;
        auto opts = board.options(size.cols, size.rows, size.cw, size.ch);
        if (opts.rip) {
            opts.ripIcons = loadRipIcons(readConfig(L"RipIcons", board.iconKey()));
            iconsLoaded = unsigned(opts.ripIcons->size());
        }
        auto terminal = std::make_shared<Terminal>(opts, [this](std::string_view s) {
            if (link)
                link->send(s);
        });
        terminal->snapshot(visible);
        InvalidateRect(surface, nullptr, FALSE);
        terminal->setAudio([this](std::string_view payload) {
            ++audioCommands;
            audio.submit(payload);
        });
        if (board.profile == 0)
            terminal->setRbi(rbi::decoder(resource(ID_RBI), [this](const int16_t* p, size_t n, int rate, int channels) {
                if (n) ++audioCommands;
                audio.rbi(p,n,rate,channels);
            }));
        terminal->setBell([this]() {
            auto now = GetTickCount();
            if (now - lastBell > 150) {
                lastBell = now;
                PostMessageW(hwnd, BeepMsg, 0, 0);
            }
        });
        Callbacks cb;
        cb.trust = [this, prior = readConfig(L"HostKeys", board.key())](std::string fingerprint) {
            bool ok = SendMessageW(hwnd, Verify, 0, (LPARAM)&fingerprint) != 0;
            if (ok && prior == wide(fingerprint))
                verifiedPin = fingerprint;
            return ok;
        };
        cb.keyPassphrase = [this]() {
            SshKey::Prompt prompt{board};
            if (!stopping)
                SendMessageW(hwnd, AskKey, 0, (LPARAM)&prompt);
            return std::move(prompt.answer);
        };
        cb.password = [this](std::string prompt) {
            if (stopping)
                return std::string{};
            if (prompt == "SSH password" && !verifiedPin.empty() && Vault::exists(board)) {
                bool automatic = Vault::automatic(board);
                auto choice = automatic ? IDYES : SendMessageW(hwnd, UseSaved, 0, 0);
                if (stopping || choice == IDCANCEL)
                    return std::string{};
                if (choice == IDYES) {
                    auto password = Vault::login(board, verifiedPin, !automatic);
                    if (!password.empty())
                        return password;
                }
            }
            Challenge req{board.display() + L"\n" + wide(prompt.substr(0, 120)), {}};
            SendMessageW(hwnd, Ask, 0, (LPARAM)&req);
            return std::move(req.answer);
        };
        cb.ready = [this]() {
            if (!stopping)
                loginFlow.begin(login::load(board), board.ssh && !verifiedPin.empty());
            PostMessageW(hwnd, Online, 0, 0);
        };
        cb.data = [this, terminal](std::string_view b) {
            processRip(*terminal);
            received += b.size();
            files.tick(link->writable());
            b = files.receive(hwnd, b);
            if (!b.empty())
                text(*terminal, b);
        };
        cb.idle = [this, terminal, last = initial, off = 0]() mutable {
            files.tick(link->writable());
            processRip(*terminal);
            if (audioCommands) {
                auto replies = audio.replies();
                if (!files.active())
                    for (auto &reply : replies)
                        link->send(reply);
            }
            if (!pendingText.empty() || rate)
                flushText(*terminal, files.active());

            Size s;
            {
                std::lock_guard lock(guard);
                s = requested;
            }
            if (last != s) {
                terminal->resize(s.cols, s.rows, s.cw, s.ch);
                last = s;
                dirty = true;
            }
            if (off != offset.load()) {
                off = offset.load();
                dirty = true;
            }
            if (loginFlow.active()) {
                if (stopping || files.active())
                    loginFlow.abort();
                else
                    loginFlow.tick(
                        *terminal, dirty, off != 0 || !link->writable(),
                        [this](std::string_view data) {
                            if (!stopping)
                                link->send(data);
                        },
                        [this] { return Vault::site(board, verifiedPin); });
            }
            if (scriptFlow.active()) {
                if (stopping || loginFlow.active() || files.active() || off != 0)
                    scriptFlow.abort();
                else if (link->writable())
                    scriptFlow.tick(*terminal, dirty, false, [this](std::string_view data) {
                        if (!stopping)
                            link->send(data);
                    });
            }
            if (!terminal->synchronized()) {
                auto hit = finder.scan(*terminal);
                if (dirty || hit)
                    publish(*terminal, false, hit);
                dirty = false;
            }
        };
        Connection con{bytes(board.hostname()), bytes(board.user), board.term(), board.port, board.ssh};
        if (board.ws) {
            con.wsPath = bytes(board.route());
            con.secureWs = board.ws == 3;
        } else if (board.ssh)
            con.key = SshKey::load(board);
        con.raw = board.extra == Board::Raw || board.extra == Board::RawTLS;
        con.tls = board.extra == Board::RawTLS || board.extra == Board::TelnetTLS;
        con.rlogin = board.extra == Board::RLogin;
        if (board.extra == Board::Serial)
            con.baud = board.port;
        link = std::make_unique<Network>(con, std::move(cb));
        link->resize(size.cols, size.rows, size.cols * size.cw, size.rows * size.ch);
        reader = std::thread([this, terminal] {
            reason = link->run();
            flushText(*terminal, true);
            // Capture the pre-teardown state. finish() clears the transfer flag.
            auto state = loginFlow.state();
            if (files.active() || (state != login::State::Off && state != login::State::Done))
                previewThisCall = false;
            files.finish();
            audio.silence();
            archive = terminal;
            publish(*terminal, true);
            PostMessageW(hwnd, Done, 0, 0);
        });
    }
    void finish() {
        reader.join();
        if (desk.overlay)
            closeReview();
        endedAt = GetTickCount64();
        {
            std::lock_guard g(actionLock);
            actions.clear();
        }
        if (ripDown)
            releaseRip();
        take();
        if (live && connectedAt && calling::listed(board)) {
            calling::Stats(board).add(board, (endedAt - connectedAt) / 1000, received.load());
            if (previewThisCall && renderer && !offset && !files.active() && !loginFlow.active() &&
                !files.offered)
                calling::capture(board, *renderer, visible, size.cw, size.ch);
        }
        scriptFlow.abort();
        loginFlow.abort();
        endRecord();
        link.reset();
        live = false;
        keys.mode(0);
        mode = {};
        stopping = false;
        if (closing) {
            DestroyWindow(hwnd);
            return;
        }
        notice = wide(reason) + L"   ·   Ctrl+Shift+D for directory";
        statusBar();
        SetWindowTextW(hwnd, L"TAF Relay Native   ·   Disconnected");
    }
    bool verify(const std::string &fingerprint) {
        if (stopping || closing)
            return false;
        auto key = board.key(), found = wide(fingerprint), old = readConfig(L"HostKeys", key);
        if (!old.empty()) {
            if (old == found)
                return true;
            alert(L"SSH key changed for " + board.address() + L". Login stopped.\n\nReceived " + found +
                  L"\n\nVerify with the sysop before forgetting the saved key.");
            return false;
        }
        if (MessageBoxW(host ? host : hwnd,
                        (board.address() + L"\n\n" + found +
                         L"\n\nCompare this fingerprint with the board operator's copy. Trust and save it?")
                            .c_str(),
                        L"First SSH connection", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
            return false;
        if (!writeConfig(L"HostKeys", key, found.c_str())) {
            alert(L"Could not save the SSH key. Connection cancelled.");
            return false;
        }
        return true;
    }
    void scroll(int delta) {
        if (!delta || replay.active())
            return;
        endRecord();
        scriptFlow.abort();
        loginFlow.abort();
        clearSelection();
        offset = std::clamp(offset.load() + delta, 0, history.load());
        if (!link && archive) {
            archive->snapshot(visible, offset);
            InvalidateRect(surface, nullptr, FALSE);
        }
        statusBar();
    }
    void stop(bool quit) {
        if(quit && !discardMail())return;
        endReplay();
        if (!link) {
            if (quit)
                DestroyWindow(hwnd);
            else {
                landing = true;
                desk.page = 0;
                desk.searching = false;
                directory = Directory{};
                desk.update(directory);
                offset = 0;
                history = 0;
                archive.reset();
                applyStyle();
                notice.clear();
                layout();
            }
            return;
        }
        if (live && !stopping &&
            MessageBoxW(host ? host : hwnd, (L"Disconnect " + board.display() + L"?").c_str(),
                        L"TAF Relay Native", MB_YESNO | MB_DEFBUTTON2) != IDYES)
            return;
        if (!link) {
            if (quit)
                DestroyWindow(hwnd);
            return;
        }
        scriptFlow.abort();
        loginFlow.abort();
        closing = quit;
        stopping = true;
        link->stop();
        notice = L"Disconnecting…";
        statusBar();
    }
    void toggle() {
        if (host) {
            PostMessageW(host, HostFull, 0, 0);
            return;
        }
        fullscreen = !fullscreen;
        if (fullscreen) {
            GetWindowPlacement(hwnd, &placement);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info);
            auto r = info.rcMonitor;
            SetWindowLongPtrW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN);
            SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN);
            SetWindowPlacement(hwnd, &placement);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        }
        layout();
    }
    std::wstring imageType() const {
        if (visible.images.empty())
            return L"Text";
        if (board.profile == 6)
            return L"RIP";
        for (auto &image : visible.images)
            if (image->rbi)
                return L"TAF RBI1";
            else if (image->indexed)
                return L"TAF IDX1";
        return L"Bitmap";
    }
    std::wstring sessionInfo() const {
        auto count = [](uint64_t n) { return std::to_wstring(n); };
        std::wstring out = board.display() + L"   /   " + wide(board.term());
        if (startedAt)
            out += L"\nCall duration    " +
                   count(((endedAt ? endedAt : GetTickCount64()) - startedAt) / 1000) + L" s";
        out += L"\n\nDisplay    " + renderer->name() + (vsync ? L"    VSync on" : L"    VSync off");
        out += L"\nGrid    " + count(visible.cols) + L" × " + count(visible.rows) + L"    " + imageType();
        out += L"\nReceived    " + count(received.load()) + L" bytes    " + count(kibPerSecond) + L" KiB/s";
        out += L"\nDisplay updates    " + count(presentedSerial) + L"    " + count(fps) +
               L"/s    Deferred    " + count(deferredCount);
        for (size_t i = 0; i < std::min<size_t>(3, visible.images.size()); ++i) {
            auto &image = *visible.images[i];
            out += L"\nImage    " + count(image.w) + L" × " + count(image.h);
            if (image.rbi) {
                out += L"    RBI1 sequence " + count(image.rbi->sequence);
                if (!image.rbi->state.empty())
                    out += std::wstring(image.rbi->snapshot ? L"    Snapshot " : L"    Delta ") +
                           count(image.rbi->state.size()) + L" bytes";
            }
            if (image.indexed)
                out += L"    IDX1 sequence " + count(image.indexed->seq);
        }
        if (board.profile == 6)
            out += L"\nRIP regions    " + count(visible.regions.size()) + L"    Local icons    " +
                   count(iconsLoaded);
        out += L"\nKeyboard flags    " + count(mode.kitty) + L"    Mouse mode    " + count(mode.mouse);
        out += L"\nBoard audio    ";
        out += audio.failed ? L"Device unavailable" : audio.enabled ? L"Enabled" : L"Off";
        out += L"    Commands    " + count(audioCommands.load());
        out += L"\n\nRates reflect the last sample. Display updates include repaints.";
        return out;
    }
    void command(int cmd) {
        if (cmd >= Face && cmd < Face + 7) {
            if (replay.active())
                return;
            face = cmd - Face;
            if (writing)
                recorder.capture(visible, resolvedFace());
            if (!defaults)
                writeConfig(L"Display", L"Face", std::to_wstring(face).c_str());
            applyStyle();
            return;
        }
        if (cmd >= Rate && cmd < Rate + int(std::size(speeds))) {
            rate = speeds[cmd - Rate];
            statusBar();
            return;
        }
        if ((cmd >= SendBase && cmd < SendBase + 5) || (cmd >= ReceiveBase && cmd < ReceiveBase + 5)) {
            receiveFiles(cmd);
            return;
        }

        switch (cmd) {
        case ArtViewer:
            if (!gallery::open(host ? host : hwnd))
                alert(L"Could not open the ANSI gallery.");
            break;
        case BoardPrefs:
            if (landing && !desk.failed) {
                const auto selected = desk.target();
                if (desk.page == 0 && selected.valid())
                    prefs::edit(host ? host : hwnd, selected);
                return;
            }
            if (!replay.active() && board.valid() && prefs::edit(host ? host : hwnd, board)) {
                loadSettings();
                applyStyle();
                statusBar();
                if (writing)
                    recorder.capture(visible, resolvedFace());
            }
            break;
        case SplitAcross:
        case SplitDown:
        case OtherPane:
        case OnePane:
            if (host)
                PostMessageW(host, HostPane, cmd, 0);
            break;
        case AddTab:
            if (host)
                PostMessageW(host, HostAdd, 0, 0);
            return;
        case CloseTab:
            if (host)
                PostMessageW(host, HostDrop, 0, (LPARAM)this);
            return;
        case RecordCall:
            if (writing)
                endRecord();
            else
                chooseRecording(true);
            return;
        case PlayFile:
            chooseRecording(false);
            return;
        case KeyFile:
            SshKey::manage(host ? host : hwnd, board);
            return;
        case Passwords:
            Vault::manage(hwnd, board);
            return;
        case ScriptEditor:
            scriptView();
            return;
        case LoginEditor:
            login::edit(hwnd, board);
            return;
        case PauseLogin:
            if (scriptFlow.active())
                scriptFlow.togglePause();
            else
                loginFlow.togglePause();
            statusBar();
            return;
        case AbortLogin:
            loginFlow.abort();
            statusBar();
            return;
        case SavePng:
        case SaveText:
        case SaveAnsi:
            if (!visible.cells.empty())
                saveScreen(hwnd, surface, visible, cmd - SaveText, renderer.get(), size.cw, size.ch);
            return;
        case Inspect:
            if (!landing)
                MessageBoxW(hwnd, sessionInfo().c_str(), L"Relay   /   Session details", MB_OK);
            return;
        case Quiet:
            audio.silence();
            return;
        case Reconnect:
            if (link || replay.active())
                return;
            if (!board.valid() || (board.ssh && board.user.empty())) {
                start();
                return;
            }
            if (!board.confirm(host ? host : hwnd))
                return;
            directory.current = board;
            start(false);
            return;
        case AbortFiles:
            files.stop();
            return;
        case Transfers:
            if (host)
                PostMessageW(host, HostTransfers, 0, 0);
            else
                files.show(hwnd);
            return;
        case FindTextCmd:
        case FindAgain:
            endRecord();
            loginFlow.abort();
            if (live || (!link && archive)) {
                finder.find(hwnd, cmd == FindAgain);
                if (!link && archive) {
                    auto hit = finder.scan(*archive);
                    if (hit) {
                        publish(*archive, true, hit);
                        take();
                    }
                }
            }
            return;
        case ScreenLines:
        case Glow:
        case AfterImage:
            effects ^= 1u << (cmd - ScreenLines);
            if (!defaults)
                writeConfig(L"Display", L"CRT", std::to_wstring(effects).c_str());
            applyStyle();
            return;
        case AudioOn:
            audio.enabled = !audio.enabled;
            if (!audio.enabled)
                audio.silence();
            if (!defaults)
                writeConfig(L"Sound", L"Enabled", audio.enabled ? L"1" : L"0");
            return;
        case VoiceFM:
            audio.fm = !audio.fm;
            if (!defaults)
                writeConfig(L"Sound", L"FM", audio.fm ? L"1" : L"0");
            return;
        case Open:
            if (link)
                alert(L"Use Ctrl+Shift+T for another tab or Ctrl+Shift+W to hang up.");
            else
                start();
            break;
        case NewWindow: {
            wchar_t path[32768]{};
            GetModuleFileNameW(nullptr, path, 32768);
            ShellExecuteW(hwnd, L"open", path, nullptr, nullptr, SW_SHOW);
            break;
        }
        case Quit:
            if (host)
                PostMessageW(host, WM_CLOSE, 0, 0);
            else
                stop(true);
            break;
        case Drop:
            stop(false);
            break;
        case Full:
            toggle();
            break;
        case More:
        case Less:
        case Reset:
            zoom = cmd == Reset ? 10 : std::clamp(zoom + (cmd == More ? 1 : -1), 5, 26);
            layout();
            break;
        case Copy:
            if (visible.cells.empty())
                break;
            if (visible.rbiText && !(selection.set && textView)) {
                // Copy when the current text arrives, usually within one round trip.
                copyBy = GetTickCount64() + 3000;
                notice = L"Asking the board for its text";
                statusBar();
                if (!textWait || !selection.set)
                    askText();
            } else
                copyNow();
            break;
        case Paste:
            loginFlow.abort();
            if (live) {
                auto s = getText(hwnd);
                bool warn = s.size() > 300 || s.find_first_of(L"\r\n") != s.npos;
                if (warn && MessageBoxW(hwnd, L"Paste multiple lines or a long command into this board?",
                                        L"Confirm paste", MB_YESNO | MB_DEFBUTTON2) != IDYES)
                    break;
                std::wstring clean;
                for (size_t i = 0; i < s.size(); i++) {
                    auto c = s[i];
                    if (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n')
                        continue;
                    if (c == '\n' || c == '\r')
                        clean += L'\r';
                    else if (c == '\t' || (c >= 32 && (c < 127 || c >= 160)))
                        clean += c;
                }
                auto encoded = encodeInput(clean, board.profile);
                if (mode.bracketed)
                    send("\x1b[200~" + encoded + "\x1b[201~");
                else
                    send(encoded);
            }
            break;
        case Top:
            scroll(history);
            break;
        case Bottom:
            scroll(-offset);
            break;
        case Present:
            vsync = !vsync;
            InvalidateRect(surface, nullptr, FALSE);
            break;
        case Bell:
            bell = !bell;
            break;
        case Info:
            alert(L"TAF Relay Native 0.11.0    /    " + renderer->name() +
                  L"\n\nCtrl+Shift+D    Directory\nCtrl+Shift+N    Another window\nCtrl+Shift+W    Hang "
                  L"up\nCtrl+Shift+Enter    Fullscreen\nCtrl+Shift+C / V    Copy visible text / "
                  L"Paste\nCtrl+Shift+H    Keyboard help\nCtrl+Plus / Minus / 0    Zoom fit grid / "
                  L"Reset\nShift+PgUp / PgDn    Scrollback\nShift+Home / End    Oldest / "
                  L"Live\nCtrl+Shift+F / G    Find / Earlier match\nCtrl+Shift+U / R    Upload / Receive "
                  L"ZMODEM\nDrag to select, Alt+drag for a rectangle. Ctrl+click opens links.\n\nRight-click "
                  L"for options. Hold Shift when a board captures the mouse. "
                  L"Unmapped function keys go to the board. In RIP mode, click a button or type its hotkey."
                  L"\nCtrl+Shift+L    Redial     Ctrl+Shift+S    Save PNG     Ctrl+Shift+I    Session details"
                  L"\nCtrl+Shift+J    File transfers in all tabs"
                  L"\nCtrl+Shift+T / Q    New / close tab     Ctrl+Tab    Next     Alt+1–9    Switch"
                  L"\nCtrl+Shift+B / O    Record / open replay     Ctrl+Shift+P    Pause login     Esc    "
                  L"Cancel"
                  L"\nCtrl+Shift+X / Y    Split side by side / stacked    K    Switch panes    Z    Unsplit"
                  L"\nHome    F2 Boards    F3 Mail    F4 Scripts    F5 Gallery    F6 Replay    F7 Transfers"
                  L"\nCtrl+Shift+F8    Menu scripts    Ctrl+Shift+P    Pause or resume    Esc    Cancel"
                  L"\nCtrl+Shift+A    ANSI gallery     Ctrl+Shift+E    Board preferences"
                  L"\nAudio blocks played with signal    " +
                  std::to_wstring(audio.audible.load()));
            break;
        }
    }
    void menu(POINT pt) {
        if (desk.overlay || (localView() && desk.page==1 && desk.post.composing()))
            return;
        auto m = CreatePopupMenu();
        auto item = [&](int id, const wchar_t *label, UINT flags = 0) {
            AppendMenuW(m, MF_STRING | flags, id, label);
        };
        item(Open, L"Directory\tCtrl+Shift+D", link ? MF_GRAYED : 0);
        item(Reconnect, L"Redial\tCtrl+Shift+L", link || replay.active() ? MF_GRAYED : 0);
        item(ArtViewer, L"ANSI gallery…\tCtrl+Shift+A");
        item(BoardPrefs, L"Keys and preferences…\tCtrl+Shift+E",
             replay.active() || (landing && !desk.failed && (desk.page || desk.matches.empty())) ? MF_GRAYED : 0);
        item(Inspect, L"Session details\tCtrl+Shift+I", landing ? MF_GRAYED : 0);
        if (host) {
            item(AddTab, L"New tab\tCtrl+Shift+T");
            item(CloseTab, L"Close tab\tCtrl+Shift+Q");
            auto panes = CreatePopupMenu();
            AppendMenuW(m, MF_POPUP, UINT_PTR(panes), L"Split view");
            AppendMenuW(panes, MF_STRING, SplitAcross, L"Side by side\tCtrl+Shift+X");
            AppendMenuW(panes, MF_STRING, SplitDown, L"Top and bottom\tCtrl+Shift+Y");
            AppendMenuW(panes, MF_STRING, OtherPane, L"Focus other pane\tCtrl+Shift+K");
            AppendMenuW(panes, MF_STRING, OnePane, L"Single pane\tCtrl+Shift+Z");
        }
        item(NewWindow, L"New window\tCtrl+Shift+N");
        item(Drop, link ? L"Hang up\tCtrl+Shift+W" : L"Home", landing ? MF_GRAYED : 0);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        auto sessions = CreatePopupMenu();
        AppendMenuW(m, MF_POPUP, reinterpret_cast<UINT_PTR>(sessions), L"Login and recording");
        auto option = [&](UINT id, const wchar_t *s, bool allowed) {
            AppendMenuW(sessions, MF_STRING | (allowed ? 0 : MF_GRAYED), id, s);
        };
        option(KeyFile, L"SSH identity file…", !landing && !replay.active() && board.ssh);
        option(Passwords, L"Saved passwords…", !landing && !replay.active() && board.ssh);
        option(ScriptEditor, L"Menu scripts…\tCtrl+Shift+F8", landing || live);
        option(LoginEditor, L"Login steps for next call…", !landing && !replay.active());
        option(PauseLogin, loginFlow.paused() ? L"Resume login\tCtrl+Shift+P" : L"Pause login\tCtrl+Shift+P",
               loginFlow.active());
        option(AbortLogin, L"Cancel login\tEsc", loginFlow.active());
        AppendMenuW(sessions, MF_SEPARATOR, 0, nullptr);
        option(RecordCall, writing ? L"Stop recording\tCtrl+Shift+B" : L"Record screen…\tCtrl+Shift+B",
               writing || canRecord());
        option(PlayFile, L"Open recording…\tCtrl+Shift+O", !link);
        item(FindTextCmd, L"Find in scrollback\tCtrl+Shift+F", live || (!link && archive) ? 0 : MF_GRAYED);
        item(FindAgain, L"Earlier match\tCtrl+Shift+G", live || (!link && archive) ? 0 : MF_GRAYED);
        item(Copy, selection.set ? L"Copy selection\tCtrl+Shift+C" : L"Copy visible text\tCtrl+Shift+C");
        item(Paste, L"Paste\tCtrl+Shift+V", live ? 0 : MF_GRAYED);
        item(Bottom, L"Return to live\tShift+End", offset ? 0 : MF_GRAYED);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        auto sub = [&](const wchar_t *label, UINT flags = 0) {
            auto h = CreatePopupMenu();
            AppendMenuW(m, MF_POPUP | flags, reinterpret_cast<UINT_PTR>(h), label);
            return h;
        };
        auto capture = sub(L"Save screen", visible.cells.empty() ? MF_GRAYED : 0);
        AppendMenuW(capture, MF_STRING, SavePng, L"PNG image...\tCtrl+Shift+S");
        AppendMenuW(capture, MF_STRING, SaveText, L"UTF-8 text...");
        AppendMenuW(capture, MF_STRING, SaveAnsi, L"ANSI with colors...");
        auto view = sub(L"Fonts and CRT");
        constexpr const wchar_t *faces[] = {L"Automatic",    L"System",      L"VGA 8×16", L"EGA 8×14",
                                            L"Commodore 64", L"Amiga Topaz", L"Atari ST"};
        for (int i = 0; i < 7; i++)
            AppendMenuW(view, MF_STRING | (face == i ? MF_CHECKED : 0), Face + i, faces[i]);
        AppendMenuW(view, MF_SEPARATOR, 0, nullptr);
        for (int i = 0; i < 3; i++)
            AppendMenuW(view, MF_STRING | ((effects & (1u << i)) ? MF_CHECKED : 0), ScreenLines + i,
                        i == 0   ? L"Scanlines"
                        : i == 1 ? L"Bloom"
                                 : L"Phosphor persistence");
        auto speed = sub(L"Baud emulation");
        for (int i = 0; i < int(std::size(speeds)); i++)
            AppendMenuW(speed, MF_STRING | (rate == speeds[i] ? MF_CHECKED : 0), Rate + i,
                        i ? std::to_wstring(speeds[i]).c_str() : L"Unlimited");
        auto sound = sub(L"Sound");
        AppendMenuW(sound, MF_STRING, Quiet, L"Stop playback and clear cache");
        AppendMenuW(sound, MF_STRING | (bell ? MF_CHECKED : 0), Bell, L"Terminal bell");
        AppendMenuW(sound, MF_STRING | (audio.enabled ? MF_CHECKED : 0), AudioOn,
                    L"ANSI music and board effects");
        AppendMenuW(sound, MF_STRING | (audio.fm ? MF_CHECKED : 0), VoiceFM, L"FM voice for ANSI music");
        for (int b : {SendBase, ReceiveBase}) {
            auto m2 = sub(b == SendBase ? L"Upload files" : L"Receive files",
                          live && !files.active() ? 0 : MF_GRAYED);
            for (int i = 0; i < 5; i++)
                AppendMenuW(m2, MF_STRING, b + i, protocolNames[i]);
        }
        item(Transfers, L"Transfer manager\tCtrl+Shift+J");
        if (files.active())
            item(AbortFiles, L"Cancel transfer\tEsc");
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        item(Full, L"Fullscreen\tCtrl+Shift+Enter", fullscreen ? MF_CHECKED : 0);
        item(Present, L"Vertical sync", vsync ? MF_CHECKED : 0);

        item(Info, L"Shortcuts and display\tCtrl+Shift+H");
        item(Quit, L"Quit\tAlt+F4");
        int id =
            TrackPopupMenu(m, TPM_LEFTALIGN | TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(m);
        if (id)
            command(id);
    }
    bool key(MSG &msg) {
        auto vk = msg.wParam;
        bool up = msg.message == WM_KEYUP || msg.message == WM_SYSKEYUP;
        if (files.active() && vk == VK_ESCAPE) {
            if (!up)
                files.stop();
            return true;
        }
        if (!up) {
            unsigned m = mods();
            bool repeat = !!(msg.lParam & (1LL << 30));
            if(desk.scene.active())endTransition();
            if(landing && desk.page==1 && desk.post.composing())return replyKey(vk,m,repeat);
            if (desk.overlay && m == 2 && vk == VK_F4)
                return false;
            if (m == 5 && vk == VK_F8) {
                if (!repeat)
                    scriptView();
                return true;
            }
            if (!m && vk == VK_ESCAPE && scriptFlow.active()) {
                scriptFlow.abort();
                statusBar();
                return true;
            }
            if (localKey(vk, m, repeat))
                return true;
            if (live && scriptFlow.active() && !(m == 5 && vk == 'P') && vk != VK_SHIFT && vk != VK_CONTROL &&
                vk != VK_MENU)
                scriptFlow.abort();
            if (!m && replay.active() && replayKey(vk))
                return true;
            if (!m && vk == VK_ESCAPE && loginFlow.active()) {
                command(AbortLogin);
                return true;
            }
            if (live && !stopping && !mode.kitty && !files.active() && preferences.resolve(unsigned(vk), m)) {
                auto id = callId;
                loginFlow.abort();
                auto payload = prefs::invoke(host ? host : hwnd, preferences, board, vk, m,
                                             !!(msg.lParam & (1LL << 30)), mode.appCursor);
                if (payload && !payload->empty() && id == callId && !mode.kitty && !loginFlow.active())
                    send(*payload);
                return true;
            }
            // Legacy keypad and PETSCII paths return early after sending.
            if (!m && live && vk != VK_CAPITAL)
                loginFlow.abort();
            if (m == 5 && (vk == 'F' || vk == 'G' || vk == 'U' || vk == 'R')) {
                if (!(msg.lParam & (1LL << 30)))
                    command(vk == 'F'   ? FindTextCmd
                            : vk == 'G' ? FindAgain
                            : vk == 'U' ? SendBase + 3
                                        : ReceiveBase + 3);
                return true;
            }
            if (live && !mode.kitty && !m) {
                if (Board::commodore(board.profile) || board.profile == 5) {
                    int at = board.profile == 5;
                    const int controls[][2] = {{13, 155}, {20, 126}, {145, 28}, {17, 29},
                                               {157, 30}, {29, 31},  {19, 125}};
                    constexpr int codes[] = {VK_RETURN, VK_BACK, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_HOME};
                    for (int i = 0; i < 7; i++)
                        if (vk == unsigned(codes[i])) {
                            send(std::string(1, char(controls[i][at])));
                            return true;
                        }
                }
                if (mode.appKeypad) {
                    char final = vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9          ? char('p' + vk - VK_NUMPAD0)
                                 : vk == VK_RETURN && (msg.lParam & (1 << 24)) ? 'M'
                                 : vk == VK_ADD                                ? 'k'
                                 : vk == VK_SUBTRACT                           ? 'm'
                                 : vk == VK_MULTIPLY                           ? 'j'
                                 : vk == VK_DIVIDE                             ? 'o'
                                 : vk == VK_DECIMAL                            ? 'n'
                                                                               : 0;
                    if (final) {
                        send(std::string("\x1bO") + final);
                        return true;
                    }
                }
                if (vk == VK_RETURN && mode.newline) {
                    send("\r\n");
                    return true;
                }
                if (vk == VK_BACK && (board.profile == 3 || board.profile == 6 || board.profile == 11)) {
                    send("\b");
                    return true;
                }
            }
            if (m == 5) {
                int action = vk == 'D'         ? Open
                             : vk == 'X'       ? SplitAcross
                             : vk == 'Y'       ? SplitDown
                             : vk == 'K'       ? OtherPane
                             : vk == 'Z'       ? OnePane
                             : vk == 'A'       ? ArtViewer
                             : vk == 'E'       ? BoardPrefs
                             : vk == 'J'       ? Transfers
                             : vk == 'P'       ? PauseLogin
                             : vk == 'O'       ? PlayFile
                             : vk == 'B'       ? RecordCall
                             : vk == 'L'       ? Reconnect
                             : vk == 'S'       ? SavePng
                             : vk == 'I'       ? Inspect
                             : vk == 'N'       ? NewWindow
                             : vk == 'C'       ? Copy
                             : vk == 'V'       ? Paste
                             : vk == 'W'       ? Drop
                             : vk == VK_RETURN ? Full
                             : vk == 'H'       ? Info
                                               : 0;
                if (action) {
                    if (!(msg.lParam & (1LL << 30)))
                        command(action);
                    return true;
                }
            }
            if (m == 1 && (vk == VK_PRIOR || vk == VK_NEXT || vk == VK_HOME || vk == VK_END)) {
                scroll(vk == VK_PRIOR  ? size.rows - 1
                       : vk == VK_NEXT ? 1 - size.rows
                       : vk == VK_HOME ? history.load()
                                       : -offset.load());
                return true;
            }
            if ((m & 4) && !(m & 2) &&
                (vk == VK_OEM_PLUS || vk == VK_OEM_MINUS || vk == VK_ADD || vk == VK_SUBTRACT || vk == '0')) {
                command(vk == '0' ? Reset : vk == VK_OEM_PLUS || vk == VK_ADD ? More : Less);
                return true;
            }
            if (!link && vk == VK_RETURN) {
                if (!((msg.lParam >> 30) & 1))
                    start();
                return true;
            }
        }
        if (!up && live && mods() && vk != VK_SHIFT && vk != VK_MENU && vk != VK_CONTROL && vk != VK_CAPITAL)
            loginFlow.abort();
        return !desk.overlay && live && keys.handle(vk, msg.lParam, up, mode.appCursor);
    }
    int lastX = 1, lastY = 1;
    void pointerReport(int button, int x, int y, bool up) {
        if (mode.sgr || mode.pixel)
            send("\x1b[<" + std::to_string(button) + ";" + std::to_string(x) + ";" + std::to_string(y) +
                 (up ? "m" : "M"));
        else if (x <= 223 && y <= 223)
            send(std::string("\x1b[M") + char(32 + (up ? 3 : button)) + char(32 + x) + char(32 + y));
    }
    void releasePointer() {
        int b = std::exchange(mouseButton, -1);
        if (b >= 0 && mode.mouse)
            pointerReport(b, lastX, lastY, true);
    }
    void mouse(UINT msg, WPARAM w, LPARAM l) {
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        bool wheel = msg == WM_MOUSEWHEEL, move = msg == WM_MOUSEMOVE;
        if (wheel)
            ScreenToClient(surface, &pt);
        if (localView()) {
            if (desk.scene.active() && !move)endTransition();
            if (wheel) {
                desk.move(GET_WHEEL_DELTA_WPARAM(w) > 0 ? -3 : 3);
                welcome();
            }
            if (msg == WM_RBUTTONUP && !desk.overlay) {
                ClientToScreen(surface, &pt);
                menu(pt);
            }
            int id = desk.hit(pt.x / size.cw, pt.y / size.ch);
            if (msg == WM_LBUTTONDOWN)
                desk.held = id;
            if (msg == WM_LBUTTONUP && std::exchange(desk.held, 0) == id)
                localAction(id);
            return;
        }
        if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN)
            scriptFlow.abort();
        if (replay.active()) {
            if (msg == WM_RBUTTONUP) {
                ClientToScreen(surface, &pt);
                menu(pt);
            }
            if (msg == WM_LBUTTONUP)
                replayKey(VK_SPACE);
            if (wheel)
                replayKey(GET_WHEEL_DELTA_WPARAM(w) > 0 ? VK_RIGHT : VK_LEFT);
            return;
        }
        if (msg == WM_LBUTTONDOWN)
            loginFlow.abort();
        if (!wheel && ripMouse(msg, pt))
            return;
        if (!wheel && !landing && !visible.cells.empty() &&
            (selection.drag || !mode.mouse || down(VK_SHIFT) || down(VK_CONTROL))) {
            int x = std::clamp(int(pt.x) / size.cw, 0, visible.cols - 1),
                y = std::clamp(int(pt.y) / size.ch, 0, visible.rows - 1);
            if (msg == WM_LBUTTONDOWN) {
                if (down(VK_CONTROL)) {
                    auto target = linkAt(visible, x, y);
                    if (!target.empty() && MessageBoxW(hwnd, target.c_str(), L"Open this web address?",
                                                       MB_YESNO | MB_DEFBUTTON2) == IDYES)
                        ShellExecuteW(hwnd, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    return;
                }
                selection = {x, y, x, y, true, true, down(VK_MENU)};
                textView = false;
                askText();
                SetCapture(surface);
                InvalidateRect(surface, nullptr, FALSE);
                return;
            }
            if (msg == WM_LBUTTONUP && down(VK_CONTROL) && !selection.drag && mouseButton < 0)
                return;
            if (selection.drag && (move || msg == WM_LBUTTONUP)) {
                selection.x2 = x;
                selection.y2 = y;
                if (msg == WM_LBUTTONUP) {
                    selection.drag = false;
                    ReleaseCapture();
                }
                InvalidateRect(surface, nullptr, FALSE);
                return;
            }
        }
        if (!live || !mode.mouse || (down(VK_SHIFT) && mouseButton < 0)) {
            if (wheel)
                scroll(GET_WHEEL_DELTA_WPARAM(w) > 0 ? 3 : -3);
            if (msg == WM_RBUTTONUP) {
                ClientToScreen(surface, &pt);
                menu(pt);
            }
            if (msg == WM_LBUTTONUP && (landing || !link))
                start();
            return;
        }
        bool up = msg == WM_LBUTTONUP || msg == WM_RBUTTONUP || msg == WM_MBUTTONUP;
        int b = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP   ? 0
                : msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP ? 1
                                                               : 2;
        if (wheel)
            b = GET_WHEEL_DELTA_WPARAM(w) > 0 ? 64 : 65;
        else if (move) {
            if (mode.mouse < 1002 || (mouseButton < 0 && mode.mouse != 1003))
                return;
            b = 32 + (mouseButton < 0 ? 3 : mouseButton);
        } else if (up) {
            if (mouseButton != b)
                return;
            mouseButton = -1;
            ReleaseCapture();
        } else {
            mouseButton = b;
            SetCapture(surface);
        }
        int x = 1 + std::clamp(int(pt.x), 0, size.cols * size.cw - 1) / (mode.pixel ? 1 : size.cw);
        int y = 1 + std::clamp(int(pt.y), 0, size.rows * size.ch - 1) / (mode.pixel ? 1 : size.ch);
        lastX = x;
        lastY = y;
        pointerReport(b | int(mods()) * 4, x, y, up);
    }
};

LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto *a = (App *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_NCCREATE) {
        a = static_cast<App *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams);
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)a);
        if (a && !a->hwnd)
            a->hwnd = h;
    }
    if (!a)
        return DefWindowProcW(h, m, w, l);
    bool child = h != a->hwnd;
    if (a->host && (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN) &&
        GetFocus() != a->hwnd && IsWindowVisible(a->hwnd))
        SetFocus(a->hwnd);
    if (child) {
        if (m == WM_SETCURSOR && a->localView() && LOWORD(l) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            if (a->desk.hit(pt.x / a->size.cw, pt.y / a->size.ch)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        if (m == WM_SETCURSOR && LOWORD(l) == HTCLIENT && a->canRip() && !down(VK_SHIFT) &&
            !down(VK_CONTROL)) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            if (a->regionAt(pt)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        if (m == WM_CAPTURECHANGED) {
            if (a->ripDown) {
                a->ripDown.reset();
                a->pressed.reset();
                InvalidateRect(h, nullptr, FALSE);
            }
            a->selection.drag = false;
            a->releasePointer();
            return 0;
        }
        if (m == WM_TIMER && w == 2) {
            KillTimer(h, 2);
            if (a->retryPending) {
                a->retryPending = false;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        }
        if (m == WM_ERASEBKGND)
            return 1;
        if (m == WM_PAINT) {
            PAINTSTRUCT ps{};
            BeginPaint(h, &ps);
            a->paint();
            EndPaint(h, &ps);
            return 0;
        }
        if (m >= WM_MOUSEFIRST && m <= WM_MBUTTONUP && m != WM_LBUTTONDBLCLK && m != WM_RBUTTONDBLCLK) {
            a->mouse(m, w, l);
            return 0;
        }
        if (m == WM_CONTEXTMENU)
            return 0;
        return DefWindowProcW(h, m, w, l);
    }
    switch (m) {
    case WM_CREATE:
        try {
            a->init();
        } catch (...) {
            return -1;
        }
        return 0;
    case WM_MOUSEWHEEL:
        a->mouse(m, w, l);
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP: {
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        ClientToScreen(h, &pt);
        a->menu(pt);
        return 0;
    }
    case WM_SIZE:
        a->layout();
        return 0;
    case WM_GETMINMAXINFO: {
        auto p = (MINMAXINFO *)l;
        p->ptMinTrackSize.x = 600;
        p->ptMinTrackSize.y = 430;
        return 0;
    }
    case WM_DPICHANGED: {
        auto r = (RECT *)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER);
        return 0;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(h, &ps);
        if (a->renderer)
            a->status(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_KILLFOCUS:
        a->surrogate = 0;
        a->releasePointer();
        a->keys.release();
        if (a->mode.focus)
            a->report("\x1b[O");
        return 0;
    case WM_SETFOCUS:
        if (a->host)
            SendMessageW(a->host, HostFocus, 0, (LPARAM)a);
        if (a->mode.focus)
            a->report("\x1b[I");
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR: {
        if (a->localChar(wchar_t(w)))
            return 0;
        if (!a->live)
            break;
        if (a->host && !IsWindowVisible(h))
            return 0;
        a->loginFlow.abort();
        auto &surrogate = a->surrogate;
        wchar_t c = wchar_t(w);
        if (m == WM_CHAR && a->canRip() && !down(VK_CONTROL) && !down(VK_MENU)) {
            if (auto hit = ripKey(a->visible, c)) {
                if (!(l & (1LL << 30)))
                    a->activateRip(*hit);
                return 0;
            }
        }
        if (c >= 0xd800 && c <= 0xdbff) {
            surrogate = c;
            return 0;
        }
        std::wstring text;
        if (m == WM_SYSCHAR)
            text += L'\x1b';
        if (c >= 0xdc00 && c <= 0xdfff && surrogate)
            text += surrogate;
        surrogate = 0;
        text += c;
        a->send(encodeInput(text, a->board.profile));
        return 0;
    }
    case Offer:
        a->endRecord();
        a->scriptFlow.abort();
        a->loginFlow.abort();
        if (a->live && !a->choosing && !a->files.active() && a->files.offered &&
            MessageBoxW(
                a->host ? a->host : h,
                (a->board.display() + L" offered a ZMODEM download. Choose a receiving folder?").c_str(),
                L"Incoming transfer", MB_YESNO | MB_DEFBUTTON2) == IDYES)
            a->command(ReceiveBase + 3);
        a->files.offered = false;
        return 0;
    case WM_DROPFILES:
        a->dropped(reinterpret_cast<HDROP>(w));
        return 0;
    case WM_TIMER:
        if(w==8){a->advanceTransition();return 0;}
        if(w==1 && a->localView() && a->desk.page!=4 && a->desk.settings.stale())a->welcome();
        if (w == 7) {
            if (!a->replay.paused())
                a->playTick();
            return 0;
        }
        if (a->writing && (a->recorder.failed() || a->files.active()))
            a->endRecord();
        if (w == 3) {
            if (a->renderer && a->renderer->fading())
                InvalidateRect(a->surface, nullptr, FALSE);
            return 0;
        }
        if (a->live) {
            auto now = GetTickCount64();
            auto elapsed = now - a->sampleTime;
            if (a->files.active())
                a->statusBar();
            if (elapsed >= 500) {
                auto total = a->received.load();
                a->fps = int((std::exchange(a->framed, 0) * 1000ULL + elapsed / 2) / elapsed);
                a->kibPerSecond = (total - a->sampleBytes) * 1000 / elapsed / 1024;
                a->sampleTime = now;
                a->sampleBytes = total;
                a->statusBar();
            }
        }
        return 0;
    case Update:
        a->take();
        return 0;
    case Verify:
        return a->verify(*reinterpret_cast<std::string *>(l));
    case AskKey:
        if (!a->stopping)
            SshKey::prompt(a->host ? a->host : h, *reinterpret_cast<SshKey::Prompt *>(l));
        return 0;
    case UseSaved:
        if (a->stopping)
            return IDCANCEL;
        return MessageBoxW(a->host ? a->host : h,
                           (L"Use the saved SSH password for " + a->board.user + L" at " +
                            a->board.address() + L"?\n\nChoose No to type a different password.")
                               .c_str(),
                           L"Relay   /   Sign in", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    case Ask:
        if (!a->stopping)
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_PASS), a->host ? a->host : h,
                            Challenge::proc, l);
        return 0;
    case Online:
        if (!a->stopping) {
            a->connectedAt = GetTickCount64();
            a->live = true;
            a->notice.clear();
            a->statusBar();
        }
        return 0;
    case Done:
        a->finish();
        return 0;
    case BeepMsg:
        if (a->bell && a->live) {
            if (a->audio.enabled && !a->audio.failed)
                a->audio.submit("\a");
            else
                MessageBeep(0xffffffff);
        }
        return 0;
    case WM_CLOSE:
        a->stop(true);
        return 0;
    case WM_DESTROY:
        KillTimer(h, 1);
        a->endRecord();
        a->endReplay();
        if (a->host)
            PostMessageW(a->host, HostGone, 0, (LPARAM)a);
        else
            PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

#include "manager.hpp"
#include "tabs.hpp"

std::string diagnostic(HWND target) {
    std::string report = parseBench(resource(ID_GRID), resource(ID_BITMAP));
    Terminal vt({120, 40, 8, 16});
    Frame frame;
    vt.feed(resource(ID_GRID));
    vt.snapshot(frame);
    frame.cursor = false;
    Renderer renderer(target, true);
    auto draw = [&]() { check(renderer.draw(frame, 8, 16, false), "Offscreen draw failed"); };
    frame.cells.front() = {U' ', 0xabcdef, 0x1257ad, 0};
    frame.revisions.front()++;
    draw();
    check(renderer.readPixel(4, 4) == 0xff1257ad, "D3D BGRA readback mismatch");
    report += "Renderer: " + bytes(renderer.name()) + "\n";
    report += measure("960x640 one-row update + readback", 120, [&](int n) {
        auto color = 0xff005200u + uint32_t(n);
        frame.cells.front().bg = color & 0xffffff;
        frame.revisions.front()++;
        draw();
        check(renderer.readPixel(4, 4) == color, "Stale row on GPU readback");
    });
    vt.feed(resource(ID_BITMAP));
    vt.snapshot(frame);
    check(frame.images.size() == 1, "Missing TAF texture");
    auto img = std::make_shared<Image>(*frame.images.front());
    img->x = img->y = 0;
    img->cols = 120;
    img->rows = 40;
    frame.images[0] = img;
    report += measure("320x200 texture upload + scale + readback", 120, [&](int n) {
        auto update = std::make_shared<Image>(*img);
        update->pixels[0] = 0xffad2200u + uint32_t(n);
        frame.images[0] = update;
        draw();
        check(renderer.readPixel(0, 0) == update->pixels[0], "Stale image on GPU readback");
    });
    vt.feed("\x1b_Ga=d,d=I,i=731,q=2;\x1b\\");
    vt.snapshot(frame);
    check(frame.images.empty(), "Image retirement failed");
    draw();
    check(renderer.readPixel(4, 4) != 0, "No output after image retirement");
    return report;
}
} // namespace relay
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR args, int show) {
    using namespace relay;
    try {
        std::wstring_view command(args);
        while (!command.empty() && iswspace(command.back()))
            command.remove_suffix(1);
        while (!command.empty() && iswspace(command.front()))
            command.remove_prefix(1);
        if (command == L"--benchmark") {
            auto out = CreateFileW(L"Relay-benchmark.txt", GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                   FILE_ATTRIBUTE_NORMAL, nullptr);
            if (out == INVALID_HANDLE_VALUE)
                return 3;
            HWND target = CreateWindowExW(0, L"STATIC", L"TAF Relay Benchmark", WS_POPUP, 0, 0, 960, 640,
                                          nullptr, nullptr, instance, nullptr);
            int result = 0;
            std::string log;
            try {
                check(target != nullptr, "No offscreen HWND");
                log = diagnostic(target);
                log += "PASS\n";
            } catch (const std::exception &err) {
                log += "ERROR: " + std::string(err.what()) + "\n";
                result = 1;
            }
            DWORD wrote;
            WriteFile(out, log.data(), DWORD(log.size()), &wrote, nullptr);
            CloseHandle(out);
            if (target)
                DestroyWindow(target);
            return result;
        }
        struct Apartment {
            HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            ~Apartment() {
                if (SUCCEEDED(hr))
                    CoUninitialize();
            }
        } apartment;
        WNDCLASSW wc{};
        wc.hInstance = instance;
        wc.lpfnWndProc = wndProc;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(ID_RELAY));
        wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
        wc.lpszClassName = L"Relay.Native";
        if (!RegisterClassW(&wc))
            return 2;
        wc.lpszClassName = L"Relay.Surface";
        wc.hbrBackground = nullptr;
        if (!RegisterClassW(&wc))
            return 2;
        wc.lpszClassName = L"Relay.Tabs";
        wc.lpfnWndProc = TabHost::proc;
        if (!RegisterClassW(&wc))
            return 2;
        TabHost host;
        int width = std::min(GetSystemMetrics(SM_CXSCREEN) - 30, MulDiv(1160, GetDpiForSystem(), 96));
        int height = std::min(GetSystemMetrics(SM_CYSCREEN) - 70, MulDiv(760, GetDpiForSystem(), 96));
        HWND h =
            CreateWindowExW(0, L"Relay.Tabs", L"TAF Relay Native", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, width, height, nullptr, nullptr, instance, &host);
        if (!h)
            return 2;
        ShowWindow(h, show);
        UpdateWindow(h);
        MSG msg{};
        for (;;) {
            if (!PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                host.waitUI(INFINITE);
                continue;
            }
            if (msg.message == WM_QUIT)
                break;
            if (host.key(msg))
                continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        return int(msg.wParam);
    } catch (...) {
        MessageBoxW(nullptr, L"Unable to initialize the terminal.", L"TAF Relay", MB_ICONERROR);
        return 1;
    }
}
