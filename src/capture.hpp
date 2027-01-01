#pragma once
#ifdef _WIN32
#include "renderer.hpp"
#include <commdlg.h>
#include <cwchar>
#endif
#include "model.hpp"
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <zlib.h>

namespace relay::capture {
// No remote control strings, link targets or screen history leave the frame.
inline void append(std::string &s, char32_t cp) {
    if (cp < 32 || (cp >= 127 && cp <= 159) || cp == 0x61c || cp == 0x200e ||
        cp == 0x200f || (cp >= 0x2028 && cp <= 0x202e) ||
        (cp >= 0x2066 && cp <= 0x2069) || cp == 0xfeff ||
        (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) cp = 0xfffd;
    auto tail = [&](unsigned shift) {s += char(0x80 | ((cp >> shift) & 63));};
    if (cp < 0x80) s += char(cp);
    else if (cp < 0x800) {s += char(0xc0 | (cp >> 6)); tail(0);}
    else if (cp < 0x10000) {s += char(0xe0 | (cp >> 12)); tail(6); tail(0);}
    else {s += char(0xf0 | (cp >> 18)); tail(12); tail(6); tail(0);}
}
inline std::string text(const Frame &f, bool ansi) {
    if (f.cols <= 0 || f.rows <= 0 || f.cols > 16384 || f.rows > 16384 ||
        uint64_t(f.cols) * f.rows > 1048576 || f.cells.size() < size_t(f.cols)*f.rows) return {};
    std::vector<uint8_t> covered(size_t(f.cols)*f.rows,0);
    // Terminal pixels under opaque graphics are not visible. In particular,
    // never reveal the text that preceded a full-screen graphics application.
    for (auto &im : f.images) {
        if (!im || im->x < 0 || im->y < 0 || im->x >= f.cols || im->y >= f.rows ||
            im->cols <= 0 || im->rows <= 0) continue;
        int cols = std::min(f.cols-im->x, im->cols);
        int rows = std::min(f.rows-im->y, im->rows);
        for (int y=0; y<rows; ++y)
            std::fill_n(covered.data()+size_t(im->y+y)*f.cols+im->x, cols, uint8_t(1));
    }
    std::string s;
    auto rgb = [&](uint32_t c) {
        for (unsigned shift : {16u,8u,0u}) {
            s += ';'; s += std::to_string((c >> shift) & 255);
        }
    };
    const Cell blank{};
    for (int y=0; y<f.rows; ++y) {
        if (y) s += "\r\n";
        int prev = -1;
        uint32_t fg = 0, bg = 0;
        for (int x=0; x<f.cols; ++x) {
            size_t i = size_t(y)*f.cols+x;
            bool wide = (f.cells[i].attr & 16) && x+1 < f.cols && (f.cells[i+1].attr & 32);
            bool hidden = covered[i] || (wide && covered[i+1]);
            auto &c = hidden || (f.cells[i].attr & 32) ? blank : f.cells[i];
            int attr = (c.attr & 15) | (c.link ? 2 : 0);
            if (ansi && (prev != attr || fg != c.fg || bg != c.bg)) {
                prev = attr; fg = c.fg; bg = c.bg;
                s += "\033[0";
                if (attr & 1) s += ";1";
                if (attr & 2) s += ";4";
                if (attr & 4) s += ";3";
                if (attr & 8) s += ";9";
                s += ";38;2"; rgb(fg);
                s += ";48;2"; rgb(bg);
                s += 'm';
            }
            append(s, c.ch);
            for (auto mark : c.mark) if (mark) append(s, mark);
            if (wide && !hidden) ++x;
        }
        if (ansi) s += "\033[0m";
        else while (!s.empty() && s.back()==' ') s.pop_back();
    }
    return s;
}
inline std::string png(const std::vector<uint32_t> &pixels, int width, int height) {
    if (width < 1 || height < 1 || width > 16384 || height > 16384 ||
        uint64_t(width)*height > 16777216 || pixels.size() != size_t(width)*height) return {};
    std::string out("\x89PNG\r\n\x1a\n",8);
    auto be = [&](uint32_t n) {
        for (unsigned i : {24u,16u,8u,0u}) out += char(n >> i);
    };
    auto checksum = [&](size_t n) {
        be(uint32_t(crc32(0, reinterpret_cast<const Bytef*>(out.data()+out.size()-n), uInt(n))));
    };
    be(13); out += "IHDR"; be(uint32_t(width)); be(uint32_t(height));
    out.append("\x08\x02\0\0\0",5); checksum(17); // 8-bit RGB
    z_stream z{};
    if (deflateInit(&z,Z_BEST_SPEED) != Z_OK) return {};
    struct Cleanup {z_stream &z; ~Cleanup(){deflateEnd(&z);}} cleanup{z};
    std::vector<Bytef> row(1+size_t(width)*3);
    std::vector<Bytef> compressed(65536);
    for (int y=0; y<height; ++y) {
        row[0] = 1; // PNG Sub filter. Calculate deltas on each color component.
        size_t pos = 1;
        uint32_t last = 0;
        for (int x=0; x<width; ++x) {
            uint32_t p = pixels[size_t(y)*width+x];
            for (unsigned shift : {16u,8u,0u}) row[pos++] = Bytef((p >> shift) - (last >> shift));
            last = p;
        }
        z.next_in = row.data(); z.avail_in = uInt(row.size());
        bool final = y+1==height;
        do {
            z.next_out = compressed.data(); z.avail_out = uInt(compressed.size());
            int status = deflate(&z,final ? Z_FINISH : Z_NO_FLUSH);
            if (status != Z_OK && status != Z_STREAM_END) return {};
            size_t n = compressed.size() - z.avail_out;
            if (n) {
                be(uint32_t(n)); out += "IDAT";
                out.append(reinterpret_cast<const char*>(compressed.data()),n);
                checksum(n+4);
            }
            if (status == Z_STREAM_END) break;
        } while (z.avail_in || final);
    }
    be(0); out += "IEND"; checksum(4);
    return out;
}

#ifdef _WIN32
// Publish only after a complete write. A failed capture or full drive never
// truncates an existing destination. No replacement unless explicitly approved.
inline bool publish(const std::wstring &path, std::string_view data, bool replace) {
    size_t slash = path.find_last_of(L"\\/");
    if (slash == path.npos || slash+1 == path.size() || path.find(L':',2)!=path.npos ||
        data.size() > 128*1024*1024) return false;
    auto tmp = path.substr(0, slash+1) + L".Relay-" + std::to_wstring(GetCurrentProcessId()) +
               L"-" + std::to_wstring(GetTickCount64()) + L".tmp";
    HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = (data.empty() || (WriteFile(file, data.data(), DWORD(data.size()), &written, nullptr)
                                  && written == data.size())) && FlushFileBuffers(file);
    if (!CloseHandle(file)) ok = false;
    if (ok && MoveFileExW(tmp.c_str(),path.c_str(),replace ? MOVEFILE_REPLACE_EXISTING : 0)) return true;
    DeleteFileW(tmp.c_str());
    return false;
}
#endif
} // namespace relay::capture

#ifdef _WIN32
namespace relay {
inline bool saveScreen(HWND owner, HWND surface, const Frame &visible, int kind,
                       Renderer *renderer=nullptr, int cw=0, int ch=0) try {
    auto warn = [&](const wchar_t *s) {
        MessageBoxW(owner,s,L"Save terminal screen",MB_OK|MB_ICONWARNING);
        return false;
    };
    if (kind < 0 || kind > 2 || visible.cells.empty()) return warn(L"No terminal screen is available.");
    // Build the snapshot before opening a dialog, which pumps window messages.
    std::string bytes;
    if (kind == 2) {
        RECT area{};
        std::vector<uint32_t> pixels;
        if (!renderer || !surface || !GetClientRect(surface,&area) ||
            !renderer->capture(visible,cw,ch,pixels) ||
            (bytes = capture::png(pixels,area.right,area.bottom)).empty())
            return warn(L"Relay could not capture this terminal image. Try a smaller window.");
    } else bytes = capture::text(visible,kind==1);
    constexpr const wchar_t *filters[] = {
        L"UTF-8 text (*.txt)\0*.txt\0",
        L"UTF-8 ANSI art (*.ans)\0*.ans\0",
        L"PNG image (*.png)\0*.png\0"
    };
    constexpr const wchar_t *extensions[] = {L"txt",L"ans",L"png"};
    std::vector<wchar_t> filename(32768);
    std::wstring initial = std::wstring(L"Relay screen.") + extensions[kind];
    std::copy(initial.begin(),initial.end(),filename.begin());
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = L"Save terminal screen";
    dialog.lpstrFile = filename.data();
    dialog.nMaxFile = DWORD(filename.size());
    dialog.lpstrFilter = filters[kind];
    dialog.lpstrDefExt = extensions[kind];
    dialog.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_DONTADDTORECENT |
                   OFN_NOREADONLYRETURN | OFN_HIDEREADONLY;
    if (!GetSaveFileNameW(&dialog)) {
        if (CommDlgExtendedError()) return warn(L"Could not open the Save As dialog.");
        return false;
    }
    std::wstring path(filename.data());
    size_t dot = path.rfind(L'.');
    if (dot == path.npos || _wcsicmp(path.c_str()+dot+1,extensions[kind]) != 0)
        return warn(L"Use the extension shown for the selected capture format.");
    DWORD attr = GetFileAttributesW(path.c_str());
    bool exists = attr != INVALID_FILE_ATTRIBUTES;
    if (exists) {
        if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_READONLY))
            return warn(L"Choose another file. This destination cannot be replaced.");
        if (MessageBoxW(owner,(L"Replace this existing file?\n\n"+path).c_str(),L"Save terminal screen",
                        MB_YESNO|MB_ICONWARNING|MB_DEFBUTTON2) != IDYES) return false;
    }
    if (!capture::publish(path,bytes,exists))
        return warn(L"Could not save the screen. Check the folder, file name and available space.");
    return true;
} catch (...) {
    MessageBoxW(owner,L"Could not prepare the screen capture.",L"Relay",MB_OK|MB_ICONERROR);
    return false;
}
} // namespace relay
#endif
