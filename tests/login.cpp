#include "../src/login.hpp"
#include "../src/terminal.hpp"
#include <iostream>
#include <stdexcept>
using namespace relay;
using namespace relay::login;
#define CHECK(c)                                                                                             \
    do {                                                                                                     \
        if (!(c))                                                                                            \
            throw std::runtime_error("line " + std::to_string(__LINE__) + ": " #c);                          \
    } while (0)

struct Fixture {
    Runner runner;
    Terminal tty{{80, 25, 8, 16, true, true, 16}};
    uint64_t time = 1000;
    int fetches = 0;
    std::string sent, credential = "example-only";
    void start(Program p, bool ssh = false) {
        p.enabled = true;
        runner.begin(p, ssh, time);
    }
    void advance(unsigned ms, bool dirty = false, bool blocked = false) {
        time += ms;
        runner.tick(
            tty, dirty, blocked, [&](std::string_view s) { sent += s; },
            [&] {
                ++fetches;
                return credential;
            },
            time);
    }
    void feed(std::string_view text) {
        for (char c : text) {
            tty.feed({&c, 1});
            advance(1, true);
        }
    }
    void settle() { advance(220); }
};

static void classic() {
    Fixture b;
    auto p = guest();
    b.runner.begin(p, false, b.time);
    b.feed("Login: ");
    b.settle();
    CHECK(b.sent.empty() && !b.runner.active());
    b.start(p);
    b.feed("\033[H\033[2J\033[31mLo\033[1mg");
    b.settle();
    CHECK(b.sent.empty());
    b.feed("iN:\033[0m  ");
    b.advance(120);
    CHECK(b.sent.empty());
    b.settle();
    CHECK(b.sent == "guest\r" && b.runner.state() == State::Done);
    b.feed("\r\nLogin: ");
    b.settle();
    CHECK(b.sent == "guest\r" && !b.fetches);
    Fixture multi;
    multi.start({true,
                 30,
                 {{"Login:", Action::Handle, "guest"},
                  {"Press enter", Action::Enter, ""},
                  {"Menu key", Action::Key, "F"},
                  {"Command:", Action::Command, "LIST FILES"}}});
    for (auto page : {"Login:  ", "guest\r\nPress   ENTER to continue", "\r\nMenu key: ", "\r\nCommand: "}) {
        multi.feed(page);
        multi.settle();
    }
    CHECK(multi.sent == "guest\r\rFLIST FILES\r" && multi.runner.state() == State::Done);
    std::cout << "PASS disabled default, fragmented decoded prompt, single delivery and ordered actions\n";
}

static void echo() {
    auto p = guest();
    p.steps[0].erase = 12;
    for (std::string report : {"[24;80R", "[1;1r", "1;1R", "^[[?5;42R", ";1R"}) {
        Fixture b;
        b.start(p);
        b.feed("Login: " + report);
        b.settle();
        CHECK(b.sent == std::string(12, '\b') + "guest\r");
    }
    for (std::string text : {"Login: alice", "Login: [24;8W", "Login: [24;80Rnext", "Login: [9;1R\001",
                             "Login: \033[8mX", "Login: \033[0m[5;9R\bX", "Autologin: ",
                             "Login: SECRET\r\nnew input", "\033]0;Login:\007", "Login: [1;12345R"}) {
        Fixture b;
        b.start(p);
        b.feed(text);
        b.settle();
        CHECK(b.sent.empty());
    }
    Fixture noClear;
    noClear.start(guest());
    noClear.feed("Login: [24;80R");
    noClear.settle();
    CHECK(noClear.sent.empty());
    Fixture overlay;
    overlay.start(guest());
    overlay.feed("Login: \033Pq~\033\\");
    overlay.settle();
    CHECK(overlay.sent.empty());
    std::cout << "PASS restricted cursor-report cleanup and rejection of unrelated echoes, hidden text and "
                 "graphics\n";
}
static void secure() {
    Program p{true, 10, {{"Login:", Action::Handle, "visitor"}, {"Password:", Action::Secret, ""}}};
    Fixture notPinned;
    notPinned.start(p);
    notPinned.feed("Login: ");
    notPinned.settle();
    CHECK(notPinned.runner.state() == State::RequiresPin && !notPinned.fetches && notPinned.sent.empty());
    Fixture b;
    b.start(p, true);
    b.feed("Password: ");
    b.settle();
    CHECK(!b.fetches && b.sent.empty());
    b.feed("\033[2J\033[HLogin: ");
    b.settle();
    CHECK(b.sent == "visitor\r" && !b.fetches);
    for (std::string other :
         {"Incorrect Password: ", "Password: wrong", "Password: \r\n", "Password: \033[1G"}) {
        b.feed("\033[2J\033[H" + other);
        b.settle();
        CHECK(!b.fetches);
    }
    b.feed("\033[2J\033[H\033[90mpASsWOrD: ");
    b.settle();
    CHECK(b.fetches == 1);
    CHECK(b.sent == "visitor\rexample-only\r" && b.runner.state() == State::Done);
    b.feed("\r\nPassword: ");
    b.settle();
    CHECK(b.fetches == 1);
    for (auto value : {"", "bad\rsecret", "bad\ninput", "terminal\033[H"}) {
        Fixture c;
        c.credential = value;
        c.start({true, 5, {{"Password:", Action::Secret, ""}}}, true);
        c.feed("Password: ");
        c.settle();
        CHECK(c.sent.empty() && c.runner.state() == State::NoCredential);
    }
    std::cout
        << "PASS pinned SSH gate, exact secret prompt, no early lookup, no retries and control rejection\n";
}
static void lifecycle() {
    Fixture b;
    b.start(guest());
    b.feed("Login: ");
    b.runner.togglePause(b.time);
    b.advance(61000);
    CHECK(b.sent.empty() && b.runner.paused());
    b.runner.togglePause(b.time);
    b.advance(2);
    b.settle();
    CHECK(b.sent == "guest\r");
    Fixture c;
    c.start(guest());
    c.feed("Login: ");
    c.runner.abort();
    c.settle();
    CHECK(c.sent.empty() && c.runner.state() == State::Aborted);
    Fixture d;
    d.start(guest());
    d.feed("Login: ");
    d.advance(30000);
    CHECK(d.sent.empty() && d.runner.state() == State::Timeout);
    Fixture e;
    e.start(guest());
    e.feed("Login: ");
    e.advance(200, false, true);
    CHECK(e.sent.empty() && e.runner.state() == State::Aborted);
    Fixture f;
    f.start({true, 5, {{"Continue", Action::Key, " "}, {"Continue", Action::Key, " "}}});
    f.feed("Continue");
    f.settle();
    f.advance(500, true);
    f.settle();
    CHECK(f.sent == " ");
    f.feed("\r\nContinue");
    f.settle();
    CHECK(f.sent == "  ");
    Fixture g;
    g.start(guest());
    g.feed("Login: ");
    g.tty.feed("unknown");
    g.settle();
    CHECK(g.sent.empty());
    std::cout << "PASS pause, timeout, abort, blocked transfer and stale prompt handling\n";
}
static void branching() {
    Program p{true,
              10,
              {{"More?", Action::Enter, "", 0, "Handle:", 2},
               {"Login:", Action::Handle, "guest", 0, "Handle:", 0, 250},
               {"Press Enter", Action::Enter, "", 0, "Main menu", -1}}};
    Fixture a;
    a.start(p);
    a.feed("Mo\033[0mre?");
    a.settle();
    CHECK(a.sent == "\r");
    a.feed("\r\nLogin: ");
    a.advance(400);
    CHECK(a.sent == "\r");
    a.advance(25);
    CHECK(a.sent == "\rguest\r");
    a.feed("\r\nPress Enter");
    a.settle();
    CHECK(a.sent == "\rguest\r\r" && a.runner.state() == State::Done);

    Fixture b;
    b.start(p);
    b.feed("Enter your Ha\033[33mndle: ");
    b.settle();
    CHECK(b.sent.empty() && b.runner.status() == L"Login 2/3");
    b.advance(1);
    b.advance(400);
    CHECK(b.sent.empty());
    b.feed("alice"); // change between match and send
    b.settle();
    CHECK(b.sent.empty());
    b.feed("\r\nHandle: ");
    b.advance(425);
    CHECK(b.sent == "guest\r");
    b.feed("\r\nMain Menu");
    b.settle();
    CHECK(b.sent == "guest\r" && b.runner.state() == State::Done);

    Fixture c;
    c.start({true, 5, {{"More?", Action::Enter, "", 0, "No more?", -1}}});
    c.feed("No more?");
    c.settle();
    CHECK(c.sent.empty() && c.runner.state() == State::Done); // alternate takes priority
    std::cout << "PASS alternate response, stable delay, forward branch, finish and changed screen\n";
}
static void waiting() {
    Program p{true,
              15,
              {{"Press Enter", Action::Enter, "", 0, "", 0, 0, 1, true},
               {"Welcome", Action::Wait, "", 0, "Main menu", 0, 0, 2, true},
               {"Command:", Action::Key, "L"}}};
    Fixture a;
    a.start(p);
    a.feed("Command:");
    a.settle();
    CHECK(a.sent == "L" && a.runner.state() == State::Done);

    Fixture b;
    b.start(p);
    b.advance(1000);
    CHECK(b.runner.status() == L"Login 2/3");
    b.feed("Main Menu");
    b.settle();
    CHECK(b.runner.status() == L"Login 3/3" && b.sent.empty());
    b.feed("\r\nCommand:");
    b.settle();
    CHECK(b.sent == "L");

    Fixture c;
    p.steps[1].optional = false;
    c.start(p);
    c.feed("Command:");
    c.settle();
    c.advance(1000);
    c.advance(1);
    c.advance(2000);
    CHECK(c.runner.state() == State::Timeout && c.sent.empty());

    Fixture d;
    d.start({true, 5, {{"", Action::Delay, "", 0, "", 0, 500}, {"Login:", Action::Handle, "guest"}}});
    d.feed("Login:");
    d.advance(350);
    d.runner.togglePause(d.time);
    d.advance(16000);
    d.runner.togglePause(d.time);
    d.advance(120);
    CHECK(d.runner.status() == L"Login delay 1/2" && d.sent.empty());
    d.advance(30);
    d.advance(1);
    d.settle();
    CHECK(d.sent == "guest\r");

    Fixture e;
    e.start({true,
             5,
             {{"Continue", Action::Key, " "},
              {"", Action::Delay, "", 0, "", 0, 500},
              {"Ready", Action::Key, "Y", 0, "Continue"}}});
    e.feed("Continue");
    e.settle();
    e.advance(510);
    e.advance(1);
    e.settle();
    CHECK(e.sent == " ");
    e.feed("\r\nContinue");
    e.settle();
    CHECK(e.sent == " Y");

    Fixture f;
    f.start({true, 5, {{"", Action::Delay, "", 0, "", 0, 500}}});
    f.advance(510, false, true);
    CHECK(f.runner.state() == State::Aborted && f.sent.empty());

    Fixture g;
    g.start({true, 5, {{"First", Action::Wait, "", 0, "", 0, 0, 1, true}}});
    g.advance(1000);
    CHECK(g.runner.state() == State::Done && g.sent.empty());
    std::cout << "PASS optional steps, timer override, silent waits, pause and stale prompt across delay\n";
}

static Program largest() {
    Step step{std::string(64, 'A'),
              Action::Command,
              std::string(32, 'C'),
              0,
              std::string(64, 'B'),
              -1,
              10000,
              120,
              true};
    return {true, 120, std::vector<Step>(maxSteps, step)};
}
static void extendedValidation() {
    namespace ld = relay::login::detail;
    auto basic = guest();
    basic.enabled = true;
    std::string legacy("RL1\001\036\001\000\000\006\005Login:guest", 21);
    CHECK(ld::encode(basic) == legacy && ld::decode(legacy, false) == basic);
    auto large = largest();
    auto data = ld::encode(large);
    CHECK(data.starts_with("RL2") && data.size() == 2046 && ld::decode(data, false) == large);
    for (size_t n = 0; n < data.size(); ++n)
        CHECK(!ld::decode(data.substr(0, n), false));
    for (auto [index, bad] : std::vector<std::pair<int, int>>{
             {3, 2}, {5, 13}, {6, 7}, {8, 65}, {10, 65}, {11, 2}, {13, 255}, {14, 121}, {15, 2}}) {
        auto damaged = data;
        damaged[index] = char(bad);
        CHECK(!ld::decode(damaged, false));
    }
    for (Step bad : std::vector<Step>{{"Continue", Action::Enter, "", 0, " continue "},
                                      {"Continue", Action::Enter, "", 0, "Broken\r"},
                                      {"Login:", Action::Handle, "guest", 0, "Password:"},
                                      {"Login:", Action::Handle, "guest", 0, "Handle:", 1},
                                      {"Login:", Action::Handle, "guest", 0, "Handle:", 2},
                                      {"Login:", Action::Handle, "guest", 0, "", -1},
                                      {"Ready", Action::Wait, "oops"},
                                      {"Ready", Action::Wait, "", 0, "", 0, -1},
                                      {"Ready", Action::Wait, "", 0, "", 0, 900, 1},
                                      {"Ready", Action::Wait, "", 0, "", 0, 0, 121},
                                      {"", Action::Delay, ""},
                                      {"", Action::Delay, "", 0, "", 0, 10001},
                                      {"", Action::Delay, "", 0, "", 0, 250, 0, true},
                                      {"Foo", Action::Delay, "", 0, "", 0, 500},
                                      {"Password:", Action::Secret, "", 0, "Password?"},
                                      {"Password:", Action::Secret, "", 0, "", 0, 0, 0, true}}) {
        Fixture f;
        f.start({true, 30, {bad}}, true);
        CHECK(f.runner.state() == State::Invalid && f.sent.empty() && !f.fetches);
    }
    Program p{true,
              5,
              {{"Login:", Action::Handle, "guest", 0, "Welcome", 3},
               {"Enter", Action::Enter, ""},
               {"Notice", Action::Wait, ""}}};
    auto before = p;
    CHECK(!ld::removeStep(p, 2) && p == before);
    CHECK(ld::moveStep(p, 1, 2) && p.steps[0].branch == 2);
    CHECK(!ld::moveStep(p, 1, 0) && p.steps[0].branch == 2);
    CHECK(ld::moveStep(p, 1, 2) && p == before);
    CHECK(ld::removeStep(p, 1) && p.steps[0].branch == 2);
    CHECK(ld::decode(ld::encode(p), false) == p);

    p.steps.push_back({"Password:", Action::Secret, ""});
    CHECK(!ld::decode(ld::encode(p), false));
    Fixture untrusted;
    untrusted.start(p);
    CHECK(untrusted.runner.state() == State::RequiresPin && !untrusted.fetches);
    p.steps.push_back({"Password:", Action::Secret, ""});
    CHECK(ld::encode(p).empty());
    std::cout
        << "PASS legacy and extended format, 12-step bounds, branch edits and credential restrictions\n";
}
static void validation() {
    auto valid = guest();
    valid.enabled = true;
    auto data = relay::login::detail::encode(valid);
    CHECK(relay::login::detail::decode(data, false) == valid);
    for (size_t n = 0; n < data.size(); ++n)
        CHECK(!relay::login::detail::decode(data.substr(0, n), false));
    CHECK(!relay::login::detail::decode(data + 'X', false));
    for (Step bad : std::vector<Step>{{"Login:", Action::Handle, "g\radmin"},
                                      {"Login:", Action::Handle, "g", 17},
                                      {"Password:", Action::Handle, "anything"},
                                      {"Enter:", Action::Enter, "??"},
                                      {"Command", Action::Key, "two"},
                                      {"Menu", Action::Command, "\033[A"},
                                      {"Invalid", Action(55), "test"},
                                      {"Login:", Action::Secret, ""},
                                      {"Password:", Action::Secret, "no"},
                                      {"\033[H", Action::Key, "1"}}) {
        Fixture b;
        b.start({true, 30, {bad}}, true);
        CHECK(b.runner.state() == State::Invalid);
    }
    valid.steps.resize(maxSteps + 1, valid.steps[0]);
    CHECK(relay::login::detail::encode(valid).empty());
    std::cout << "PASS strict program bounds, no credential literals and truncated storage rejection\n";
}
#ifdef _WIN32
// The standalone test supplies a disposable INI, separate from the directory.
namespace relay {
static std::wstring testPath;
inline const std::wstring &ini() { return testPath; }
inline bool writeConfig(const wchar_t *section, const std::wstring &key, const wchar_t *value) {
    return !testPath.empty() && WritePrivateProfileStringW(section, key.c_str(), value, testPath.c_str());
}
} // namespace relay
static void persistence() {
    wchar_t base[MAX_PATH]{}, path[MAX_PATH]{};
    auto length = GetTempPathW(MAX_PATH, base);
    CHECK(length && length < MAX_PATH - 14 && GetTempFileNameW(base, L"rlg", 0, path));
    struct Cleanup {
        ~Cleanup() { DeleteFileW(relay::testPath.c_str()); }
    } cleanup;
    relay::testPath = path;
    struct Site {
        bool ssh;
        std::wstring identity;
        bool valid() const { return true; }
        std::wstring infoKey() const { return identity; }
    } a{true, L"ssh-localhost@22-0061"}, b{true, L"ssh-localhost@22-0062"};
    auto p = guest();
    p.enabled = true;
    p.steps.push_back({"Password:", Action::Secret, ""});
    CHECK(relay::login::save(a, p));
    CHECK(relay::login::load(a) == p);
    wchar_t blob[4096]{};
    CHECK(GetPrivateProfileStringW(L"LoginV1", a.identity.c_str(), L"", blob, 4096, path) > 0);
    CHECK(std::wstring_view(blob).find(L"Login:") == std::wstring_view::npos);
    CHECK(relay::writeConfig(L"LoginV1", b.identity, blob));
    CHECK(relay::login::load(b) == Program{});
    b.ssh = false;
    CHECK(!relay::login::save(b, p));
    CHECK(relay::login::save(a, largest()) && relay::login::load(a) == largest());
    CHECK(relay::login::forget(a));
    CHECK(relay::login::load(a) == Program{});
    std::cout << "PASS Windows DPAPI settings isolation, round trip and deletion\n";
}
#endif
int main() {
    classic();
    echo();
    secure();
    lifecycle();
    validation();
    branching();
    waiting();
    extendedValidation();
#ifdef _WIN32
    persistence();
#endif
}
