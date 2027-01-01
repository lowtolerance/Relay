#pragma once
#include "keyboard.hpp"
#include "terminal.hpp"
#include <commdlg.h>
#include <shellapi.h>
#include <filesystem>
#include <mutex>
#include <optional>
namespace relay {
struct Search {
    std::wstring input;
    std::mutex guard;
    std::wstring request, needle;
    int previous = -1, matchCol = -1;
    static INT_PTR CALLBACK dialog(HWND d, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_INITDIALOG) {
            SetWindowLongPtrW(d, DWLP_USER, l);
            SetDlgItemTextW(d, IN_FIND, reinterpret_cast<Search *>(l)->input.c_str());
            SendDlgItemMessageW(d, IN_FIND, EM_SETLIMITTEXT, 160, 0);
            SendDlgItemMessageW(d, IN_FIND, EM_SETSEL, 0, -1);
            return TRUE;
        }
        if (m == WM_COMMAND && LOWORD(w) == IDOK) {
            wchar_t value[161]{};
            if (!GetDlgItemTextW(d, IN_FIND, value, 161))
                return TRUE;
            reinterpret_cast<Search *>(GetWindowLongPtrW(d, DWLP_USER))->input = value;
            EndDialog(d, 1);
            return TRUE;
        }
        if (m == WM_COMMAND && LOWORD(w) == IDCANCEL) {
            EndDialog(d, 0);
            return TRUE;
        }
        return FALSE;
    }
    void find(HWND hwnd, bool repeat) {
        if ((!repeat || input.empty()) &&
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_FIND), hwnd, dialog,
                            (LPARAM)this) != 1)
            return;
        std::lock_guard g(guard);
        request = input;
    }
    struct Hit {
        int offset = -1, y = 0, x = 0, n = 0;
    };
    std::optional<Hit> scan(Terminal &t) {
        std::wstring q;
        {
            std::lock_guard g(guard);
            q.swap(request);
        }
        if (q.empty())
            return {};
        int h = t.historySize();
        Frame f;
        t.snapshot(f);
        int rows = f.rows;
        bool again = q == needle && previous >= 0;
        Hit best, wrap;
        int chosen = -1, wrapped = -1;
        int col = -1, wcol = -1;
        for (int off = 0;;) {
            for (int y = f.rows - 1; y >= 0; y--) {
                int line = off + rows - 1 - y;
                if (line > h + rows - 1)
                    break;
                auto text = rowText(f, y, 0, f.cols - 1);
                for (int len = int(text.size()); len > 0;) {
                    int x = FindStringOrdinal(FIND_FROMEND, text.data(), len, q.data(), int(q.size()), TRUE);
                    if (x < 0)
                        break;
                    len = x;
                    int left = 0, right = 0;
                    for (int i = 0, p = 0; i < f.cols; i++) {
                        auto &c = f.cells[y * f.cols + i];
                        if (c.attr & 32)
                            continue;
                        int count = c.ch > 65535 ? 2 : 1;
                        for (auto z : c.mark)
                            if (z)
                                count += z > 65535 ? 2 : 1;
                        if (p <= x)
                            left = i;
                        if (p < x + int(q.size()))
                            right = i + (c.attr & 16 ? 1 : 0);
                        p += count;
                    }
                    Hit v{off, y, left, right - left + 1};
                    if (wrap.offset < 0) {
                        wrap = v;
                        wrapped = line;
                        wcol = x;
                    }
                    if (!again || line > previous || (line == previous && x < matchCol)) {
                        best = v;
                        chosen = line;
                        col = x;
                        break;
                    }
                }
                if (best.offset >= 0)
                    break;
            }
            if (best.offset >= 0 || off >= h)
                break;
            off = std::min(h, off + rows);
            t.snapshot(f, off);
        }
        if (best.offset < 0) {
            best = wrap;
            chosen = wrapped;
            col = wcol;
        }
        needle = q;
        previous = chosen;
        matchCol = col;
        return best;
    }
};
struct Area {
    int x = 0, y = 0, x2 = 0, y2 = 0;
    bool set = false, drag = false, rectangle = false;
    std::pair<int, int> span(int row, int cols) const {
        if (!set || row < std::min(y, y2) || row > std::max(y, y2))
            return {0, -1};
        if (rectangle || y == y2)
            return {std::min(x, x2), std::max(x, x2)};
        return {row == std::min(y, y2) ? (y < y2 ? x : x2) : 0,
                row == std::max(y, y2) ? (y > y2 ? x : x2) : cols - 1};
    }
    std::wstring text(const Frame &f) const {
        std::wstring s;
        for (int r = std::max(0, std::min(y, y2)); r <= std::min(f.rows - 1, std::max(y, y2)); ++r) {
            auto [a, b] = span(r, f.cols);
            auto line = rowText(f, r, a, b);
            if (!rectangle)
                while (!line.empty() && line.back() == L' ')
                    line.pop_back();
            if (r > std::min(y, y2))
                s += L"\r\n";
            s += line;
        }
        return s;
    }
    void mark(Frame &f) const {
        for (int row = 0; row < f.rows; row++) {
            auto [a, b] = span(row, f.cols);
            if (b < 0)
                continue;
            for (int i = std::max(a, 0); i <= std::min(b, f.cols - 1); i++) {
                auto &c = f.cells[row * f.cols + i];
                c.bg = 0x72e4d2;
                c.fg = 0x0c1827;
            }
            f.revisions[row] = (1ULL << 63) | ((f.revisions[row] & ((1ULL << 43) - 1)) << 20) |
                               (uint64_t(a) << 10) | uint64_t(b);
        }
    }
};
inline std::wstring linkAt(const Frame &f, int x, int y) {
    if (x < 0 || x >= f.cols || y < 0 || y >= f.rows)
        return {};
    auto id = f.cells[y * f.cols + x].link;
    std::wstring s;
    if (id && f.links && id <= f.links->size())
        s = wide((*f.links)[id - 1]);
    else {
        auto part = rowText(f, y, 0, x - 1), row = rowText(f, y, 0, f.cols - 1);
        auto split = L" \t\r\n<>\"│";
        if (part.size() >= row.size() || std::wcschr(split, row[part.size()]))
            return {};
        auto r = row.find_first_of(split, part.size()), l = row.find_last_of(split, part.size()) + 1;
        s = row.substr(l, r - l);
        while (!s.empty() && std::wcschr(L".,;:!)]", s.back()))
            s.pop_back();
    }
    if (s.size() > 2048 || (!s.starts_with(L"https://") && !s.starts_with(L"http://")))
        return {};
    for (auto ch : s)
        if (ch <= 32 || ch == 127 || ch == '"' || ch == '\\' || (ch >= 0x202a && ch <= 0x202e) ||
            (ch >= 0x2066 && ch <= 0x2069))
            return {};
    return s;
}
inline std::string encodeInput(std::wstring_view value, int profile) {
    auto data = bytes(value, profile == 3 || profile == 6 || profile == 11);
    if (profile >= 7 && profile <= 9) {
        data.clear();
        for (auto c : value)
            data += char(c > (profile == 7 ? 127 : 255) ? '?' : c);
    }
    if (Board::commodore(profile) || profile == 5) {
        data.clear();
        for (auto c : value) {
            if (Board::commodore(profile)) {
                if (c >= 'a' && c <= 'z')
                    c -= 32;
                else if (c >= 'A' && c <= 'Z')
                    c += 128;
                else if (c == 8)
                    c = 20;
            } else if (c == 13)
                c = 155;
            else if (c == 8)
                c = 126;
            data += char(c > 255 ? '?' : c);
        }
    }
    return data;
}
} // namespace relay
