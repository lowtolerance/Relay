#pragma once
#include "preferences.hpp"
#include "gallery.hpp"

namespace relay::calling {
using Store = prefs::detail::Store;
using Pixels = std::vector<uint32_t>;
constexpr int width = 320, height = 160;
constexpr size_t count = width * height;
inline Store file(const Board &b, bool screen) {
    auto kind = screen ? L"preview-" : L"art-";
    return Store(L"Relay/directory/v1/" + std::wstring(kind) + prefs::detail::identity(b), kind);
}
inline bool save(const Board &b, bool screen, const Pixels &pixels) {
    return b.valid() && pixels.size() == count &&
           file(b, screen).writeBytes(
               std::string(reinterpret_cast<const char *>(pixels.data()), count * sizeof(uint32_t)));
}
inline bool load(const Board &b, bool screen, Pixels &pixels) {
    auto data = file(b, screen).readBytes();
    if (!data || data->size() != count * sizeof(uint32_t))
        return false;
    pixels.resize(count);
    memcpy(pixels.data(), data->data(), data->size());
    SecureZeroMemory(data->data(), data->size());
    return true;
}
inline bool listed(const Board &b) {
    if (!b.valid())
        return false;
    auto key = prefs::detail::identity(b);
    for (auto &entry : Directory{}.boards)
        if (prefs::detail::identity(entry) == key)
            return true;
    return false;
}
inline bool enabled(const Board &b) {
    return b.valid() && readConfig(L"CaptureOnHangup", b.infoKey()) == L"1";
}
inline bool allow(const Board &b, bool on) {
    if (!b.valid() || !writeConfig(L"CaptureOnHangup", b.infoKey(), on ? L"1" : nullptr))
        return false;
    return on || file(b, true).erase();
}
inline bool clear(const Board &b) {
    return writeConfig(L"Calls", b.infoKey(), nullptr) && file(b, true).erase();
}
inline bool forget(const Board &b) {
    return allow(b, false) && clear(b) && file(b, false).erase();
}
struct Stats {
    uint64_t calls = 0, seconds = 0, received = 0;
    std::wstring date;
    explicit Stats(const Board &b) {
        std::wistringstream input(readConfig(L"Calls", b.infoKey()));
        input >> calls >> seconds >> received;
        std::getline(input >> std::ws, date);
    }
    bool add(const Board &b, uint64_t duration, uint64_t bytes) {
        if (!b.valid())
            return false;
        SYSTEMTIME t{};
        GetLocalTime(&t);
        wchar_t stamp[40]{};
        swprintf_s(stamp, L"%04d-%02d-%02d   %02d:%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute);
        date = stamp;
        ++calls;
        seconds += duration;
        received += bytes;
        auto row = std::to_wstring(calls) + L" " + std::to_wstring(seconds) + L" " +
                   std::to_wstring(received) + L" " + date;
        return writeConfig(L"Calls", b.infoKey(), row.c_str());
    }
};
inline void capture(const Board &b, Renderer &renderer, const Frame &frame, int cw, int ch) {
    if (!enabled(b) || frame.cells.empty())
        return;
    const int w = frame.cols * cw, h = frame.rows * ch;
    if (w <= 0 || h <= 0 || uint64_t(w) * h > 16777216)
        return;
    Pixels full;
    if (!renderer.capture(frame, cw, ch, full) || full.size() != size_t(w) * h)
        return;
    Pixels thumb(count, 0xff08101a);
    const int tw = std::clamp(MulDiv(w, height, h), 1, width);
    const int th = std::clamp(MulDiv(h, width, w), 1, height);
    for (int y = 0; y < th; ++y)
        for (int x = 0; x < tw; ++x) {
            // Area average so an 80-column menu retains its color blocks when small.
            unsigned red = 0, green = 0, blue = 0, n = 0;
            int x0 = x * w / tw, y0 = y * h / th;
            for (int v = y0; v < std::max(y0 + 1, (y + 1) * h / th); ++v)
                for (int u = x0; u < std::max(x0 + 1, (x + 1) * w / tw); ++u) {
                    uint32_t c = full[v * w + u];
                    red += (c >> 16) & 255;
                    green += (c >> 8) & 255;
                    blue += c & 255;
                    ++n;
                }
            thumb[(y + (height - th) / 2) * width + x + (width - tw) / 2] =
                0xff000000 | ((red / n) << 16) | ((green / n) << 8) | (blue / n);
        }
    SecureZeroMemory(full.data(), full.size() * 4);
    if (!save(b, true, thumb))
        file(b, true).erase();
}
inline void draw(DRAWITEMSTRUCT &item, const Board &b) {
    HDC dc = item.hDC;
    RECT r = item.rcItem;
    int w = r.right - r.left, h = r.bottom - r.top;
    int old = SaveDC(dc);
    SetDCBrushColor(dc, RGB(12, 20, 33));
    FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
    SetBkMode(dc, TRANSPARENT);
    auto label = [&](int y, const std::wstring &s, COLORREF c, bool title = false) {
        HFONT f = CreateFontW(-MulDiv(title ? 19 : 13, h, 350), 0, 0, 0, title ? FW_SEMIBOLD : FW_NORMAL, 0,
                              0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        auto prev = SelectObject(dc, f);
        RECT line{w / 17, MulDiv(y, h, 350), w - w / 17, h};
        SetTextColor(dc, c);
        DrawTextW(dc, s.c_str(), -1, &line, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(dc, prev);
        DeleteObject(f);
    };
    Pixels pixels;
    bool screen = enabled(b) && load(b, true, pixels);
    bool art = !screen && b.valid() && load(b, false, pixels);
    static const auto sample = []() {
        Pixels p;
        gallery::thumbnail({}, width, height, p);
        return p;
    }();
    auto &source = screen || art ? pixels : sample;
    if (source.size() == count) {
        BITMAPINFO info{{sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB}};
        SetStretchBltMode(dc, COLORONCOLOR);
        StretchDIBits(dc, 0, 0, w, MulDiv(h, 140, 350), 0, 0, width, height, source.data(), &info,
                      DIB_RGB_COLORS, SRCCOPY);
    }
    constexpr auto accent = RGB(102, 238, 198), ink = RGB(232, 242, 252), muted = RGB(151, 179, 206);
    label(151, screen ? L"LAST SCREEN" : art ? L"BOARD ART" : L"RELAY   /   DIRECTORY", accent);
    label(173, b.name.empty() ? b.host.empty() ? L"New board" : b.host : b.name, ink, true);
    label(202, b.valid() ? b.display() : L"Enter connection details", muted);
    if (b.valid()) {
        Stats s(b);
        label(237, s.calls ? L"Last call    " + s.date : L"No calls yet", ink);
        label(262,
              std::to_wstring(s.calls) + (s.calls == 1 ? L" call" : L" calls") + L"    /    " +
                  std::to_wstring(s.seconds / 3600) + L"h " + std::to_wstring(s.seconds / 60 % 60) + L"m " +
                  std::to_wstring(s.seconds % 60) + L"s online",
              muted);
        label(287,
              std::to_wstring(s.received < 1024 ? s.received : s.received / 1024) +
                  (s.received < 1024 ? L" bytes received" : L" KiB received"),
              muted);
        label(315, enabled(b) ? L"Last screen enabled" : L"Screen saving off", accent);
    }
    RestoreDC(dc, old);
}
inline void panel(HWND d, const Board &b, int action, DRAWITEMSTRUCT *item) {
    if (item) {
        draw(*item, b);
        return;
    }
    bool ok = true;
    if (b.valid())
        switch (action) {
        case IN_ART: {
            wchar_t buf[4096]{};
            OPENFILENAMEW choice{sizeof(choice)};
            choice.hwndOwner = d;
            choice.lpstrFile = buf;
            choice.nMaxFile = std::size(buf);
            choice.lpstrFilter = L"ANSI artwork\0*.ans;*.asc;*.diz;*.nfo;*.txt\0\0";
            choice.Flags = OFN_DONTADDTORECENT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
            if (GetOpenFileNameW(&choice)) {
                Pixels data;
                ok = gallery::thumbnail(buf, width, height, data) && save(b, false, data);
                if (ok && enabled(b))
                    MessageBoxW(d,
                                L"Saved. The last screen takes priority over artwork until you turn off "
                                L"screen saving.",
                                L"Board art", MB_OK);
            }
            break;
        }
        case IN_CLEARART:
            ok = file(b, false).erase();
            break;
        case IN_PREVIEW: {
            bool yes = IsDlgButtonChecked(d, action) == BST_CHECKED;
            if (!yes ||
                MessageBoxW(d,
                            (L"Keep an encrypted thumbnail of the last screen on " + b.display() +
                             L"? It may include private messages or other sensitive text. Anyone using this "
                             L"Windows login can see it in Relay. Turning this off deletes the thumbnail.")
                                .c_str(),
                            L"Last screen", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES)
                ok = allow(b, yes);
            break;
        }
        case IN_RESETSTATS:
            if (MessageBoxW(d,
                            L"Clear call counts, time, received bytes and the saved screen for this entry?",
                            L"Call history", MB_YESNO | MB_DEFBUTTON2) == IDYES)
                ok = clear(b);
            break;
        }
    if (!ok)
        MessageBoxW(d, L"Unable to read the artwork or update the stored data.", L"Board directory",
                    MB_ICONWARNING);
    for (int id : {IN_ART, IN_CLEARART, IN_PREVIEW, IN_RESETSTATS, IN_PREFS})
        EnableWindow(GetDlgItem(d, id), b.valid());
    CheckDlgButton(d, IN_PREVIEW, enabled(b) ? BST_CHECKED : BST_UNCHECKED);
    InvalidateRect(GetDlgItem(d, IN_CARD), nullptr, FALSE);
}
} // namespace relay::calling
