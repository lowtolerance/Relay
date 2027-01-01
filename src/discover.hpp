#pragma once
// Local, read-only discovery. No address resolution, host status guesses, or
// profile writes. The caller explicitly selects an entry before dialing.
#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace relay::discover {
enum class Filter { All, Saved, Favorites, Public };
enum class Sort { Default, Name, Group, Protocol };

namespace detail {
inline constexpr wchar_t fold(wchar_t c) {
    return c >= L'A' && c <= L'Z' ? wchar_t(c + (L'a' - L'A')) : c;
}
inline std::wstring lower(std::wstring_view s) {
    std::wstring word(s);
    std::transform(word.begin(), word.end(), word.begin(), fold);
    return word;
}
inline bool equal(std::wstring_view a, std::wstring_view b) {
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](wchar_t x, wchar_t y) { return fold(x) == fold(y); });
}
inline bool less(std::wstring_view a, std::wstring_view b) {
    return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(),
                                        [](wchar_t x, wchar_t y) { return fold(x) < fold(y); });
}
} // namespace detail

struct Entry {
    std::wstring name, host, group, tags, description;
    int port = 23, protocol = 0, profile = 3, grid = 1;
    int saved = -1;
    bool favorite = false, listed = false;
    // A nickname or personal group must not hide a catalog match from search.
    std::wstring originalName, originalGroup;
    // Not indexed or displayed. Prevent a stale row targeting another account.
    std::wstring savedUser;

    std::wstring transport() const {
        constexpr const wchar_t *names[] = {L"Telnet", L"SSH",    L"WS",      L"WSS",    L"Telnet TLS",
                                            L"RLogin", L"Serial", L"Raw TCP", L"Raw TLS"};
        return unsigned(protocol) < std::size(names) ? names[protocol] : L"Unknown";
    }
    template <class Board> Board board(const std::vector<Board> &savedBoards) const {
        Board b{};
        if (saved != -1) {
            if (saved >= 0 && size_t(saved) < savedBoards.size()) {
                const auto &s = savedBoards[size_t(saved)];
                if (s.host == host && s.port == port && s.protocol() == protocol && s.user == savedUser)
                    return s;
            }
            b.host.clear();
            return b;
        }
        b.host = host;
        b.name = name;
        b.group = group;
        b.port = port;
        b.setProtocol(protocol);
        b.profile = profile;
        b.grid = grid;
        b.user.clear();
        b.favorite = false;
        return b;
    }
};

// Profile and grid IDs match Relay's board directory. Sources in DISCOVERY.md.
// There are no usernames, passwords, trust pins, login steps, or input macros.
inline std::vector<Entry> catalog() {
    std::vector<Entry> entries;
    entries.reserve(14);
    auto add = [&](const wchar_t *name, const wchar_t *host, const wchar_t *group, const wchar_t *tags,
                   const wchar_t *description, int port = 23, int protocol = 0, int profile = 3,
                   int grid = 1) {
        auto &e = entries.emplace_back();
        e.name = name;
        e.host = host;
        e.group = group;
        e.tags = tags;
        e.description = description;
        e.port = port;
        e.protocol = protocol;
        e.profile = profile;
        e.grid = grid;
        e.listed = true;
    };
    add(L"Nightline", L"nightlinebbs.com", L"TAF", L"Graphics  Games  Radio",
        L"Try TAF apps, multiplayer games and tracker radio with automatic graphics negotiation.", 22, 1, 0,
        0);
    add(L"Nightline", L"nightlinebbs.com", L"TAF", L"ANSI  CP437  Classic",
        L"Explore Nightline in classic 80-column text over an unencrypted link.");
    add(L"Vertrauen", L"vert.synchro.net", L"Community", L"Synchronet  Files  Messages",
        L"The home board of Synchronet. Browse its message areas and file library.");
    add(L"The Windows Source BBS", L"bbs.windowssourcebbs.com", L"Games", L"RemoteAccess  Doors  RIP",
        L"An Indiana board restored from a 1990s backup. Try the original menus, ANSI art and door games.",
        2323);
    add(L"Digital Distortion", L"bbs.digitaldistortionbbs.com", L"Games", L"Synchronet  Doors  FidoNet",
        L"Play classic doors, browse older BBS utilities or read DOVE-Net and fsxNet messages.", 22, 1);
    add(L"The Fool's Quarter", L"fqbbs.synchro.net", L"Games", L"Synchronet  Doors  Files",
        L"Explore a Synchronet board with a collection of classic BBS door software.", 2022, 1);
    add(L"Cyrellia BBS", L"bbs.cyrellia.com", L"Community", L"Chat  IRC  Files",
        L"An Orlando community with real-time chat, an IRC gateway and shared files.", 2222, 1);
    add(L"InterLinked BBS", L"bbs.phreaknet.org", L"Community", L"PhreakNet  Modem  Telephony",
        L"A board for telephone enthusiasts with both modem and internet access.", 22, 1);
    add(L"8-Bit Boyz BBS", L"bbs.8bitboyz.com", L"Community", L"Mystic  FidoNet  Games",
        L"Meet retrocomputing fans through fsxNet and RetroNet, or try inter-board games.", 6502);
    add(L"Level 29", L"bbs.fozztexx.com", L"Vintage", L"Retro  Modem  Dial-up",
        L"Visit the RetroBattlestations board, also reachable by low-speed modem.");
    add(L"Particles!", L"particlesbbs.dyndns.org", L"Vintage", L"Commodore  PETSCII  C64",
        L"Start in 40-column Commodore mode. The board also supports 80-column ANSI.", 6400, 0, 4, 4);
    add(L"Part-Time BBS", L"ptbbs.ddns.net", L"Vintage", L"Atari  ATASCII  Games",
        L"Read restored messages from the late 1980s on an Atari 8-bit board.", 8000, 0, 5, 5);
    add(L"Aerodrome", L"theaerodromebbs.com", L"Vintage", L"Apple II  Games  Files",
        L"Browse message boards, games and file transfers on an Apple II system.", 6502);
    add(L"AfterHours BBS", L"thekeep.net", L"Vintage", L"TI-99/4A  Hardware",
        L"The KEEP hosts this board on original Texas Instruments hardware.", 9918);
    return entries;
}

// Saved addresses are authoritative. Match the catalog by exact transport and
// port and a case-insensitive DNS name. Never substitute one account for another.
template <class Board> std::vector<Entry> merge(const std::vector<Board> &savedBoards) {
    auto published = catalog();
    std::vector<bool> covered(published.size());
    std::vector<Entry> result;
    result.reserve(savedBoards.size() + published.size());
    for (size_t i = 0; i < savedBoards.size(); ++i) {
        auto &s = savedBoards[i];
        Entry row;
        std::wstring_view dns = s.host;
        if (dns.ends_with(L'.'))
            dns.remove_suffix(1);
        for (size_t k = 0; k < published.size(); ++k) {
            auto &p = published[k];
            if (s.port != p.port || s.protocol() != p.protocol || !detail::equal(dns, p.host))
                continue;
            covered[k] = true;
            row = p;
            row.originalName = p.name;
            row.originalGroup = p.group;
            break;
        }
        row.saved = int(i);
        row.savedUser = s.user;
        row.favorite = s.favorite;
        row.host = s.host;
        row.port = s.port;
        row.protocol = s.protocol();
        row.profile = s.profile;
        row.grid = s.grid;
        if (!s.name.empty())
            row.name = s.name;
        if (row.name.empty())
            row.name = s.host;
        if (!s.group.empty())
            row.group = s.group;
        if (row.group.empty())
            row.group = L"Saved";
        if (!row.listed) {
            row.tags = row.transport();
            row.description = L"Saved in your local directory.";
        }
        result.push_back(std::move(row));
    }
    std::stable_partition(result.begin(), result.end(), [](const Entry &e) { return e.favorite; });
    for (size_t i = 0; i < published.size(); ++i)
        if (!covered[i])
            result.push_back(std::move(published[i]));
    return result;
}

inline std::vector<Entry> search(const std::vector<Entry> &list, std::wstring_view query,
                                 Filter filter = Filter::All, Sort sort = Sort::Default) {
    const auto text = detail::lower(query);
    std::wstring_view rest = text;
    std::vector<std::wstring_view> terms;
    constexpr auto spaces = L" \t\r\n";
    while (true) {
        size_t start = rest.find_first_not_of(spaces);
        if (start == rest.npos)
            break;
        rest.remove_prefix(start);
        auto end = rest.find_first_of(spaces);
        terms.push_back(rest.substr(0, end));
        if (end == rest.npos)
            break;
        rest.remove_prefix(end);
    }
    std::vector<Entry> result;
    for (auto &e : list) {
        if ((filter == Filter::Saved && e.saved < 0) || (filter == Filter::Favorites && !e.favorite) ||
            (filter == Filter::Public && !e.listed))
            continue;
        if (!terms.empty()) {
            auto haystack = detail::lower(e.name + L" " + e.host + L":" + std::to_wstring(e.port) + L" " +
                                          e.tags + L" " + e.group + L" " + e.transport() + L" " +
                                          e.description + L" " + e.originalName + L" " + e.originalGroup);
            if (!std::all_of(terms.begin(), terms.end(),
                             [&](auto term) { return haystack.find(term) != haystack.npos; }))
                continue;
        }
        result.push_back(e);
    }
    if (sort != Sort::Default)
        std::stable_sort(result.begin(), result.end(), [&](const Entry &a, const Entry &b) {
            if (sort == Sort::Group && !detail::equal(a.group, b.group))
                return detail::less(a.group, b.group);
            if (sort == Sort::Protocol && a.protocol != b.protocol)
                return detail::less(a.transport(), b.transport());
            return detail::less(a.name, b.name);
        });
    return result;
}
} // namespace relay::discover
