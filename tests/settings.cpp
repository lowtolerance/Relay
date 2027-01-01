// Portable workspace policy tests. Redirect Windows profile reads and writes
// to a fresh test folder, including initialization of the first settings tab.
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
static HRESULT testProfile(HWND, int, HANDLE, DWORD, LPWSTR out) {
    auto n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW testProfile
#endif
#include "settings.hpp"
#ifdef _WIN32
#undef SHGetFolderPathW
#endif
namespace s = relay::settings;
static void check(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}
int main() try {
    s::Profile fallback;
    for (int theme = 0; theme < 6; ++theme)
        for (int accent = 0; accent <= 8; ++accent)
            for (int motion = 0; motion <= 2; ++motion)
                for (auto speed : s::durations)
                    for (bool show : {true, false}) {
                        s::Profile p{theme, accent, motion, speed, show, accent == 8 ? 0x3debe8 : -1};
                        check(s::Profile::decode(p.encode(), fallback) == p, "profile codec");
                    }
    for (auto record : {L"", L"0 2 0 1 180 1 -1", L"1 3 8 0 110 1 -1", L"1 6 1 2 180 1 -1",
                        L"1 0 10 0 110 1 -1", L"1 4 3 1 -10 0 -1", L"1 2 0 1 180 3 -1",
                        L"1 5 0 1 180 0 -2", L"1 2 0 1 180 1 16777216", L"1 1 0 0 110 1 -1 junk",
                        L"1 5 8 2 110 1", L"1 3 0 999 110 1 -1"})
        check(s::Profile::decode(record, fallback) == fallback, "invalid profile");
    check(s::parseColor("caFE00") == 0xcafe00 && s::parseColor("000000") == 0 &&
              s::parseColor("FFFFFF") == 0xffffff && s::parseColor("red") < 0 &&
              s::parseColor("00GG22") < 0 && s::parseColor("#aabbcc") < 0, "RGB format");
    std::cout << "PASS 1296 workspace profiles, malformed records and custom colors\n";

    s::Center first, other;
    first.json(true);
    other.json(true);
    auto before = first.current(false);
    first.choose(522);
    first.choose(533);
    first.choose(542);
    first.choose(553);
    first.choose(504);
    check(first.current(true) == s::Profile{2, 3, 2, 360, !before.skyline, before.custom}, "preview");
    check(first.dirty() && first.current(false) == before && other.current(true) == before, "isolated draft");
    first.choose(538);
    first.digit(0);
    first.choose(560);
    check(first.editing && first.save() == s::SaveResult::failed, "incomplete hex cannot save");
    first.choose(561);
    check(!first.editing && first.current(true).accent == 3, "cancel hex");
    first.choose(538);
    for (int value : {0, 1, 10, 11, 12, 13, 99, 15})
        first.digit(value);
    check(first.current(true).custom == 0x01abcd && first.draft.accent == 3, "preview RGB");
    first.choose(560);
    check(!first.editing && first.draft.accent == 8 && first.draft.custom == 0x01abcd, "accept RGB");
    other.choose(525);
    check(first.save() == s::SaveResult::ok && first.applied && !first.dirty(), "save");
    check(other.stale() && other.save() == s::SaveResult::conflict, "stale edit guard");
    other.json(false);
    check(other.current(false) == first.draft, "new profile visible across tabs");
    other.json(true);
    check(other.draft == first.draft && !other.editing && !other.dirty(), "reopen");
    other.choose(511);
    check(other.current(true) == s::defaults() && other.current(false) == first.draft, "preview reset");
    other.json(false);
    check(other.current(true) == first.draft, "cancel reset");
    other.json(true);
    other.move(999999);
    check(other.row == 4, "move end");
    other.move(-999999);
    check(other.row == 0, "move home");
    for (int row = 0; row < 5; ++row) {
        other.row = row;
        other.change(1);
        other.change(-1);
        check(other.draft == first.draft, "reverse cycle");
    }
#ifdef _WIN32
    check(s::load() == first.draft &&
              relay::readConfig(L"Workspace", L"Appearance") == first.draft.encode(), "INI round trip");
    std::cout << "PASS isolated Windows profile write and reload\n";
#endif
    other.choose(511);
    check(other.save() == s::SaveResult::ok && s::shared() == s::defaults(), "save reset");
    std::cout << "PASS preview, cancel, save, stale edits, reset, navigation and RGB input\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL settings " << e.what() << "\n";
    return 1;
}
