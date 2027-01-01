#include "../src/script.hpp"
#include "../src/terminal.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace relay;
using namespace relay::script;
#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr))                                                                                         \
            throw std::runtime_error("Line " + std::to_string(__LINE__) + " failed: " #expr);                \
    } while (0)

static Program compile(std::string_view source) {
    std::wstring error;
    auto p = parse(source, error);
    if (!p)
        std::wcerr << error << L'\n';
    CHECK(p && error.empty());
    return *p;
}
static void invalid(std::string_view source) {
    std::wstring error;
    auto p = parse(source, error);
    CHECK(!p && !error.empty());
}
struct BoardTest {
    Terminal terminal{{80, 25, 8, 16}};
    Runner flow;
    uint64_t now = 1000;
    std::string wire;
    void start(std::string_view source) { CHECK(flow.begin(compile(source), now)); }
    void tick(unsigned ms = 0, bool dirty = false, bool blocked = false) {
        now += ms;
        flow.tick(terminal, dirty, blocked, [&](std::string_view s) { wire += s; }, now);
    }
    void receive(std::string_view s) {
        terminal.feed(s);
        tick(1, true);
    }
    void screen(std::string_view text) { receive("\x1b[2J\x1b[H" + std::string(text)); }
    State state() const { return flow.state(); }
};
static void language() {
    auto p = compile("\xef\xbb\xbf\t# Public test\r\n wait 10 \"more?\"\nkey f1\nstop\n");
    CHECK(p.sends() == 1 && p.bytes() == 3 && p.size() == 3);
    CHECK(p.preview() == L"wait 10 \"more?\"\nkey f1\nstop");
    for (const auto *s : {"",
                          "#comment",
                          "run exe",
                          "including \"data\"",
                          "key a",
                          "line \"x\"",
                          "text \"y\"",
                          "delay 1\nkey f",
                          "delay 0",
                          "delay 10001",
                          "wait 0 \"abc\"",
                          "wait 121 \"abc\"",
                          "wait 1 \"ab\"",
                          "wait 1 \"+++\"",
                          "wait 1 \"a\tb\"",
                          "wait 12 \"more?\" trailing",
                          "wait 3 \"Password:\"",
                          "wait 2 \"pass phrase\"",
                          "wait 4 \"main\" or \"OTP:\" goto end",
                          "wait 1 \"abc\"\nkey F13",
                          "wait 2 \"abc\"\nline \"\x1b[3D\"",
                          "wait 3 \"abc\"\ntext \"a\" trailing",
                          "wait 1 \"abc\"\ndelay 800\nkey x",
                          "wait 3 \"abc\"\nkey x\nkey y",
                          "wait 3 \"abc\"\nline \"x\"\ndelay 1\ntext \"y\"",
                          "wait 2 \"abc\"\nline \"password=secret\"",
                          "repeat 0\nstop\nend",
                          "repeat 17\nstop\nend",
                          "repeat 2\nend",
                          "repeat 2\nrepeat 2\nstop\nend\nend",
                          "repeat 1\nlabel x\nstop\nend",
                          "label x\nlabel x\nstop",
                          "goto bad",
                          "goto x\nlabel x",
                          "label x\nwait 5 \"abc\" timeout x",
                          "wait 1 \"abc\" or \"ABC\" goto end\nlabel end\nstop",
                          "wait 2 \"abc\" timeout skip\nlabel skip\nkey x",
                          "goto send\nwait 2 \"abc\"\nlabel send\nkey x",
                          "goto skip\nwait 2 \"abc\"\nlabel skip\ndelay 100\nkey x",
                          "wait 3 \"abc\"\nrepeat 2\nkey f\nend",
                          "repeat 3\nwait 3 \"abc\"",
                          "repeat 16\nstop\nstop\nstop\nstop\nstop\nstop\nstop\nstop\nstop\nend"})
        invalid(s);
    invalid(std::string("wait 3 \"abc\"\nkey x") + char(0));
    invalid(std::string(maxSource + 1, '#'));
    invalid("wait 10 \"choose\"\ntext \"" + std::string(129, 'X') + "\"");
    invalid("repeat 16\nwait 1 \"abc\"\nline \"" + std::string(80, 'a') + "\"\nend");
    std::string block = "repeat 16\nwait 5 \"abc\"\nkey space\nend\n";
    CHECK(compile(block + block).sends() == 32);
    invalid(block + block + block);
    CHECK(compile("repeat 16\nwait 5 \"abc\"\ntext \"" + std::string(64, 'Z') + "\"\nend").bytes() == 1024);
    std::cout << "PASS script grammar, preview, forward-only branches and response budgets\n";
}

static void branches() {
    BoardTest test;
    test.start("wait 10 \"Main Menu\" or \"File Areas\" goto files\ndelay 200\nkey f\nlabel files\nwait 5 "
               "\"File Areas\"\nline \"list\"\nstop");
    CHECK(!test.flow.begin(compile("stop"), test.now));
    test.receive("\x1b[31mMa");
    test.tick(750);
    test.receive("iN  Me\x1b[32mNu:");
    test.tick(399);
    CHECK(test.wire.empty());
    test.tick(1);
    CHECK(test.wire == "f");
    test.screen("File Areas:");
    test.tick(200);
    CHECK(test.wire == "flist\r" && test.state() == State::Done && !test.flow.active());
    BoardTest alt;
    alt.start("wait 5 \"Main Menu\" or \"File Areas\" goto files timeout done\nkey f\nlabel files\nwait 5 "
              "\"File Areas\"\ntext \"help\"\nlabel done\nstop");
    alt.screen("File Areas:");
    alt.tick(200);
    alt.tick();
    alt.tick(200);
    CHECK(alt.wire == "help" && alt.state() == State::Done);
    BoardTest timeout;
    timeout.start("wait 1 \"list\" timeout done\nkey x\nlabel done\nstop");
    timeout.tick(1000);
    CHECK(timeout.wire.empty() && timeout.state() == State::Done);
    BoardTest jump;
    jump.start("goto done\nwait 5 \"Main Menu\"\nkey f\nlabel done\nstop");
    jump.screen("Main Menu");
    jump.tick(300);
    CHECK(jump.state() == State::Done && jump.wire.empty());
    std::cout << "PASS decoded split prompt, alternate path, forward jump, lines and timeout\n";
}

static void stale() {
    BoardTest b;
    b.start("repeat 3\nwait 10 \"More?\" or \"finished\" goto done\nkey space\nend\nlabel done\nstop");
    b.screen("More?");
    b.tick(200);
    CHECK(b.wire == " ");
    b.tick(300);
    b.screen("More?");
    b.tick(300);
    CHECK(b.wire == " ");
    b.screen("");
    b.screen("More?");
    b.tick(200);
    CHECK(b.wire == "  ");
    b.screen("finished");
    b.tick(200);
    CHECK(b.wire == "  " && b.state() == State::Done);
    BoardTest hidden;
    hidden.start("wait 5 \"choose\"\nkey enter");
    hidden.screen("\x1b[30;40mchoose");
    hidden.tick(400);
    hidden.screen("\x1b[0mchoose\r\nInput:");
    hidden.tick(400);
    hidden.screen("rechoose");
    hidden.tick(400);
    hidden.screen("\x1b[?2026hchoose");
    hidden.tick(400);
    CHECK(hidden.wire.empty());
    hidden.receive("\x1b[?2026l");
    hidden.tick(100);
    hidden.terminal.feed("\r\x1b[2Kother");
    hidden.tick(110);
    CHECK(hidden.wire.empty());
    hidden.screen("choose\r\n");
    hidden.tick(200);
    CHECK(hidden.wire == "\r" && hidden.state() == State::Done);
    std::cout << "PASS finite pagination, stale prompts, concealment, synchronized updates and last-moment "
                 "changes\n";
}
static void controls() {
    BoardTest b;
    b.start("wait 2 \"choose\"\nkey up");
    b.screen("\x1b[?1hchoose");
    b.tick(180);
    b.flow.togglePause(b.now);
    b.tick(3000);
    CHECK(b.wire.empty() && b.flow.paused());
    b.flow.togglePause(b.now);
    b.tick();
    b.tick(100);
    CHECK(b.wire.empty());
    b.tick(100);
    CHECK(b.wire == "\x1bOA");
    b.start("wait 1 \"choose\"\nkey f2");
    b.tick();
    b.flow.abort();
    b.tick(300);
    CHECK(b.wire == "\x1bOA" && b.state() == State::Aborted);
    b.flow.reset();
    CHECK(b.flow.status().empty());
    b.start("wait 1 \"choose\"\nkey tab");
    b.tick();
    b.tick(300, false, true);
    CHECK(b.wire == "\x1bOA" && b.state() == State::Aborted);
    b.start("wait 1 \"choose\"\nkey enter");
    b.tick(1000);
    CHECK(b.state() == State::Timeout);
    b.start("wait 1 \"choose\"\nkey enter");
    b.flow.togglePause(b.now);
    b.tick(300000);
    CHECK(b.state() == State::Timeout);
    b.start("delay 9000");
    b.tick(600000);
    CHECK(b.state() == State::Timeout);
    b.start("wait 10 \"choose\"\nkey enter");
    b.screen("Choose password:");
    CHECK(b.state() == State::Sensitive && b.wire == "\x1bOA");
    b.start("wait 5 \"choose\"\nkey enter");
    b.screen("\x1b[>3uchoose");
    b.tick(250);
    CHECK(b.state() == State::Aborted && b.wire == "\x1bOA");
    std::cout << "PASS pause, cancel, hard deadlines, transfer block, Kitty mode and private prompt guard\n";
}
static void overlay() {
    BoardTest b;
    b.screen("choose");
    Frame frame;
    b.terminal.snapshot(frame);
    auto tile = std::make_shared<Image>();
    tile->cols = 1;
    tile->rows = 1;
    frame.images.push_back(tile);
    CHECK(relay::script::detail::input(frame).row < 0);
    tile->y = 3;
    CHECK(relay::script::detail::input(frame).matches("choose"));
    b.start("wait 2 \"choose\"\ndelay 200\nkey enter");
    b.tick();
    b.tick(250);
    b.receive(" password:");
    b.tick(300);
    CHECK(b.state() == State::Sensitive && b.wire.empty());
    b.start("wait 1 \"choose\" timeout later\nkey x\nlabel later\nwait 1 \"options\"\nkey f12");
    b.screen("other");
    b.tick(1000);
    b.screen("options");
    b.tick(200);
    CHECK(b.wire == "\x1b[24~" && b.state() == State::Done);
    std::cout << "PASS image occlusion, interrupted delay, alternate timeout response and function keys\n";
}
int main(int argc, char **argv) try {
    language();
    branches();
    stale();
    controls();
    overlay();
    if (argc > 1) {
        std::ifstream in(argv[1], std::ios::binary);
        CHECK(in.good());
        std::string source{std::istreambuf_iterator<char>(in), {}};
        auto sample = compile(source);
        CHECK(sample.sends() == 4);
        std::cout << "PASS bundled menu example\n";
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << "\n";
    return 1;
}
