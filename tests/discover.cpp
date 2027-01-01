// Portable discovery checks use the actual Relay Board model on Windows.
// No calls, no user files, no address resolution.
#include "../src/discover.hpp"
#include <iostream>
#include <set>
#include <stdexcept>
#include <tuple>
#ifdef _WIN32
#include "../src/config.hpp"
using Board = relay::Board;
#else
struct Board {
    std::wstring name, host = L"nightlinebbs.com", group, user;
    int port = 22, profile = 0, grid = 0, kind = 1;
    bool favorite = false;
    int protocol() const { return kind; }
    void setProtocol(int p) { kind = p; }
};
#endif
using namespace relay::discover;
namespace {
void require(bool yes, const char *reason) {
    if (!yes)
        throw std::runtime_error(reason);
}
void testCatalog() {
    auto choices = catalog();
    require(choices.size() >= 11, "expected ten or more boards plus a second Nightline route");
    std::set<std::tuple<std::wstring, int, int>> endpoints;
    std::set<std::wstring> systems;
    const std::vector<Board> none;
    for (auto &e : choices) {
        require(e.listed && e.saved < 0 && !e.favorite && e.savedUser.empty(), "unpersonalized catalog");
        auto b = e.board(none);
        require(b.user.empty() && !b.favorite, "unpersonalized board");
        require(b.host == e.host && b.port == e.port && b.profile == e.profile && b.grid == e.grid &&
                    b.name == e.name && b.group == e.group && b.protocol() == e.protocol,
                "apply suggested profile");
        require(!b.host.empty() && !b.name.empty() && !b.group.empty() && !e.tags.empty() &&
                    !e.description.empty() && b.port >= 1 && b.port <= 65535,
                "entry metadata");
        require(endpoints.emplace(b.host, b.port, b.protocol()).second, "distinct routes");
        systems.insert(b.host);
#ifdef _WIN32
        require(b.valid() && b.metadataOK() && e.transport() == b.transport(), "Windows Board validation");
#endif
    }
    require(systems.size() >= 10, "ten distinct hosts");
    auto night = search(choices, L"NIghtLINE");
    require(night.size() == 2 && night.front().port == 22 && night.front().protocol == 1 &&
                night.front().grid == 0 && night.front().profile == 0 && night.back().port == 23 &&
                night.back().protocol == 0,
            "TAF and classic Nightline");
    require(search(choices, L"nightline ssh").size() == 1, "SSH route only");
    require(search(choices, L"nightline telnet").size() == 1, "Telnet route only");
    require(search(choices, L"chat ssh").size() == 1, "chat over SSH");
    require(search(choices, L"doors synchronet").size() == 2, "game board tags");
    auto retro = search(choices, L"  peTsCIi \t 6400\r\n C64");
    require(retro.size() == 1 && retro.front().grid == 4 && retro.front().profile == 4, "Commodore defaults");
    auto atari = search(choices, L"ptbbs.ddns.net:8000 Atari");
    require(atari.size() == 1 && atari[0].grid == 5 && atari[0].profile == 5, "Atari defaults");
    require(search(choices, L"Vintage petSCii ssh").empty(), "all terms required");
    require(search(choices, L"windows SOUrce:2323").empty(), "no invented addresses");
    require(search(choices, L"2323 windows SOURCE telnet RIP").size() == 1, "match multiple fields");
    require(search(choices, L"VerTrauEn SynchroNET vert.").size() == 1, "Vertrauen");
    require(search(choices, L" \t\n").size() == choices.size(), "white space");
    require(search(choices, L"", Filter::Saved).empty(), "no implied saves");
    require(search(choices, L"", Filter::Favorites).empty(), "no implied favorites");
    std::cout << "PASS discovery " << systems.size() << " boards and " << choices.size()
              << " endpoints, tags, profiles, all-term search\n";
}

void testMerge() {
    Board a;
    a.name = L"My club";
    a.group = L"My local group";
    a.host = L"NIGHTLINEBBS.COM.";
    a.user = L"privatehandle";
    a.profile = 11;
    a.grid = 2;
    Board b = a;
    b.user = L"secondhandle";
    b.name = L"My club 2";
    b.favorite = true;
    b.grid = 3;
    Board c = a;
    c.port = 23;
    c.host = L"nightlinebbs.com";
    c.name = L"Other SSH";
    Board d;
    d.host = L"example.invalid/Path";
    d.setProtocol(3);
    d.port = 443;
    d.name = L"Separate";
    std::vector<Board> saved{a, b, c, d};
    auto rows = merge(saved);
    auto local = search(rows, L"", Filter::Saved);
    require(rows.size() == catalog().size() + 3 && local.size() == 4 && rows.front().saved == 1,
            "stable favorites");
    require(saved[0].name == a.name && saved[2].user == a.user && !saved[0].favorite &&
                saved[3].group.empty(),
            "originals unchanged");
    require(local[1].name == a.name && local[1].group == a.group && local[1].listed &&
                local[1].profile == 11 && local[1].grid == 2,
            "saved labels and terminal override defaults");
    require(local[2].port == 23 && !local[2].listed && local[2].transport() == L"SSH", "protocol isolation");
    require(search(rows, L"", Filter::Favorites).size() == 1, "favorite count");
    require(search(rows, L"my local group TAF nightline", Filter::Public).size() == 2,
            "saved aliases retain tags");
    require(search(rows, L"nightline telnet").size() == 1, "one catalog row per remaining endpoint");
    require(search(rows, L"privatehandle").empty() && search(rows, L"secondhandle").empty(),
            "no username in search index");
    require(search(rows, L"example.invalid", Filter::Public).empty(), "no other saved hosts in public list");
    for (auto &e : local) {
        auto preserved = e.board(saved);
        require(preserved.host == saved[e.saved].host && preserved.user == saved[e.saved].user &&
                    preserved.grid == saved[e.saved].grid && preserved.group == saved[e.saved].group,
                "exact board");
    }
    std::swap(saved[0], saved[1]);
    require(rows[0].board(saved).host.empty(), "stale row cannot change accounts");
    saved.clear();
    require(local[2].board(saved).host.empty(), "removed row cannot dial a default address");
    std::cout << "PASS discovery account isolation, duplicate handling, favorites and stale rows\n";
}

void testOrder() {
    std::vector<Board> saved(1024);
    for (size_t i = 0; i < saved.size(); ++i) {
        saved[i].name = L"Board " + std::to_wstring(i);
        saved[i].host = L"example.invalid";
        saved[i].group = (i % 2) ? L"Retro" : L"Local";
        saved[i].setProtocol(i % 2);
        saved[i].port = 10000 + int(i);
        saved[i].favorite = i % 31 == 0;
    }
    auto rows = merge(saved);
    require(rows.size() == 1024 + catalog().size(), "browse without evicting boards");
    require(search(rows, L"11023", Filter::Saved).size() == 1, "last address reachable");
    for (auto sort : {Sort::Name, Sort::Protocol, Sort::Group}) {
        auto views = search(rows, L"", Filter::All, sort);
        auto key = [sort](const Entry &e) {
            return detail::lower(sort == Sort::Name ? e.name : sort == Sort::Group ? e.group : e.transport());
        };
        for (size_t i = 1; i < views.size(); ++i)
            require(key(views[i - 1]) <= key(views[i]), "sort");
    }
    require(rows[0].saved == 0 && rows[1].saved == 31, "search must preserve input order");
    std::cout << "PASS discovery sorting, full local directory and read-only views\n";
}
} // namespace
int main() try {
    testCatalog();
    testMerge();
    testOrder();
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL discovery " << e.what() << '\n';
    return 1;
}
