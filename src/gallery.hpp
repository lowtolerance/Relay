#pragma once
#include "terminal.hpp"
#include "retro.hpp"
#include <filesystem>
#include <string_view>
#include <utility>
#ifdef _WIN32
#include "renderer.hpp"
#include <commdlg.h>
#include <commctrl.h>
#else
#include <fstream>
#endif

namespace relay::gallery {
using Path = std::filesystem::path;
constexpr size_t maxBytes = 2 * 1024 * 1024;

struct Art {
    std::string title, author, group, date, font, comments;
    std::string stream;
    int cols = 80, lines = 0, type = 1;
    bool sauce = false, ice = false;
    int rows() const { return lines ? std::clamp(lines, 1, 50) : 25; }
};

// Keep the graphics subset of ANSI. No APC/OSC/DCS, audio, device queries,
// terminal modes, or remote actions. Cap the total cost of erasing/scrolling
// even when the file contains millions of cheap-to-encode form feeds.
inline bool sanitize(std::string_view raw, Art &art) {
    auto &out = art.stream;
    out.reserve(raw.size());
    int64_t budget = 64000000;
    const int page = art.cols * art.rows();
    const bool unixLines = raw.find('\r') == raw.npos;
    for (size_t i = 0; i < raw.size();) {
        const auto start = i;
        char c = raw[i++];
        if (c != '\x1b') {
            if (c == 0 || c == '\a')
                continue;
            if (c == '\f')
                budget -= page;
            if (c == '\n') {
                budget -= art.cols + art.rows();
                if (unixLines)
                    out += '\r';
            }
            out += c;
        } else if (i < raw.size()) {
            char esc = raw[i++];
            if (esc == '[') {
                bool simple = true;
                while (i < raw.size() && raw[i] >= ' ' && raw[i] <= '?') {
                    simple &= (raw[i] >= '0' && raw[i] <= '9') || raw[i] == ';';
                    ++i;
                }
                if (i == raw.size())
                    break;
                if (raw[i] == '\x1b')
                    continue;
                char op = raw[i++];
                if (!simple || i - start > 128 || std::string_view("ABCDEFGHJKXdfmsu").find(op) == raw.npos)
                    continue;
                if (op == 'J')
                    budget -= page;
                if (op == 'K' || op == 'X')
                    budget -= art.cols;
                out.append(raw.substr(start, i - start));
            } else if (esc == '7' || esc == '8')
                out.append(raw.substr(start, 2));
            else if (esc == '_' || esc == ']' || esc == 'P' || esc == '^' || esc == 'X') {
                while (i < raw.size()) {
                    char b = raw[i++];
                    if ((b == '\a' && esc == ']') || (b == '\\' && raw[i - 2] == '\x1b'))
                        break;
                }
            }
        }
        if (budget < 0)
            return false;
    }
    return !out.empty();
}

inline bool parse(std::string_view data, Art &result) {
    if (data.empty() || data.size() > maxBytes)
        return false;
    Art art;
    if (data.size() >= 128 && data.substr(data.size() - 128, 7) == "SAUCE00") {
        const auto footer = data.substr(data.size() - 128);
        data.remove_suffix(128);
        auto byte = [&](size_t i) { return uint32_t(uint8_t(footer[i])); };
        auto word = [&](size_t i) { return byte(i) | (byte(i + 1) << 8); };
        auto clean = [](std::string_view text) {
            text = text.substr(0, text.find('\0'));
            while (!text.empty() && text.back() == ' ')
                text.remove_suffix(1);
            std::string value(text);
            for (char &c : value)
                if (uint8_t(c) < 32 || c == 127)
                    c = ' ';
            return value;
        };
        // SAUCE Character data, ASCII / ANSI / ANSiMation.
        if (byte(94) != 1 || byte(95) > 2 || word(96) > 320)
            return false;
        art.sauce = true;
        art.title = clean(footer.substr(7, 35));
        art.author = clean(footer.substr(42, 20));
        art.group = clean(footer.substr(62, 20));
        art.date = clean(footer.substr(82, 8));
        art.type = int(byte(95));
        if (word(96))
            art.cols = int(word(96));
        art.lines = int(word(98));
        art.ice = (byte(105) & 1) != 0;
        art.font = clean(footer.substr(106, 22));
        if (auto count = byte(104)) {
            const size_t n = 5 + 64 * count;
            if (data.size() < n || data.substr(data.size() - n, 5) != "COMNT")
                return false;
            auto lines = data.substr(data.size() - n + 5);
            for (unsigned i = 0; i < count; ++i) {
                if (i)
                    art.comments += "\r\n";
                art.comments += clean(lines.substr(i * 64, 64));
            }
            data.remove_suffix(n);
        }
        // The footer and COMNT positions are authoritative. Older encoders
        // sometimes count the DOS EOF marker in FileSize or leave it zero.
        const auto length = word(90) | (word(92) << 16);
        if (length > data.size())
            return false;
    }
    if (data.ends_with('\x1a'))
        data.remove_suffix(1);
    if (!sanitize(data, art))
        return false;
    result = std::move(art);
    return true;
}

class Player {
    std::unique_ptr<Terminal> term;
    size_t pos = 0;
    Art art;

  public:
    explicit Player(Art value) : art(std::move(value)) { seek(0); }
    const Art &info() const { return art; }
    size_t position() const { return pos; }
    size_t length() const { return art.stream.size(); }
    int history() const { return term->historySize(); }
    void seek(size_t target) {
        target = std::min(target, length());
        if (!term || target < pos) {
            term = std::make_unique<Terminal>(Options{art.cols, art.rows(), 8, 16, true, false, 16});
            pos = 0;
        }
        if (target != pos)
            term->feed(std::string_view(art.stream).substr(pos, target - pos));
        pos = target;
    }
    void snapshot(Frame &out, int offset = 0) const {
        // Replayed pages can reuse terminal revision numbers.
        out.revisions.clear();
        term->snapshot(out, offset);
        out.cursor = false;
    }
};

#ifdef _WIN32
inline bool readArt(const Path &path, Art &out) {
    if (path.empty()) {
        HMODULE module = GetModuleHandleW(nullptr);
        HRSRC id = FindResourceW(module, MAKEINTRESOURCEW(870), MAKEINTRESOURCEW(10));
        if (!id)
            return false;
        HGLOBAL handle = LoadResource(module, id);
        auto bytes = handle ? static_cast<const char *>(LockResource(handle)) : nullptr;
        return bytes && parse({bytes, SizeofResource(module, id)}, out);
    }
    const auto &s = path.native();
    if (s.size() < 4 || s.size() > 1024 || s.find(L'\0') != s.npos || s[1] != L':' || s[2] != L'\\' ||
        !((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'a' && s[0] <= L'z')) ||
        s.find_first_of(L"/:*?<>\"|", 2) != s.npos)
        return false;
    auto ext = path.extension().native();
    if (_wcsicmp(ext.c_str(), L".ans") && _wcsicmp(ext.c_str(), L".asc") && _wcsicmp(ext.c_str(), L".nfo") &&
        _wcsicmp(ext.c_str(), L".diz") && _wcsicmp(ext.c_str(), L".txt"))
        return false;
    wchar_t device[1024]{};
    if (!QueryDosDeviceW(path.root_name().c_str(), device, 1024) ||
        !std::wstring_view(device).starts_with(L"\\Device\\HarddiskVolume"))
        return false;
    auto root = path.root_path();
    UINT drive = GetDriveTypeW(root.c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE)
        return false;
    // Keep every directory pinned and reject links and cloud placeholders.
    struct Pins {
        HANDLE list[64]{};
        int count = 0;
        ~Pins() {
            while (count)
                CloseHandle(list[--count]);
        }
    } pins;
    for (const auto &part : path.relative_path()) {
        auto &name = part.native();
        if (name.empty() || name.back() == L'.' || name.back() == L' ' || pins.count == 64)
            return false;
        root /= part;
        bool file = root == path;
        std::wstring literal = L"\\\\?\\" + root.native();
        HANDLE h =
            CreateFileW(literal.c_str(), file ? GENERIC_READ : FILE_READ_ATTRIBUTES,
                        file ? FILE_SHARE_READ : (FILE_SHARE_READ | FILE_SHARE_WRITE), nullptr, OPEN_EXISTING,
                        FILE_FLAG_OPEN_REPARSE_POINT | (file ? 0 : FILE_FLAG_BACKUP_SEMANTICS), nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        pins.list[pins.count++] = h;
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
            (info.dwFileAttributes &
             (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN |
              FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) ||
            bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == file)
            return false;
        if (!file)
            continue;
        if (info.nNumberOfLinks != 1 || info.nFileSizeHigh || info.nFileSizeLow > maxBytes ||
            !info.nFileSizeLow)
            return false;
        std::string bytes(info.nFileSizeLow, 0);
        DWORD read = 0;
        return ReadFile(h, bytes.data(), info.nFileSizeLow, &read, nullptr) && read == info.nFileSizeLow &&
               parse(bytes, out);
    }
    return false;
}
#else
inline bool readArt(const Path &path, Art &out) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)))
        return false;
    const auto size = std::filesystem::file_size(path, ec);
    if (!size || size > maxBytes || ec)
        return false;
    std::string bytes(size, 0);
    return std::ifstream(path, std::ios::binary).read(bytes.data(), size) && parse(bytes, out);
}
#endif

// Directory previews reuse Relay's VGA masks without creating an additional
// swap chain. Box sampling keeps thin strokes visible at small icon sizes.
inline bool thumbnail(const Path &path, int width, int height, std::vector<uint32_t> &pixels) {
    pixels.clear();
    if (width < 1 || height < 1 || width > 2048 || height > 2048)
        return false;
    Art art;
    if (!readArt(path, art))
        return false;
    Player player(std::move(art));
    player.seek(player.length());
    Frame frame;
    player.snapshot(frame, player.history());
    std::vector<retro::Mask> masks;
    masks.reserve(frame.cells.size());
    for (auto &cell : frame.cells)
        masks.push_back(retro::lookup(1, cell.ch));
    const int w = frame.cols * 8, h = frame.rows * 16;
    const int tw = std::clamp(height * w / h, 1, width), th = std::clamp(width * h / w, 1, height);
    pixels.assign(size_t(width) * height, 0xff000000);
    for (int y = 0; y < th; y++)
        for (int x = 0; x < tw; x++) {
            int left = x * w / tw, top = y * h / th;
            int right = std::max(left + 1, (x + 1) * w / tw), bottom = std::max(top + 1, (y + 1) * h / th);
            unsigned r = 0, g = 0, b = 0;
            for (int sy = top; sy < bottom; sy++)
                for (int sx = left; sx < right; sx++) {
                    int index = (sy / 16) * frame.cols + sx / 8;
                    const auto &c = frame.cells[index];
                    auto m = masks[index];
                    auto p = m.row && m.sample(sx % 8, sy % 16, 8, 16) ? c.fg : c.bg;
                    r += (p >> 16) & 255;
                    g += (p >> 8) & 255;
                    b += p & 255;
                }
            unsigned n = (right - left) * (bottom - top);
            pixels[(y + (height - th) / 2) * width + x + (width - tw) / 2] =
                0xff000000 | (r / n << 16) | (g / n << 8) | b / n;
        }
    return true;
}
} // namespace relay::gallery

#ifdef _WIN32
namespace relay::gallery {
enum Control { File = 871, Previous, Next, Play, Rewind, Finish, Rate, Details, Canvas };
inline std::wstring cpText(std::string_view s) {
    std::wstring text(s.size(), 0);
    if (!s.empty())
        MultiByteToWideChar(437, 0, s.data(), int(s.size()), text.data(), int(s.size()));
    return text;
}

class Window {
    HWND window{}, surface{};
    HFONT regular{}, bold{};
    UINT dpi = 96;
    int cw = 8, offset = 0, speed = 3;
    static constexpr int baud[] = {1200, 2400, 9600, 19200, 57600, 115200};
    static constexpr COLORREF dark = RGB(13, 19, 32), mint = RGB(93, 233, 218), soft = RGB(155, 177, 202);
    std::vector<Path> files{Path{}};
    size_t index = 0;
    std::unique_ptr<Player> player;
    std::unique_ptr<Renderer> renderer;
    Frame frame;
    RECT timeline{};
    bool playing = false;
    ULONGLONG last = 0, partial = 0;
    int px(int n) const { return MulDiv(n, dpi, 96); }
    HWND item(int id) const { return GetDlgItem(window, id); }
    void fonts() {
        dpi = GetDpiForWindow(window);
        auto font = [&](int height, int weight) {
            return CreateFontW(-px(height), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                               OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                               L"Segoe UI");
        };
        DeleteObject(regular);
        DeleteObject(bold);
        regular = font(14, FW_NORMAL);
        bold = font(16, FW_SEMIBOLD);
    }
    void layout() {
        if (!player || !surface || IsIconic(window))
            return;
        RECT rect{};
        GetClientRect(window, &rect);
        const int w = rect.right, h = rect.bottom;
        auto button = [&](int id, int x, int y, int width) {
            MoveWindow(item(id), x, y, px(width), px(31), TRUE);
        };
        button(File, w - px(100), px(15), 82);
        button(Details, w - px(195), px(15), 88);
        button(Previous, w - px(282), px(15), 37);
        button(Next, w - px(240), px(15), 37);
        button(Play, px(18), h - px(47), 80);
        button(Rewind, px(105), h - px(47), 72);
        button(Finish, px(184), h - px(47), 72);
        button(Rate, w - px(137), h - px(47), 119);
        timeline = {px(18), h - px(69), w - px(18), h - px(55)};
        const int top = px(61), area = h - top - px(80);
        cw = std::max(1, std::min({(w - 2 * px(10)) / frame.cols, area / (frame.rows * 2), 128}));
        int sw = cw * frame.cols, sh = 2 * cw * frame.rows;
        renderer->resize();
        MoveWindow(surface, (w - sw) / 2, top + (area - sh) / 2, sw, sh, TRUE);
        InvalidateRect(window, nullptr, FALSE);
        InvalidateRect(surface, nullptr, FALSE);
    }
    static void fill(HDC dc, RECT r, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    }
    void label(HDC dc, RECT box, std::wstring text, COLORREF color, HFONT font, UINT align = DT_LEFT) {
        SetTextColor(dc, color);
        SetBkMode(dc, TRANSPARENT);
        HGDIOBJ old = SelectObject(dc, font);
        DrawTextW(dc, text.c_str(), -1, &box,
                  align | DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER | DT_NOPREFIX);
        SelectObject(dc, old);
    }
    void paint() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(window, &ps);
        RECT r{};
        GetClientRect(window, &r);
        int w = r.right, h = r.bottom;
        fill(dc, ps.rcPaint, dark);
        if (player) {
            const auto &a = player->info();
            std::wstring title = cpText(a.title);
            if (title.empty())
                title = files[index].filename().wstring();
            if (!a.author.empty())
                title += L"   /   " + cpText(a.author);
            label(dc, {px(18), px(6), w - px(293), px(33)}, title, RGB(235, 244, 255), bold);
            auto caption = std::to_wstring(index + 1) + L" of " + std::to_wstring(files.size()) + L"     " +
                           std::to_wstring(a.cols) + L" \u00d7 " +
                           std::to_wstring(a.lines ? a.lines : frame.rows) + L"     CP437" +
                           (a.ice ? L"     iCE" : L"") + (a.type == 2 ? L"     ANSiMation" : L"");
            label(dc, {px(18), px(32), w - px(293), px(53)}, caption, soft, regular);
            RECT bar = timeline;
            bar.top += px(5);
            bar.bottom -= px(5);
            fill(dc, bar, RGB(43, 62, 84));
            bar.right = bar.left + LONG((bar.right - bar.left) * player->position() / player->length());
            fill(dc, bar, mint);
            fill(dc, {bar.right - px(2), timeline.top + px(2), bar.right + px(2), timeline.bottom - px(2)},
                 mint);
            auto status = std::to_wstring(player->position() * 100 / player->length()) + L"%";
            if (player->history())
                status +=
                    L"     Line " + std::to_wstring(1 + player->history() - offset) + L"     Scroll to read";
            else
                status += L"     Click timeline to seek";
            label(dc, {px(270), h - px(47), w - px(151), h - px(16)}, status, soft, regular);
        }
        EndPaint(window, &ps);
    }
    void drawButton(const DRAWITEMSTRUCT &d) {
        auto dc = d.hDC;
        bool primary = d.CtlID == Play, disabled = d.itemState & ODS_DISABLED;
        auto color = primary ? mint : RGB(34, 48, 69);
        if (d.itemState & ODS_SELECTED)
            color = primary ? RGB(57, 189, 175) : RGB(49, 77, 101);
        fill(dc, d.rcItem, color);
        wchar_t text[48]{};
        GetWindowTextW(d.hwndItem, text, 48);
        label(dc, d.rcItem, text,
              primary    ? dark
              : disabled ? RGB(92, 113, 139)
                         : RGB(228, 237, 247),
              regular, DT_CENTER);
        if (d.itemState & ODS_FOCUS) {
            auto box = d.rcItem;
            InflateRect(&box, -3, -3);
            DrawFocusRect(dc, &box);
        }
    }
    void refresh() {
        player->snapshot(frame, offset);
        InvalidateRect(surface, nullptr, FALSE);
        RECT area{};
        GetClientRect(window, &area);
        area.top = timeline.top;
        InvalidateRect(window, &area, FALSE);
    }
    void running(bool enabled) {
        if (enabled) {
            last = GetTickCount64();
            partial = 0;
            enabled = SetTimer(window, 1, 16, nullptr) != 0;
        } else
            KillTimer(window, 1);
        playing = enabled;
        SetWindowTextW(item(Play), enabled                                            ? L"Pause"
                                   : player && player->position() == player->length() ? L"Replay"
                                                                                      : L"Play");
    }
    void jump(size_t position, bool resume) {
        offset = 0;
        player->seek(position);
        running(resume && position < player->length());
        refresh();
    }
    void tick() {
        if (!playing)
            return;
        const auto now = GetTickCount64();
        partial += std::min<ULONGLONG>(now - last, 250) * baud[speed];
        last = now;
        size_t bytes = size_t(partial / 10000);
        partial %= 10000;
        if (!bytes)
            return;
        player->seek(player->position() + bytes);
        if (player->position() == player->length())
            running(false);
        refresh();
    }
    bool load(size_t n) {
        Art art;
        if (n >= files.size() || !readArt(files[n], art))
            return false;
        index = n;
        player = std::make_unique<Player>(std::move(art));
        offset = 0;
        bool animate = player->info().type == 2;
        jump(animate ? 0 : player->length(), animate);
        if (!animate && player->history()) {
            offset = player->history();
            refresh();
        }
        SetWindowTextW(window, (L"Relay   /   ANSI gallery   /   " +
                                (n ? files[n].filename().wstring() : std::wstring(L"Signal.ans")))
                                   .c_str());
        EnableWindow(item(Previous), files.size() > 1);
        EnableWindow(item(Next), files.size() > 1);
        layout();
        return true;
    }
    void failure() {
        MessageBoxW(window,
                    L"Select a local .ans, .asc, .nfo, .diz or .txt file up to 2 MiB.\n"
                    L"Relay skips links, online files, invalid SAUCE records and unsupported formats.",
                    L"Relay   /   Cannot open artwork", MB_ICONWARNING);
    }
    void choose() {
        std::vector<wchar_t> paths(65536);
        OPENFILENAMEW ofn{sizeof(OPENFILENAMEW)};
        ofn.hwndOwner = window;
        ofn.lpstrFile = paths.data();
        ofn.nMaxFile = DWORD(paths.size());
        ofn.lpstrFilter = L"ANSI and CP437 art\0*.ans;*.asc;*.nfo;*.diz;*.txt\0\0";
        ofn.lpstrTitle = L"Choose up to 128 artworks";
        ofn.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST |
                    OFN_NOCHANGEDIR | OFN_DONTADDTORECENT | OFN_NODEREFERENCELINKS;
        bool resume = playing;
        running(false);
        if (!GetOpenFileNameW(&ofn)) {
            running(resume);
            return;
        }
        Path first(paths.data());
        auto next = paths.data() + first.native().size() + 1;
        std::vector<Path> chosen{Path{}};
        if (!*next)
            chosen.push_back(first);
        else
            while (*next && chosen.size() <= 128) {
                chosen.push_back(first / next);
                next += wcslen(next) + 1;
            }
        files.swap(chosen);
        if (!load(1)) {
            failure();
            files.erase(files.begin() + 1);
            if (files.size() == 1) {
                files.swap(chosen);
                running(resume);
            } else
                load(0);
        }
    }
    void details() {
        const auto &a = player->info();
        std::wstring text = a.sauce ? L"SAUCE 00   /   Character art" : L"No SAUCE record";
        auto add = [&](const wchar_t *name, const std::string &field) {
            if (!field.empty())
                text += std::wstring(L"\r\n") + name + L"\t" + cpText(field);
        };
        add(L"Title", a.title);
        add(L"Author", a.author);
        add(L"Group", a.group);
        add(L"Date", a.date);
        add(L"Font", a.font);
        if (!a.comments.empty()) {
            text += L"\r\n\r\n" + cpText(a.comments.substr(0, 700));
            if (a.comments.size() > 700)
                text += L"\u2026";
        }
        text += L"\r\n\r\nCtrl+O opens files. Left and Right switch artworks.\r\n"
                L"Space toggles playback. B changes the speed.\r\n"
                L"Home rewinds. End finishes.\r\n"
                L"Use the wheel or Page Up and Page Down to scroll.";
        MessageBoxW(window, text.c_str(), L"Relay   /   Artwork information", MB_OK);
    }
    void rateLabel() { SetWindowTextW(item(Rate), (std::to_wstring(baud[speed]) + L" baud").c_str()); }
    void command(int id) {
        if (!player)
            return;
        SetFocus(window);
        switch (id) {
        case File:
            choose();
            break;
        case Previous:
        case Next: {
            if (files.size() <= 1)
                break;
            size_t n = (index + (id == Next ? 1 : files.size() - 1)) % files.size();
            if (!load(n)) {
                if (n) {
                    files.erase(files.begin() + n);
                    if (n < index)
                        --index;
                    EnableWindow(item(Previous), files.size() > 1);
                    EnableWindow(item(Next), files.size() > 1);
                    InvalidateRect(window, nullptr, FALSE);
                }
                failure();
            }
            break;
        }
        case Details:
            details();
            break;
        case Play:
            if (playing)
                running(false);
            else
                jump(player->position() == player->length() ? 0 : player->position(), true);
            break;
        case Rewind:
            jump(0, playing);
            break;
        case Finish:
            jump(player->length(), false);
            break;
        case Rate:
            speed = (speed + 1) % int(std::size(baud));
            rateLabel();
            break;
        }
    }
    void scroll(int amount) {
        if (!player || !player->history())
            return;
        running(false);
        offset = std::clamp(offset + amount, 0, player->history());
        refresh();
    }
    static LRESULT CALLBACK canvasProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        auto self = reinterpret_cast<Window *>(data);
        if (m == WM_PAINT) {
            PAINTSTRUCT ps{};
            BeginPaint(h, &ps);
            if (self->player && self->renderer)
                self->renderer->draw(self->frame, self->cw, self->cw * 2, false);
            EndPaint(h, &ps);
            return 0;
        }
        if (m == WM_ERASEBKGND)
            return 1;
        if (m == WM_LBUTTONDOWN) {
            SetFocus(self->window);
            return 0;
        }
        if (m == WM_MOUSEWHEEL)
            return SendMessageW(self->window, m, w, l);
        return DefSubclassProc(h, m, w, l);
    }
    bool create(const Path &path) {
        fonts();
        auto instance = GetModuleHandleW(nullptr);
        const wchar_t *labels[] = {L"Open\u2026", L"\u2039", L"\u203a", L"Play",
                                   L"Rewind",     L"Finish", L"",       L"Info"};
        for (int id = File; id < Canvas; id++) {
            HWND btn = CreateWindowExW(0, L"BUTTON", labels[id - File], WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                       0, 0, 1, 1, window, (HMENU)INT_PTR(id), instance, nullptr);
            if (!btn)
                return false;
        }
        rateLabel();
        surface = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_NOTIFY, 0, 0, 1, 1, window,
                                  (HMENU)INT_PTR(Canvas), instance, nullptr);
        if (!surface || !SetWindowSubclass(surface, canvasProc, 1, DWORD_PTR(this)))
            return false;
        renderer = std::make_unique<Renderer>(surface);
        renderer->style(1, 0);
        if (!path.empty())
            files.push_back(path);
        if (!load(files.size() - 1)) {
            if (files.size() == 1)
                return false;
            files.pop_back();
            if (!load(0))
                return false;
            PostMessageW(window, WM_APP + 1, 0, 0);
        }
        return true;
    }
    LRESULT proc(UINT m, WPARAM w, LPARAM l) {
        switch (m) {
        case WM_CREATE:
            return create(*static_cast<Path *>(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams)) ? 0
                                                                                                      : -1;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {px(622), px(374)};
            return 0;
        case WM_DPICHANGED: {
            fonts();
            auto r = reinterpret_cast<RECT *>(l);
            SetWindowPos(window, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layout();
            return 0;
        }
        case WM_SIZE:
            layout();
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            paint();
            return 0;
        case WM_DRAWITEM:
            drawButton(*reinterpret_cast<DRAWITEMSTRUCT *>(l));
            return TRUE;
        case WM_COMMAND:
            if (HIWORD(w) == BN_CLICKED)
                command(LOWORD(w));
            return 0;
        case WM_TIMER:
            if (w == 1)
                tick();
            return 0;
        case WM_MOUSEWHEEL:
            scroll(3 * GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA);
            return 0;
        case WM_LBUTTONDOWN: {
            SetFocus(window);
            POINT p{short(LOWORD(l)), short(HIWORD(l))};
            if (player && PtInRect(&timeline, p)) {
                size_t n = player->length() * (p.x - timeline.left) /
                           std::max(1L, timeline.right - timeline.left - 1);
                jump(n, playing);
            }
            return 0;
        }
        case WM_KEYDOWN:
            switch (w) {
            case VK_ESCAPE:
                DestroyWindow(window);
                return 0;
            case VK_SPACE:
                if (!(l & (1LL << 30)))
                    command(Play);
                return 0;
            case VK_LEFT:
                command(Previous);
                return 0;
            case VK_RIGHT:
                command(Next);
                return 0;
            case VK_HOME:
                command(Rewind);
                return 0;
            case VK_END:
                command(Finish);
                return 0;
            case VK_F1:
                command(Details);
                return 0;
            case 'B':
                command(Rate);
                return 0;
            case VK_PRIOR:
                scroll(frame.rows - 1);
                return 0;
            case VK_NEXT:
                scroll(1 - frame.rows);
                return 0;
            case 'O':
                if (GetKeyState(VK_CONTROL) < 0)
                    command(File);
                return 0;
            }
            break;
        case WM_APP + 1:
            failure();
            return 0;
        case WM_DESTROY:
            KillTimer(window, 1);
            renderer.reset();
            return 0;
        }
        return DefWindowProcW(window, m, w, l);
    }
    ~Window() {
        DeleteObject(regular);
        DeleteObject(bold);
    }

  public:
    static LRESULT CALLBACK dispatch(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto self = reinterpret_cast<Window *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (m == WM_NCCREATE) {
            self = new (std::nothrow) Window;
            if (!self)
                return FALSE;
            self->window = h;
            self->dpi = GetDpiForWindow(h);
            SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(self));
        }
        if (m == WM_NCDESTROY) {
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            delete self;
            self = nullptr;
        }
        if (!self)
            return DefWindowProcW(h, m, w, l);
        try {
            return self->proc(m, w, l);
        } catch (...) {
            if (m == WM_CREATE)
                return -1;
            PostMessageW(h, WM_CLOSE, 0, 0);
            return 0;
        }
    }
};

inline HWND open(HWND owner, const Path &initial = {}) {
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"Relay.Gallery";
    wc.lpfnWndProc = Window::dispatch;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return nullptr;
    UINT dpi = owner ? GetDpiForWindow(owner) : GetDpiForSystem();
    MONITORINFO monitor{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &monitor);
    RECT bounds = monitor.rcWork;
    int width = std::min<int>(bounds.right - bounds.left, MulDiv(940, dpi, 96));
    int height = std::min<int>(bounds.bottom - bounds.top, MulDiv(748, dpi, 96));
    Path copy = initial;
    HWND h = CreateWindowExW(0, wc.lpszClassName, L"Relay   /   ANSI gallery",
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, (bounds.left + bounds.right - width) / 2,
                             (bounds.top + bounds.bottom - height) / 2, width, height, owner, nullptr,
                             wc.hInstance, &copy);
    if (h) {
        ShowWindow(h, SW_SHOWNORMAL);
        UpdateWindow(h);
    }
    return h;
}
} // namespace relay::gallery
#endif
