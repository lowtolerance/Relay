#pragma once
// QWK 1.6 reply packets. Only explicit local archive creation lives here.
// Upload, shell execution, door commands and remote posting are not part of the writer.
#include "qwk.hpp"
#include <ctime>
#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace relay::qwk {
struct ReplyDraft {
    std::wstring from, to, subject, body;
    int conference = 0, replyTo = 0;
    bool isPrivate = false;

  private:
    friend class ReplyQueue;
    std::shared_ptr<const Packet::Scope> scope;
    size_t original = 0;
};

namespace rep {
using detail::require;
using detail::Text;
using detail::View;

// PC mailbox names are upper-case. Use the reversible CP437 pairs, independent
// of the OS locale. For example, retain a lower-case à since À is absent.
inline std::wstring mailbox(Text name) {
    std::wstring result(name);
    constexpr Text lower = L"çüéäåæöñσφ";
    for (auto &c : result) {
        if (c >= L'a' && c <= L'z')
            c -= 32;
        else if (auto i = lower.find(c); i != Text::npos)
            c = L"ÇÜÉÄÅÆÖÑΣΦ"[i];
    }
    return result;
}

inline bool controlAddress(Text name) {
    // Common reserved names. The local file is still subject to review by
    // the user, since any particular board can configure its own addresses.
    constexpr Text names[] = {L"QMAIL",   L"MARKMAIL", L"KMAIL",    L"QSO",      L"TRIMAIL",
                              L"BGQWK",   L"ULTRABBS", L"ROSEMAIL", L"MAINMAIL", L"CAM-MAIL",
                              L"NETMAIL", L"SBBS",     L"QWK"};
    return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

inline std::string encode(Text text, bool body = false) {
    std::string result;
    result.reserve(text.size() + 1);
    bool meaningful = false;
    for (size_t i = 0; i < text.size(); ++i) {
        auto c = text[i];
        if (body && (c == L'\n' || c == L'\r')) {
            if (c == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n')
                ++i;
            result += char(227);
            continue;
        }
        if (c != L' ' && c != L'\u00a0')
            meaningful = true;
        if (c >= 32 && c <= 126)
            result += char(c);
        else {
            auto offset = Text(detail::high).find(c);
            require(offset != Text::npos, L"Use printable CP437 characters and plain line breaks.");
            require(!body || offset + 128 != 227,
                    L"QWK uses the π byte for new lines. Spell it as pi in a reply.");
            result += char(offset + 128);
        }
    }
    require(meaningful, body ? L"Enter some reply text." : L"Enter a nonempty subject and mailbox names.");
    if (body && uint8_t(result.back()) != 227)
        result += char(227);
    return result;
}

inline std::string word(unsigned n) {
    return {char(n), char(n >> 8)};
}
inline std::string dword(uint32_t n) {
    return word(n) + word(n >> 16);
}
inline std::string field(std::string bytes, size_t width) {
    require(bytes.size() <= width, L"A reply header field is too long.");
    bytes.resize(width, ' ');
    return bytes;
}

inline std::tm localClock() {
    std::time_t now = std::time(nullptr);
    std::tm when{};
#ifdef _WIN32
    require(localtime_s(&when, &now) == 0, L"Could not read local time.");
#else
    require(localtime_r(&now, &when) != nullptr, L"Could not read local time.");
#endif
    require(when.tm_year >= 80 && when.tm_year <= 207, L"Check the computer date before exporting.");
    return when;
}

// A ZIP with one stored, unencrypted, root-level BBSID.MSG member. The queue
// bounds keep both sizes below 1 MiB. Use a local CRC and no data descriptor.
inline std::string archive(const std::string &id, const std::string &data, const std::tm &when) {
    const auto name = id + ".MSG";
    auto stamp = word((when.tm_hour << 11) | (when.tm_min << 5) | (when.tm_sec / 2)) +
                 word(((when.tm_year - 80) << 9) | ((when.tm_mon + 1) << 5) | when.tm_mday);
    auto crc = crc32(0, reinterpret_cast<const Bytef *>(data.data()), uInt(data.size()));
    auto common = word(10) + word(0) + word(0) + stamp + dword(uint32_t(crc)) + dword(uint32_t(data.size())) +
                  dword(uint32_t(data.size())) + word(unsigned(name.size())) + word(0);
    auto local = dword(0x04034b50) + common + name + data;
    auto central = dword(0x02014b50) + word(20) + common + std::string(14, 0) + name;
    return local + central + dword(0x06054b50) + dword(0) + word(1) + word(1) +
           dword(uint32_t(central.size())) + dword(uint32_t(local.size())) + word(0);
}

inline bool writeNew(const std::filesystem::path &path, View bytes) {
    if (!path.is_absolute() || path.stem().empty())
        return false;
    const auto &s = path.native();
#ifdef _WIN32
    if (s.size() < 4 || s.size() > 1024 || s.find(L'\0') != s.npos || s[1] != L':' || s[2] != L'\\' ||
        !((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'a' && s[0] <= L'z')) ||
        s.find_first_of(L"/:*?<>\"|", 2) != s.npos || _wcsicmp(path.extension().c_str(), L".rep"))
        return false;
    auto name = path.filename().native();
    if (detail::deviceName(name.substr(0, name.find(L'.'))))
        return false;
    wchar_t device[1024]{};
    if (!QueryDosDeviceW(path.root_name().c_str(), device, 1024) ||
        !Text(device).starts_with(L"\\Device\\HarddiskVolume"))
        return false;
    auto root = path.root_path();
    UINT drive = GetDriveTypeW(root.c_str());
    if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE)
        return false;
    // Keep the parent chain open without delete sharing for the lifetime of
    // the export. Reject junctions and placeholders before opening children.
    struct Pins {
        HANDLE dirs[64]{};
        int count = 0;
        ~Pins() {
            while (count)
                CloseHandle(dirs[--count]);
        }
    } pins;
    for (const auto &part : path.parent_path().relative_path()) {
        const auto &item = part.native();
        if (item.empty() || item.back() == L'.' || item.back() == L' ' || pins.count == 64)
            return false;
        root /= part;
        auto literal = L"\\\\?\\" + root.native();
        auto h =
            CreateFileW(literal.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        pins.dirs[pins.count++] = h;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(h, &info) || !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_OFFLINE |
                                      FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)))
            return false;
    }
    auto literal = L"\\\\?\\" + s;
    HANDLE file = CreateFileW(literal.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD done = 0;
    bool ok = WriteFile(file, bytes.data(), DWORD(bytes.size()), &done, nullptr) && done == bytes.size() &&
              FlushFileBuffers(file);
    if (!ok) {
        FILE_DISPOSITION_INFO discard{TRUE};
        SetFileInformationByHandle(file, FileDispositionInfo, &discard, sizeof(discard));
    }
    return CloseHandle(file) && ok;
#else
    if (s.find('\0') != s.npos || !detail::nameIs(path.extension().native(), ".rep"))
        return false;
    const auto name = path.filename();
    struct Dir {
        int fd = ::open("/", O_RDONLY | O_CLOEXEC | O_DIRECTORY);
        ~Dir() {
            if (fd >= 0)
                ::close(fd);
        }
    } parent;
    if (parent.fd < 0)
        return false;
    for (const auto &part : path.parent_path().relative_path()) {
        if (part == "." || part == "..")
            return false;
        int next = ::openat(parent.fd, part.c_str(), O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
        if (next < 0)
            return false;
        ::close(parent.fd);
        parent.fd = next;
    }
    int file = ::openat(parent.fd, name.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (file < 0)
        return false;
    while (!bytes.empty()) {
        ssize_t n = ::write(file, bytes.data(), bytes.size());
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            break;
        bytes.remove_prefix(size_t(n));
    }
    bool ok = bytes.empty() && ::fsync(file) == 0;
    return ::close(file) == 0 && ok;
#endif
}
} // namespace rep

class ReplyQueue {
    std::vector<ReplyDraft> pending;

    template <typename Action> static bool checked(std::wstring &error, Action action) {
        try {
            action();
            error.clear();
            return true;
        } catch (const detail::Invalid &problem) {
            error = problem.reason;
        } catch (...) {
            error = L"Could not prepare this reply.";
        }
        return false;
    }

    void checkPacket(const Packet &packet) const {
        detail::require(packet.scope && packet.scope->id == packet.id && packet.scope->user == packet.user &&
                            detail::validBoardId(packet.id) && !packet.user.empty() &&
                            packet.user.size() <= 25,
                        L"This packet has no usable board ID or reply account. Reading is still available.");
        detail::require(pending.empty() || pending.front().scope == packet.scope,
                        L"Export or discard the other packet's replies first.");
    }

    static void checkAddress(const Packet &packet, const ReplyDraft &d) {
        detail::require(d.scope && d.scope == packet.scope && d.original < packet.messages.size(),
                        L"Reopen the original message to start a new reply.");
        const auto &m = packet.messages[d.original];
        detail::require(m.replyable && m.number > 0 && m.number <= 9999999 && m.conference >= 0 &&
                            m.conference <= 65535 && d.conference == m.conference && d.replyTo == m.number &&
                            d.isPrivate == m.isPrivate && d.to == rep::mailbox(m.from) &&
                            d.from == rep::mailbox(packet.user) && !d.to.empty() && d.to.size() <= 25,
                        L"Reply address, message number or privacy setting is invalid.");
        detail::require(!rep::controlAddress(d.to) && (!packet.netmail || packet.netmail != d.conference),
                        L"This address needs a door command or NetMail routing. Reply on the board instead.");
        rep::encode(d.to);
        rep::encode(d.from);
    }

    static std::string message(const Packet &packet, const ReplyDraft &d, unsigned index,
                               const std::tm &when) {
        using rep::field;
        checkAddress(packet, d);
        detail::require(d.subject.size() <= 25, L"Keep the subject to 25 characters.");
        detail::require(d.body.size() <= maxBody, L"Keep the reply to 8,192 characters.");
        auto text = rep::encode(d.body, true);
        text.resize(((text.size() + 127) / 128) * 128, ' ');
        char stamp[20]{};
        detail::require(std::strftime(stamp, sizeof(stamp), "%m-%d-%y%H:%M", &when) == 13,
                        L"Could not format the reply timestamp.");
        // QWK reply headers put the conference in BOTH the ASCII message
        // number slot and the binary conference slot. The reference remains
        // the number of the parent post on that board.
        auto header = std::string(1, d.isPrivate ? '*' : ' ') + field(std::to_string(d.conference), 7) +
                      stamp + field(rep::encode(d.to), 25) + field(rep::encode(d.from), 25) +
                      field(rep::encode(d.subject), 25) + std::string(12, ' ') +
                      field(std::to_string(d.replyTo), 8) + field(std::to_string(1 + text.size() / 128), 6) +
                      char(225) + rep::word(d.conference) + rep::word(index) + ' ';
        detail::require(header.size() == 128, L"Invalid reply record.");
        return header + text;
    }

  public:
    static constexpr size_t limit = 64, maxBody = 8192;
    bool empty() const { return pending.empty(); }
    size_t size() const { return pending.size(); }
    const ReplyDraft &at(size_t i) const { return pending.at(i); }
    void clear() { pending.clear(); }
    void erase(size_t i) {
        if (i < pending.size())
            pending.erase(pending.begin() + i);
    }
    bool begin(const Packet &packet, const Message &m, ReplyDraft &draft, std::wstring &error) const {
        return checked(error, [&] {
            checkPacket(packet);
            detail::require(size() < limit, L"Export the 64 queued replies before adding another.");
            ReplyDraft result;
            result.scope = packet.scope;
            result.original = packet.messages.size();
            for (size_t i = 0; i < packet.messages.size(); ++i) {
                const auto &item = packet.messages[i];
                if (item.number == m.number && item.conference == m.conference) {
                    detail::require(result.original == packet.messages.size(),
                                    L"Two messages have this number in the same conference.");
                    result.original = i;
                }
            }
            result.from = rep::mailbox(packet.user);
            result.to = rep::mailbox(m.from);
            result.conference = m.conference;
            result.replyTo = m.number;
            result.isPrivate = m.isPrivate;
            checkAddress(packet, result);
            result.subject = m.subject;
            if (result.subject.empty())
                result.subject = L"Reply";
            else if (result.subject.size() <= 21 && !rep::mailbox(result.subject).starts_with(L"RE:"))
                result.subject = L"Re: " + result.subject;
            draft = std::move(result);
        });
    }
    bool queue(const Packet &packet, const ReplyDraft &draft, std::wstring &error) {
        return checked(error, [&] {
            checkPacket(packet);
            detail::require(size() < limit, L"Export the 64 queued replies before adding another.");
            message(packet, draft, unsigned(size() + 1), rep::localClock());
            pending.push_back(draft);
        });
    }
    bool replace(size_t index, const Packet &packet, const ReplyDraft &draft, std::wstring &error) {
        return checked(error, [&] {
            checkPacket(packet);
            detail::require(index < size() && pending[index].original == draft.original,
                            L"Select the queued reply to edit.");
            message(packet, draft, unsigned(index + 1), rep::localClock());
            pending[index] = ReplyDraft(draft);
        });
    }
    bool save(const Packet &packet, const std::filesystem::path &path, std::wstring &error) const {
        return checked(error, [&] {
            checkPacket(packet);
            detail::require(!empty(), L"Queue at least one reply.");
            auto when = rep::localClock();
            const std::string id(packet.id.begin(), packet.id.end());
            auto stream = rep::field(id, 128);
            for (size_t i = 0; i < pending.size(); ++i)
                stream += message(packet, pending[i], unsigned(i + 1), when);
            auto zip = rep::archive(id, stream, when);
            detail::require(rep::writeNew(path, zip),
                            L"Choose a new .REP name in a writable local folder. Existing files are kept.");
        });
    }
};
} // namespace relay::qwk
