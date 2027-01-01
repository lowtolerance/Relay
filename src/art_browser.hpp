#pragma once
#include "gallery.hpp"
#include <algorithm>
#include <array>
#include <cwctype>
#include <map>
#include <optional>
#ifdef _WIN32
#include <shobjidl.h>
#include <wrl/client.h>
#endif

namespace relay::art {
using Path = std::filesystem::path;
constexpr int maxItems = 1024;
constexpr int maxScan = 8192;
constexpr int maxRows = 159;
inline std::wstring folded(std::wstring s) {
    for (auto &c : s)
        c = wchar_t(std::towlower(c));
    return s;
}
inline bool supported(const Path &path, bool explicitFile) {
    const auto ext = folded(path.extension().wstring());
    return ext == L".ans" || ext == L".asc" || ext == L".nfo" || ext == L".diz" ||
           (explicitFile && ext == L".txt");
}
struct Entry {
    Path file;
    std::wstring name;
};
#ifdef _WIN32
// Enumerate only a deliberately selected local folder. Keep each ancestor
// pinned with no delete sharing throughout enumeration. The gallery reader
// checks each selected file independently at preview and playback time.
inline bool list(const Path &path, std::vector<Entry> &found, bool &limited) {
    const auto &s = path.native();
    if (s.size() < 3 || s.size() > 1020 || s[1] != L':' || s[2] != L'\\' ||
        !((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'a' && s[0] <= L'z')) ||
        s.find(L'\0') != s.npos || s.find_first_of(L"/:*?<>\"|", 2) != s.npos)
        return false;
    wchar_t device[1024]{};
    if (!QueryDosDeviceW(path.root_name().c_str(), device, 1024) ||
        !std::wstring_view(device).starts_with(L"\\Device\\HarddiskVolume"))
        return false;
    auto dir = path.root_path();
    const auto drive = GetDriveTypeW(dir.c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE)
        return false;
    struct Guard {
        HANDLE pins[63]{};
        int n = 0;
        HANDLE scan = INVALID_HANDLE_VALUE;
        ~Guard() {
            if (scan != INVALID_HANDLE_VALUE)
                FindClose(scan);
            while (n)
                CloseHandle(pins[--n]);
        }
    } guard;
    constexpr DWORD blocked = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE |
                              FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;
    for (const auto &part : path.relative_path()) {
        auto &name = part.native();
        if (name.empty() || name.back() == L'.' || name.back() == L' ' || guard.n >= 63)
            return false;
        dir /= part;
        auto literal = L"\\\\?\\" + dir.native();
        HANDLE h = CreateFileW(literal.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT |
                               FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        guard.pins[guard.n++] = h;
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(h) != FILE_TYPE_DISK || !GetFileInformationByHandle(h, &info) ||
            (info.dwFileAttributes & blocked) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            return false;
    }
    auto pattern = L"\\\\?\\" + (dir / L"*").native();
    WIN32_FIND_DATAW item{};
    guard.scan = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &item, FindExSearchNameMatch,
                                  nullptr, 0);
    if (guard.scan == INVALID_HANDLE_VALUE)
        return false;
    int count = 0;
    do {
        if (++count > maxScan) {
            limited = true;
            break;
        }
        if ((item.dwFileAttributes & (blocked | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN |
                                      FILE_ATTRIBUTE_SYSTEM)) ||
            item.nFileSizeHigh || !item.nFileSizeLow || item.nFileSizeLow > gallery::maxBytes)
            continue;
        auto file = dir / item.cFileName;
        if (file.native().size() > 1024 || !supported(file, false))
            continue;
        if (found.size() == maxItems) {
            limited = true;
            break;
        }
        found.push_back({std::move(file), item.cFileName});
    } while (FindNextFileW(guard.scan, &item));
    return limited || GetLastError() == ERROR_NO_MORE_FILES;
}
inline Path choose(HWND owner, bool folder) {
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> picker;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(picker.GetAddressOf()))))
        return {};
    FILEOPENDIALOGOPTIONS flags{};
    if (FAILED(picker->GetOptions(&flags)) ||
        FAILED(picker->SetOptions(flags | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR |
                                  FOS_DONTADDTORECENT | FOS_NODEREFERENCELINKS |
                                  (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST))))
        return {};
    COMDLG_FILTERSPEC filter{L"ANSI and text art", L"*.ans;*.asc;*.diz;*.nfo;*.txt"};
    if (!folder && FAILED(picker->SetFileTypes(1, &filter)))
        return {};
    picker->SetTitle(folder ? L"Browse a local ANSI folder" : L"Open local ANSI art");
    ComPtr<IShellItem> item;
    if (FAILED(picker->Show(owner)) || FAILED(picker->GetResult(item.GetAddressOf())))
        return {};
    PWSTR raw = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &raw)))
        return {};
    Path path(raw);
    CoTaskMemFree(raw);
    return path;
}
inline Path samplesDir() {
    wchar_t buf[2048]{};
    auto n = GetModuleFileNameW(nullptr, buf, 2048);
    if (!n || n >= 2048)
        return {};
    Path file(buf);
    // Only the isolated console tests use the source tree layout.
    if (file.parent_path().filename() == L"build" && file.filename() != L"TAF-Relay-Native.exe")
        return file.parent_path().parent_path() / L"assets";
    return file.parent_path();
}
inline std::wstring decode(std::string_view s) { return gallery::cpText(s); }
#else
inline bool list(const Path &path, std::vector<Entry> &found, bool &limited) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!path.is_absolute() || !fs::is_directory(fs::symlink_status(path, ec)))
        return false;
    int count = 0;
    for (fs::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
        if (++count > maxScan) {
            limited = true;
            break;
        }
        auto file = it->path();
        if (!it->is_regular_file(ec) || it->is_symlink(ec) || file.filename().native().starts_with(".") ||
            !supported(file, false))
            continue;
        auto size = it->file_size(ec);
        if (!size || size > gallery::maxBytes)
            continue;
        if (found.size() == maxItems) {
            limited = true;
            break;
        }
        found.push_back({file, file.filename().wstring()});
    }
    return !ec;
}
inline Path samplesDir() { return std::filesystem::absolute("assets"); }
inline std::wstring decode(std::string_view s) { return {s.begin(), s.end()}; }
#endif

struct Browser {
    std::vector<Entry> files;
    std::vector<int> hits;
    std::wstring query, collection;
    int cursor = 0, first = 0, visible = 1, cached = -1;
    bool limited = false, reverse = false, details = false;
    gallery::Art info;
    Frame page;
    std::vector<uint32_t> swatches;
    std::shared_ptr<const Image> preview;
    bool valid() const { return unsigned(cursor) < hits.size(); }
    const Path &path() const { return files[hits[cursor]].file; }
    void refresh() {
        hits.clear();
        const auto key = folded(query);
        for (int i = 0; i < int(files.size()); ++i)
            if (key.empty() || folded(files[i].name).find(key) != std::wstring::npos)
                hits.push_back(i);
        if (reverse)
            std::reverse(hits.begin(), hits.end());
        first = cursor = 0;
    }
    void move(int delta) {
        cursor = std::clamp(cursor + delta, 0, std::max(0, int(hits.size()) - 1));
    }
    void sort() {
        std::reverse(hits.begin(), hits.end());
        if (valid())
            cursor = int(hits.size()) - cursor - 1;
        reverse = !reverse;
    }
    void change(std::vector<Entry> items, std::wstring label, bool partial = false) {
        files = std::move(items);
        collection = std::move(label);
        limited = partial;
        reverse = details = false;
        cached = -1;
        query.clear();
        refresh();
    }
    void samples() {
        std::vector<Entry> set;
        auto dir = samplesDir();
#ifdef _WIN32
        set.push_back({{}, L"Signal.ans"});
#else
        set.push_back({dir / "Signal.ans", L"Signal.ans"});
#endif
        if (!dir.empty())
            for (const auto *name : {L"Meridian.ans", L"Orchard.ans", L"Tidal.ans"}) {
                auto file = dir / name;
                gallery::Art sample;
                if (gallery::readArt(file, sample) && sample.author == "Relay" && sample.group == "Nightline")
                    set.push_back({file, name});
            }
        change(std::move(set), L"Relay originals");
    }
    bool loadFolder(const Path &folder) {
        std::vector<Entry> set;
        bool partial = false;
        if (!list(folder, set, partial) || set.empty())
            return false;
        std::sort(set.begin(), set.end(), [](const auto &a, const auto &b) {
            auto x = folded(a.name), y = folded(b.name);
            return x == y ? a.name < b.name : x < y;
        });
        auto name = folder.filename().wstring();
        change(std::move(set), name.empty() ? L"Local art" : std::move(name), partial);
        return true;
    }
    void decodeArt(gallery::Art art) {
        gallery::Player player(std::move(art));
        player.seek(player.length());
        player.snapshot(page, player.history());
        info = player.info();
        std::string{}.swap(info.stream);
        std::map<uint32_t, int> used;
        for (auto &cell : page.cells) {
            if (cell.ch != U' ' && cell.fg)
                ++used[cell.fg];
            if (cell.ch != U'█' && cell.bg)
                ++used[cell.bg];
        }
        std::vector<std::pair<int, uint32_t>> colors;
        for (auto [rgb, n] : used)
            colors.emplace_back(n, rgb);
        std::sort(colors.rbegin(), colors.rend());
        swatches.clear();
        for (auto [n, rgb] : colors)
            if (swatches.size() < 8)
                swatches.push_back(rgb & 0xffffff);
        preview.reset();
    }
    bool openFile(const Path &file) {
        gallery::Art art;
        if (!supported(file, true) || !gallery::readArt(file, art))
            return false;
        change({{file, file.filename().wstring()}}, L"Local file");
        decodeArt(std::move(art));
        cached = 0;
        return true;
    }
    bool load() {
        if (files.empty())
            samples();
        int now = valid() ? hits[cursor] : -1;
        if (now != cached) {
            cached = now;
            page = {};
            preview.reset();
            info = {};
            swatches.clear();
            gallery::Art art;
            if (valid() && gallery::readArt(path(), art))
                decodeArt(std::move(art));
        }
        return valid() && !page.cells.empty();
    }
    // Preserve one immutable preview per tab. A resize only changes the
    // placement, without rereading the file or replaying terminal bytes.
    void raster(int x, int y, int cols, int rows) {
        if (cols < 1 || rows < 1 || page.cells.empty())
            return;
        int width = std::clamp(rows * page.cols / page.rows, 1, cols);
        int height = std::clamp((cols * page.rows + page.cols / 2) / page.cols, 1, rows);
        x += (cols - width) / 2;
        y += (rows - height) / 2;
        if (preview && preview->x == x && preview->y == y && preview->cols == width &&
            preview->rows == height)
            return;
        auto picture = std::make_shared<Image>();
        picture->id = 0x41525431;
        picture->x = x;
        picture->y = y;
        picture->cols = width;
        picture->rows = height;
        picture->w = page.cols * 8;
        picture->h = page.rows * 16;
        picture->pixels.resize(size_t(picture->w) * picture->h);
        for (int cy = 0; cy < page.rows; ++cy)
            for (int cx = 0; cx < page.cols; ++cx) {
                const auto &cell = page.cells[cy * page.cols + cx];
                const auto glyph = retro::lookup(1, cell.ch);
                for (int i = 0; i < 16; ++i)
                    for (int j = 0; j < 8; ++j)
                        picture->pixels[(cy * 16 + i) * picture->w + cx * 8 + j] =
                            0xff000000u | (glyph.row && glyph.sample(j, i, 8, 16) ? cell.fg : cell.bg);
            }
        preview = std::move(picture);
    }
    void attach(Frame &frame) const {
        if (preview && preview->x + preview->cols <= frame.cols &&
            preview->y + preview->rows <= frame.rows)
            frame.images.push_back(preview);
    }
    template <typename Quote>
    void model(std::string &json, int width, int rows, int &height, Quote quote) {
        auto num = [&](const char *name, int n) { json += ",\"" + std::string(name) + "\":" + std::to_string(n); };
        auto field = [&](const char *name, const auto &v) { json += ",\"" + std::string(name) + "\":" + quote(v); };
        bool ready = load();
        bool wide = width >= 70 && rows >= 17;
        int inset = width < 67 ? 1 : 2;
        int W = width - 2 * inset;
        int left = wide ? std::clamp(W * 28 / 100, 23, 35) : W;
        int listY = rows >= 14 ? 6 : 5;
        int count = wide ? std::max(3, rows - 17) : std::clamp((rows - 11) / 3, 1, 8);
        count = std::min(maxRows, count);
        height = visible = count;
        first = std::clamp(cursor - count / 2, 0, std::max(0, int(hits.size()) - count));
        int x = wide ? inset + left + 2 : inset;
        int y = wide ? 6 : listY + count + 2;
        int cols = width - inset - x;
        int h = rows - 4 - y;
        if (details || !ready || width < 34 || rows < 10 || h < 2)
            preview.reset();
        else
            raster(x, y, cols, h);
        num("artWide", wide);
        num("artLeft", left);
        num("artListY", listY);
        num("artCount", count);
        num("artX", x);
        num("artY", y);
        num("artW", cols);
        num("artH", std::max(0, h));
        num("artFirst", first);
        num("artIndex", cursor);
        num("artTotal", int(hits.size()));
        num("artSize", int(files.size()));
        num("artReady", ready);
        num("artDetails", details);
        num("artReverse", reverse);
        field("artSource", collection + (limited ? L"  +" : L""));
        if (valid())
            field("artName", files[hits[cursor]].name);
        if (ready) {
            field("artTitle", info.title.empty() ? files[hits[cursor]].name : decode(info.title));
            field("artAuthor", info.author.empty() ? L"Unknown" : decode(info.author));
            field("artGroup", decode(info.group));
            field("artDate", decode(info.date));
            field("artFont", decode(info.font));
            field("artKind", info.type == 2 ? L"ANSiMation" : info.type == 0 ? L"ASCII" : L"ANSI");
            field("artGrid", std::to_wstring(info.cols) + L" x " +
                              std::to_wstring(info.lines ? info.lines : page.rows));
            num("artSauce", info.sauce);
            num("artIce", info.ice);
            auto comments = decode(info.comments.substr(0, 640));
            json += ",\"artNotes\":[";
            size_t pos = 0;
            for (int n = 0; n < 10 && pos < comments.size(); ++n) {
                auto next = comments.find(L"\r\n", pos);
                if (n)
                    json += ",";
                json += quote(comments.substr(pos, next - pos));
                if (next == std::wstring::npos)
                    break;
                pos = next + 2;
            }
            json += "]";
        }
        json += ",\"artPalette\":[";
        for (int i = 0; i < int(swatches.size()); ++i) {
            if (i)
                json += ",";
            json += std::to_string(swatches[i]);
        }
        json += "],\"artFiles\":[";
        for (int i = first; i < std::min(first + count, int(hits.size())); ++i) {
            if (i > first)
                json += ",";
            json += quote(files[hits[i]].name);
        }
        json += "]";
    }
};
} // namespace relay::art
