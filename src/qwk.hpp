#pragma once

// QWK input. Two bounded members are consumed in memory. No entry
// name, door command, screen control, index or attachment is ever executed.
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <zlib.h>
#ifdef _WIN32
#include <windows.h>
#endif

namespace relay::qwk {
struct Message {
    int number = 0, replyTo = 0, conference = 0;
    std::wstring from, to, subject, date, time, body;
    bool isPrivate = false, replyable = false;
};

namespace detail {
using View = std::string_view;
using Text = std::wstring_view;
constexpr size_t maxFile = 32u << 20, maxControl = 1u << 20, maxMessages = 24u << 20, maxBody = 1u << 20;
constexpr size_t maxCount = 50000;

inline wchar_t fold(wchar_t c) {
    if (c >= L'A' && c <= L'Z')
        return c + 32;
    if (c < 128)
        return c;
    // CP437 pairs, independent of the user's Windows locale.
    constexpr Text upper = L"ÇÜÉÄÅÆÖÑΣΦ";
    auto i = upper.find(c);
    return i == Text::npos ? c : L"çüéäåæöñσφ"[i];
}

// KMP avoids repeatedly rescanning a large body for long runs of equal glyphs.
struct Matcher {
    std::wstring query;
    std::vector<size_t> fallback;
    explicit Matcher(Text s) : query(s), fallback(s.size()) {
        for (auto &c : query)
            c = fold(c);
        size_t k = 0;
        for (size_t i = 1; i < query.size(); ++i) {
            while (k && query[k] != query[i])
                k = fallback[k - 1];
            if (query[k] == query[i])
                ++k;
            fallback[i] = k;
        }
    }
    bool contains(Text s) const {
        if (query.empty())
            return true;
        if (s.size() < query.size())
            return false;
        size_t k = 0;
        for (auto c : s) {
            c = fold(c);
            while (k && query[k] != c)
                k = fallback[k - 1];
            if (query[k] == c && ++k == query.size())
                return true;
        }
        return false;
    }
};
} // namespace detail

struct Packet {
    std::wstring board, user, id;
    // Copies of a packet share the same reply scope. Reopening the file or
    // loading a different packet always produces a distinct scope.
    struct Scope {
        std::wstring id, user;
    };
    std::shared_ptr<const Scope> scope;
    std::map<int, std::wstring> conferences;
    std::vector<Message> messages;
    int skipped = 0, netmail = 0;
    std::wstring area(int id) const {
        auto i = conferences.find(id);
        return i != conferences.end() ? i->second : L"Area " + std::to_wstring(id);
    }
    std::vector<int> search(std::wstring_view query = {}, int conference = -1) const {
        std::vector<int> out;
        if (query.size() > detail::maxBody)
            return out;
        detail::Matcher match(query);
        for (size_t i = 0; i < messages.size(); ++i) {
            auto &m = messages[i];
            if (conference >= 0 && m.conference != conference)
                continue;
            if (match.contains(m.subject) || match.contains(m.from) || match.contains(m.to) ||
                match.contains(m.body))
                out.push_back(int(i));
        }
        return out;
    }
    int parent(int index) const { return size_t(index) < parents.size() ? parents[index] : -1; }
    int nextInThread(int index) const { return size_t(index) < next.size() ? next[index] : -1; }

    void indexThreads() {
        const int n = int(messages.size());
        parents.assign(n, -1);
        next.assign(n, -1);
        std::map<std::pair<int, int>, int> ids;
        for (int i = 0; i < n; ++i) {
            auto &m = messages[i];
            if (!m.number)
                continue;
            auto [at, fresh] = ids.emplace(std::pair{m.conference, m.number}, i);
            if (!fresh)
                at->second = -1; // ambiguous message numbers cannot be linked safely
        }
        for (int i = 0; i < n; ++i) {
            auto &m = messages[i];
            auto target = ids.find({m.conference, m.replyTo});
            if (target != ids.end() && target->second != i)
                parents[i] = target->second;
        }
        // A malformed cycle cannot recurse into the stack or trap Parent.
        std::vector<int> root(n, -1), path, last(n, -1), first(n, -1);
        for (int i = 0; i < n; ++i) {
            int v = i;
            path.clear();
            while (root[v] == -1 && parents[v] >= 0) {
                root[v] = -2;
                path.push_back(v);
                v = parents[v];
            }
            if (root[v] == -2)
                parents[v] = -1;
            if (root[v] < 0)
                root[v] = v;
            int r = root[v];
            for (int x : path)
                root[x] = r;
            if (first[r] < 0)
                first[r] = i;
            else {
                next[last[r]] = i;
                next[i] = first[r];
            }
            last[r] = i;
        }
    }

  private:
    std::vector<int> parents, next;
};

namespace detail {
struct Invalid {
    const wchar_t *reason;
};
inline void require(bool ok, const wchar_t *why = L"Damaged or unsupported QWK ZIP directory.") {
    if (!ok)
        throw Invalid{why};
}
inline uint32_t u16(View b, size_t at) {
    require(at <= b.size() && b.size() - at >= 2);
    return uint8_t(b[at]) | (uint32_t(uint8_t(b[at + 1])) << 8);
}
inline uint32_t u32(View b, size_t at) {
    return u16(b, at) | (u16(b, at + 2) << 16);
}
inline bool nameIs(View name, View expected) {
    if (name.size() != expected.size())
        return false;
    for (size_t i = 0; i < name.size(); ++i)
        if (fold(uint8_t(name[i])) != expected[i])
            return false;
    return true;
}
struct Member {
    size_t begin, end;
    View compressed;
    uint32_t method, size, crc;
    std::string unpack() const {
        std::string bytes(size, 0);
        if (method == 0) {
            require(size == compressed.size());
            bytes.assign(compressed);
        } else {
            z_stream z{};
            require(inflateInit2(&z, -MAX_WBITS) == Z_OK, L"Unable to initialize QWK decompression.");
            struct Release {
                z_stream *stream;
                ~Release() { inflateEnd(stream); }
            } release{&z};
            z.avail_in = uInt(compressed.size());
            z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(compressed.data()));
            z.avail_out = size;
            z.next_out = reinterpret_cast<Bytef *>(bytes.data());
            require(inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == size &&
                        z.total_in == compressed.size(),
                    L"Damaged or oversized compressed QWK data.");
        }
        require(crc32(0, reinterpret_cast<const Bytef *>(bytes.data()), uInt(bytes.size())) == crc,
                L"QWK data failed its ZIP checksum.");
        return bytes;
    }
};

// Use only the central directory to locate members. Local header filenames
// must agree and neither payload may reach the other header or directory.
inline std::pair<Member, Member> readDirectory(View file) {
    require(file.size() >= 22 && file.size() <= maxFile, L"Choose a ZIP-format QWK packet up to 32 MiB.");
    size_t end = file.size() - 22, floor = end > 65535 ? end - 65535 : 0;
    for (;;) {
        if (u32(file, end) == 0x06054b50 && u16(file, end + 20) == file.size() - end - 22)
            break;
        require(end != floor, L"Expected a ZIP-format QWK packet.");
        --end;
    }
    size_t offset = u32(file, end + 16), n = u16(file, end + 10);
    require(u32(file, end + 4) == 0 && u16(file, end + 8) == n && n <= 8192 && offset <= end &&
            u32(file, end + 12) == end - offset);
    View central = file.substr(offset, end - offset), local = file.substr(0, offset);
    std::optional<Member> control, messages;
    for (size_t i = 0; i < n; ++i) {
        auto h = central;
        require(h.size() >= 46 && u32(h, 0) == 0x02014b50 && u16(h, 34) == 0);
        size_t nameLength = u16(h, 28), size = 46 + nameLength + u16(h, 30) + u16(h, 32);
        require(size <= central.size());
        central.remove_prefix(size);
        auto name = h.substr(46, nameLength);
        bool meta = nameIs(name, "control.dat");
        if (!meta && !nameIs(name, "messages.dat"))
            continue;
        auto &target = meta ? control : messages;
        require(!target, L"More than one copy of a required QWK member.");
        unsigned flags = u16(h, 8), method = u16(h, 10), crc = u32(h, 16), packed = u32(h, 20),
                 raw = u32(h, 24);
        require(!(flags & ~0x080eu) && (method == 0 || method == 8),
                L"Encrypted or unsupported ZIP member. Use stored or DEFLATE compression.");
        require(raw > 0 && raw <= (meta ? maxControl : maxMessages), L"Empty or oversized QWK data file.");
        size_t begin = u32(h, 42);
        require(begin < local.size());
        auto entry = local.substr(begin);
        require(entry.size() >= 30 && u32(entry, 0) == 0x04034b50 && u16(entry, 6) == flags &&
                u16(entry, 8) == method);
        size_t start = 30 + nameLength + u16(entry, 28);
        require(u16(entry, 26) == nameLength && start <= entry.size() && packed <= entry.size() - start &&
                entry.substr(30, nameLength) == name);
        size_t limit = start + packed;
        auto matches = [&](View header) {
            return u32(header, 0) == crc && u32(header, 4) == packed && u32(header, 8) == raw;
        };
        if (flags & 8) {
            View descriptor = entry.substr(limit);
            require(descriptor.size() >= 12);
            if (!matches(descriptor)) {
                require(descriptor.size() >= 16 && u32(descriptor, 0) == 0x08074b50 &&
                        matches(descriptor.substr(4)));
                limit += 4;
            }
            limit += 12;
        } else
            require(matches(entry.substr(14)));
        target = Member{begin, begin + limit, entry.substr(start, packed), method, raw, crc};
    }
    require(central.empty());
    require(control && messages, L"CONTROL.DAT and MESSAGES.DAT must be in the root of the QWK packet.");
    require(control->end <= messages->begin || messages->end <= control->begin);
    return {*control, *messages};
}
constexpr wchar_t high[] = L"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»"
                           L"░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
                           L"αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";
static_assert(std::size(high) == 129);
inline View trim(View s, bool both = true) {
    auto blank = [](char c) { return !c || c == ' ' || c == '\t'; };
    if (both)
        while (!s.empty() && blank(s.front()))
            s.remove_prefix(1);
    while (!s.empty() && blank(s.back()))
        s.remove_suffix(1);
    return s;
}
inline std::wstring plain(View bytes, bool body = false) {
    bytes = trim(bytes, !body);
    std::wstring out;
    out.reserve(bytes.size());
    enum Mode { normal, escape, csi, stringData, stringEscape };
    Mode mode = normal;
    for (size_t i = 0; i < bytes.size(); ++i) {
        unsigned c = uint8_t(bytes[i]);
        if (body && (c == 227 || c == '\n' || c == '\r')) {
            if (c == '\r' && i + 1 < bytes.size() && bytes[i + 1] == '\n')
                ++i;
            mode = normal;
            out += L'\n';
            continue;
        }
        if (mode == stringData || mode == stringEscape) {
            if ((mode == stringEscape && c == '\\') || c == 7)
                mode = normal;
            else
                mode = c == 27 ? stringEscape : stringData;
            continue;
        }
        if (c == 27) {
            mode = escape;
            continue;
        }
        if (mode == escape) {
            if (c == '[')
                mode = csi;
            else if (c == ']' || c == 'P' || c == '_' || c == '^' || c == 'X')
                mode = stringData;
            else if (c < 32 || c >= 48)
                mode = normal;
            continue;
        }
        if (mode == csi) {
            if (c >= 64)
                mode = normal;
            continue;
        }
        if (c == 1 && i + 1 < bytes.size() && uint8_t(bytes[i + 1]) >= 32 && uint8_t(bytes[i + 1]) < 127) {
            ++i;
            continue;
        }
        if (c == '\t')
            out += L' ';
        else if (c >= 32 && c != 127)
            out += c < 128 ? wchar_t(c) : high[c - 128];
    }
    while (!out.empty() && out.back() == L'\n')
        out.pop_back();
    return out;
}
inline int integer(View raw, int fallback = -1) {
    raw = trim(raw);
    if (raw.empty() || raw.front() < '0' || raw.front() > '9')
        return fallback;
    int n{};
    auto result = std::from_chars(raw.data(), raw.data() + raw.size(), n);
    return result.ec == std::errc{} && result.ptr == raw.data() + raw.size() ? n : fallback;
}
inline bool printableName(View field) {
    field = trim(field);
    return !field.empty() && field.size() <= 25 &&
           std::all_of(field.begin(), field.end(), [](uint8_t c) { return c >= 32 && c != 127; });
}
inline bool deviceName(Text s) {
    std::wstring name(s);
    for (auto &c : name)
        c = fold(c);
    return name == L"con" || name == L"prn" || name == L"aux" || name == L"nul" ||
           name == L"clock$" || name == L"conin$" || name == L"conout$" ||
           (name.size() == 4 && (name.starts_with(L"com") || name.starts_with(L"lpt")) &&
            Text(L"0123456789¹²³").find(name[3]) != Text::npos);
}
inline bool validBoardId(Text id) {
    return !id.empty() && id.size() <= 8 && !deviceName(id) &&
           std::all_of(id.begin(), id.end(), [](wchar_t c) {
               return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                      c == '-' || c == '_';
           });
}
inline void readControl(View control, Packet &p) {
    auto line = [&]() {
        require(!control.empty(), L"Incomplete QWK conference list.");
        auto v = control.substr(0, control.find_first_of("\r\n"));
        require(v.size() <= 4096, L"Oversized QWK conference field.");
        control.remove_prefix(v.size());
        if (control.starts_with("\r\n"))
            control.remove_prefix(2);
        else if (!control.empty())
            control.remove_prefix(1);
        return v;
    };
    p.board = plain(line());
    if (p.board.empty())
        p.board = L"QWK";
    for (int n = 0; n < 3; ++n)
        line();
    auto registration = line(); // CONTROL.DAT line 5, registration number and BBSID.
    line();
    auto account = line();
    p.user = plain(account);
    if (auto comma = registration.find(','); comma != View::npos && printableName(account)) {
        auto id = trim(registration.substr(comma + 1));
        std::wstring candidate(id.begin(), id.end());
        if (validBoardId(candidate)) {
            p.id = std::move(candidate);
            p.scope = std::make_shared<const Packet::Scope>(Packet::Scope{p.id, p.user});
        }
    }
    line();
    p.netmail = integer(line(), 0);
    line();
    int highest = integer(line());
    require(highest >= 0 && highest < 65536, L"Invalid QWK conference count.");
    for (int n = 0; n <= highest; ++n) {
        int id = integer(line());
        require(id >= 0 && id < 65536, L"Invalid QWK conference number.");
        auto name = plain(line());
        if (!name.empty())
            p.conferences[id] = std::move(name);
    }
}
inline void readMessages(View file, Packet &p) {
    require(file.size() >= 128 && file.size() % 128 == 0, L"QWK records must be complete 128-byte blocks.");
    file.remove_prefix(128);
    size_t count = 0;
    while (!file.empty()) {
        require(++count <= maxCount, L"Packet contains more than 50,000 messages.");
        auto header = file.substr(0, 128);
        int blocks = integer(header.substr(116, 6));
        require(blocks > 0 && size_t(blocks) <= file.size() / 128,
                L"Invalid or truncated QWK message length.");
        auto body = file.substr(128, size_t(blocks - 1) * 128);
        file.remove_prefix(size_t(blocks) * 128);
        // Byte 123 is the active flag. Do not expose protected or removed mail.
        if (uint8_t(header[122]) == 226 || View("%^!#$").find(header[0]) != View::npos ||
            !trim(header.substr(96, 12)).empty()) {
            ++p.skipped;
            continue;
        }
        require(body.size() <= maxBody, L"Individual QWK messages must be 1 MiB or smaller.");
        Message m;
        m.isPrivate = View("*+~`").find(header[0]) != View::npos;
        m.number = integer(header.substr(1, 7), 0);
        m.replyTo = integer(header.substr(108, 8), 0);
        m.conference = int(u16(header, 123));
        // Some older doors space-pad their one-byte conference numbers.
        if (header[124] == ' ' && !p.conferences.contains(m.conference) &&
            p.conferences.contains(m.conference & 255))
            m.conference &= 255;
        if (!p.conferences.contains(m.conference))
            p.conferences.emplace(m.conference, p.area(m.conference));
        m.date = plain(header.substr(8, 8));
        m.time = plain(header.substr(16, 5));
        m.to = plain(header.substr(21, 25));
        m.from = plain(header.substr(46, 25));
        m.replyable = View(" -*+~`").find(header[0]) != View::npos && printableName(header.substr(46, 25));
        m.subject = plain(header.substr(71, 25));
        m.body = plain(body, true);
        p.messages.push_back(std::move(m));
    }
    p.indexThreads();
}
} // namespace detail

inline bool parse(std::string_view bytes, Packet &packet, std::wstring &error) {
    try {
        Packet parsed;
        auto [control, messages] = detail::readDirectory(bytes);
        detail::readControl(control.unpack(), parsed);
        detail::readMessages(messages.unpack(), parsed);
        packet = std::move(parsed);
        error.clear();
        return true;
    } catch (const detail::Invalid &problem) {
        error = problem.reason;
    } catch (...) {
        error = L"Unable to load this QWK packet.";
    }
    return false;
}

inline bool open(const std::filesystem::path &path, Packet &packet, std::wstring &error) {
    try {
        error = L"Choose a local ZIP-format .qwk packet up to 32 MiB.";
#ifdef _WIN32
        const auto &s = path.native();
        if (s.size() < 4 || s.size() > 1024 || s.find(L'\0') != s.npos || s[1] != L':' || s[2] != L'\\' ||
            !((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'a' && s[0] <= L'z')) ||
            s.find_first_of(L"/:*?<>\"|", 2) != s.npos)
            return false;
        auto ext = path.extension().native();
        if (_wcsicmp(ext.c_str(), L".qwk") && _wcsicmp(ext.c_str(), L".zip"))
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
            HANDLE h = CreateFileW(
                literal.c_str(), file ? GENERIC_READ : FILE_READ_ATTRIBUTES,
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
            if (info.nNumberOfLinks != 1 || info.nFileSizeHigh || info.nFileSizeLow > detail::maxFile ||
                !info.nFileSizeLow)
                return false;
            std::string bytes(info.nFileSizeLow, 0);
            DWORD read = 0;
            return ReadFile(h, bytes.data(), info.nFileSizeLow, &read, nullptr) &&
                   read == info.nFileSizeLow && parse(bytes, packet, error);
        }
        return false;
#else

        std::error_code ec;
        if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)))
            return false;
        auto size = std::filesystem::file_size(path, ec);
        if (ec || !size || size > detail::maxFile)
            return false;
        std::string bytes(size, 0);
        return std::ifstream(path, std::ios::binary).read(bytes.data(), std::streamsize(size)) &&
               parse(bytes, packet, error);
#endif
    } catch (...) {
        error = L"Could not read this local QWK packet.";
        return false;
    }
}
} // namespace relay::qwk
