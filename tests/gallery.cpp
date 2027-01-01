#include "../src/gallery.hpp"
#include <iostream>
#include <stdexcept>
#include <set>

using namespace relay::gallery;
static void check(bool pass, const char *message) {
    if (!pass)
        throw std::runtime_error(message);
}
static void decoding() {
    Art art;
    check(!parse("", art) && !parse(std::string(maxBytes + 1, '*'), art), "input bound");
    check(!parse(std::string(40000, '\f'), art), "redraw bound");
    check(parse("A\x1b[?25l\x1b_Gf=24,s=1,v=1;////\x1b\\\a\x1b[6n\x1b]8;;https://example.org\a"
                "B\x1bPq#1;2;100;0;0!12~\x1b\\C",
                art) &&
              art.stream == "ABC",
          "inert data");
    check(parse("\x1b[1;5;32;44m\xdb\x1b[3;8H\xc9\x1a", art) && !art.sauce, "plain ANSI");
    Player blocks(std::move(art));
    blocks.seek(3);
    blocks.seek(blocks.length());
    relay::Frame f;
    blocks.snapshot(f);
    check(f.cols == 80 && f.rows == 25 && !f.cursor && f.images.empty() && f.regions.empty(),
          "isolated frame");
    check(f.cells[0].ch == U'█' && f.cells[0].fg == 0x55ff55 && f.cells[0].bg == 0x5555ff, "iCE palette");
    check(f.cells[2 * 80 + 7].ch == U'╔' && f.cells[2 * 80 + 8].ch == U' ', "position and DOS EOF");
    blocks.seek(0);
    blocks.snapshot(f);
    check(f.cells[0].ch == U' ', "rewind");
    std::string lines;
    for (int i = 0; i < 100; ++i)
        lines += std::to_string(i) + "\n";
    check(parse(lines, art), "LF conversion");
    Player tall(std::move(art));
    tall.seek(tall.length());
    tall.snapshot(f, tall.history());
    check(tall.history() == 76 && f.cells[0].ch == '0' && f.cells[80].ch == '1', "history");
    std::string footer(128, '\0');
    footer.replace(0, 7, "SAUCE00");
    footer[94] = 1;
    footer[95] = 1;
    footer[96] = 40;
    footer[98] = 32;
    check(parse("abc" + footer, art) && art.sauce && art.cols == 40 && art.rows() == 32 &&
              art.stream == "abc",
          "SAUCE dimensions");
    footer[104] = 1;
    check(!parse("abc" + footer, art) && !parse(std::string(69, ' ') + footer, art), "missing COMNT");
    footer[104] = 0;
    footer[97] = 2;
    check(!parse("abc" + footer, art), "column cap");
    footer[97] = 0;
    footer[94] = 5;
    check(!parse("abc" + footer, art), "binary data type");
    footer[94] = 1;
    footer[90] = 8;
    check(!parse("abc" + footer, art), "declared size overflow");
    std::cout << "PASS ANSI and SAUCE parsing, iCE, history, inert controls and resource bounds\n";
}

static void sample() {
#ifdef _WIN32
    Path path; // Load the compiled sample, also in a standalone QA bundle.
    Art ignored;
    check(!readArt(L"\\\\server\\share\\test.ans", ignored) && !readArt(L"C:\\hidden.txt:art.ans", ignored) &&
              !readArt(L"file.ans", ignored),
          "nonlocal or ambiguous path");
#else
    Path path = "assets/Signal.ans";
    if (!std::filesystem::exists(path))
        path = "native/assets/Signal.ans";
#endif
    Art art;
    check(readArt(path, art), "bundled ANSI");
    check(art.sauce && art.ice && art.type == 2 && art.cols == 80 && art.lines == 25 &&
              art.title == "Signal" && art.author == "Relay" && art.group == "Nightline" &&
              art.font == "IBM VGA" && art.comments.find("\r\n") != std::string::npos,
          "bundled credits");
    Player p(std::move(art));
    relay::Frame finalFrame, replayed;
    p.seek(p.length());
    p.snapshot(finalFrame);
    check(!p.history(), "no spurious wrap");
    p.seek(0);
    for (size_t i = 0; i < p.length(); i += 7)
        p.seek(i);
    p.seek(p.length());
    p.snapshot(replayed);
    check(replayed.cells == finalFrame.cells, "incremental playback");
    p.seek(p.length() / 2);
    p.snapshot(replayed);
    check(replayed.cells != finalFrame.cells, "animated reveal");
    p.seek(p.length());
    p.snapshot(replayed);
    check(replayed.cells == finalFrame.cells, "replay determinism");
    std::vector<uint32_t> pixels;
    check(thumbnail(path, 160, 100, pixels) && pixels.size() == 16000, "thumbnail");
    std::set<uint32_t> distinct(pixels.begin(), pixels.end());
    check(*distinct.begin() == 0xff000000 && *distinct.rbegin() == 0xffffffff && distinct.size() > 25,
          "thumbnail colors");
    check(!thumbnail(path, 65535, 1, pixels) && pixels.empty(), "bounded output");
    std::cout << "PASS Signal.ans, SAUCE comments, deterministic animation, VGA preview\n";
}
#ifdef _WIN32
static void ui() {
    HWND h = relay::gallery::open(nullptr);
    check(h && IsWindowVisible(h), "visible gallery");
    auto text = [&](int item) {
        wchar_t buf[48]{};
        GetDlgItemTextW(h, item, buf, 48);
        return std::wstring(buf);
    };
    check(text(Play) == L"Pause", "auto play");
    SendMessageW(h, WM_COMMAND, Finish, 0);
    check(text(Play) == L"Replay", "finish");
    auto canvas = GetDlgItem(h, Canvas);
    UpdateWindow(canvas);
    RECT bounds{};
    GetClientRect(canvas, &bounds);
    check(bounds.right >= 80 && bounds.right * 5 == bounds.bottom * 8, "canvas aspect");
    SendMessageW(h, WM_KEYDOWN, VK_HOME, 0);
    check(text(Play) == L"Play", "rewind");
    SendMessageW(h, WM_COMMAND, Rate, 0);
    check(text(Rate) == L"57600 baud", "speed control");
    SendMessageW(h, WM_KEYDOWN, VK_SPACE, 0);
    auto timeout = GetTickCount64() + 6000;
    while (GetTickCount64() < timeout && text(Play) == L"Pause") {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(5);
    }
    check(text(Play) == L"Replay", "timeline reaches end");
    check(DestroyWindow(h) && !IsWindow(h), "gallery cleanup");
    std::cout << "PASS native gallery, renderer surface, keys, timed playback and teardown\n";
}
#endif
int main() {
    try {
        decoding();
        sample();
#ifdef _WIN32
        ui();
#endif
    } catch (const std::exception &e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
