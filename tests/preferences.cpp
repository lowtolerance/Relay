// Portable core checks plus a Win64 DPAPI and private dialog round trip.
#include <iostream>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <filesystem>
#include <fstream>
#include <shlobj.h>
#include <windows.h>
static std::wstring scratch;
static HRESULT isolated(HWND, int, HANDLE, DWORD, LPWSTR out) {
    if (scratch.empty() || scratch.size() >= MAX_PATH)
        return E_FAIL;
    std::copy(scratch.c_str(), scratch.c_str() + scratch.size() + 1, out);
    return S_OK;
}
#define SHGetFolderPathW isolated
#endif
#include "preferences.hpp"
#ifdef _WIN32
#undef SHGetFolderPathW
#endif
namespace p = relay::prefs;
namespace d = relay::prefs::detail;
static void expect(bool ok, const char *reason) {
    if (!ok)
        throw std::runtime_error(reason);
}
static void core() {
    std::array<unsigned, p::keyCount> used{};
    for (unsigned vk = 0; vk < 256; ++vk)
        for (unsigned mod = 0; mod < 16; ++mod) {
            int i = p::slot(vk, mod);
            if (i < 0)
                continue;
            expect(vk >= p::f1 && vk <= p::f1 + 11 && (mod == 0 || mod == 1 || mod == 2 || mod == 4) &&
                       !(mod == 2 && vk == p::f1 + 3),
                   "reserved shortcut");
            expect(i < p::keyCount && !used[i]++, "duplicate slot");
            std::wstring prefix = mod == 1 ? L"Shift+" : mod == 4 ? L"Ctrl+" : mod == 2 ? L"Alt+" : L"";
            expect(p::label(i) == prefix + L"F" + std::to_wstring(vk - p::f1 + 1), "key label");
        }
    expect(std::all_of(used.begin(), used.end(), [](auto n) { return n == 1; }), "all 47 slots");
    p::Profile profile;
    profile.shared[0] = {p::Text, "shared"};
    expect(!profile.resolve(p::f1, 0), "independent defaults");
    profile.useGlobal = true;
    expect(profile.resolve(p::f1, 0) == &profile.shared[0], "shared fallback");
    profile.local[0].action = p::Original;
    expect(!profile.resolve(p::f1, 0), "restore original over shared");
    profile.local[0] = {p::Text, "local"};
    expect(profile.resolve(p::f1, 0) == &profile.local[0], "local override");
    profile.local[0].text = "\x1b";
    expect(!profile.resolve(p::f1, 0), "reject malformed macro");
    expect(p::normalize(L"A\r\nB\rC\n") == "A\rB\rC\r", "canonical Enter");
    expect(p::normalize(p::editorText("Ab\r\r!")) == "Ab\r\r!", "macro round trip");
    for (auto bad : {L"\t", L"\x1b", L"\xff", L"\u202e", L"\x7f"})
        expect(!p::normalize(bad), "non-visible input");
    expect(!p::normalize(std::wstring(p::maxText + 1, L'A')), "overlong input");
    expect(p::Binding{p::Text, "\r"}.confirm() && p::Binding{p::Text, std::string(301, 'x')}.confirm() &&
               !p::Binding{p::Text, std::string(300, 'x')}.confirm(),
           "confirmation thresholds");
    expect(!p::Binding{p::Text, ""}.valid() && !p::Binding{p::Enter, "bad"}.valid() &&
               !p::Binding{p::Text, std::string("a\0b", 3)}.valid(),
           "payload type");
    for (int a = p::Enter; a < p::ActionCount; ++a)
        expect(!p::keyBytes(a, false, 0).empty() && !p::actionName(a).empty(), "key table");
    expect(p::keyBytes(p::Up, true, 0) == "\x1bOA" && p::keyBytes(p::Left, false, 0) == "\x1b[D" &&
               p::keyBytes(p::Up, false, 10) == "\x91" && p::keyBytes(p::Backspace, false, 4) == "\x14" &&
               p::keyBytes(p::Enter, false, 5) == "\x9b" && p::keyBytes(p::PgDown, false, 0) == "\x1b[6~" &&
               p::keyBytes(p::Function + 11, false, 0) == "\x1b[24~" &&
               p::keyBytes(p::Control + 23, false, 0) == "\x18",
           "terminal key sequences");
    p::Settings s;
    s.overrideStyle = s.sound = s.fm = s.vsync = s.useGlobal = true;
    s.bell = false;
    s.face = 5;
    s.effects = 7;
    s.local[0] = {p::Text, "Check \r\r"};
    s.local[46] = {p::Control + 25, {}};
    for (int rate : p::rates) {
        s.rate = rate;
        expect(d::decode(d::encode(s)) == s, "style round trip");
    }
    auto binary = d::encode(s);
    for (size_t n = 0; n < binary.size(); ++n)
        expect(!d::decode(std::string_view(binary).substr(0, n)), "truncated profile");
    expect(!d::decode(binary + "x"), "trailing bytes");
    for (int offset : {0, 4, 5, 6, 7, 8, 9, 10, 11}) {
        auto corrupt = binary;
        corrupt[offset] = char(255);
        expect(!d::decode(corrupt), "corrupt profile");
    }
    for (auto &b : s.local)
        b = {p::Text, std::string(p::maxText, 'X')};
    expect(d::decode(d::encode(s)) == s, "all slots full");
    s.rate = 1;
    expect(d::encode(s).empty(), "invalid baud");
    std::cout << "PASS 47 keyboard chords, board precedence, key encodings, macro limits and profile codec\n";
}
#ifdef _WIN32
namespace fs = std::filesystem;
using relay::Board;
static int stage = 0;
static ULONGLONG started = 0;
static void ui(bool ok, const char *reason) {
    if (ok)
        return;
    std::cerr << "Failed stage " << stage << "   " << reason << std::endl;
    ExitProcess(3);
}
static BOOL CALLBACK visit(HWND h, LPARAM found) {
    if (!IsWindowVisible(h) || !IsWindowEnabled(h))
        return TRUE;
    wchar_t title[128]{};
    GetWindowTextW(h, title, 128);
    if (!GetDlgItem(h, d::List) && std::wstring_view(title) != L"Confirm text macro")
        return TRUE;
    *reinterpret_cast<HWND *>(found) = h;
    return FALSE;
}
// Drive only this thread's modal windows. No simulated desktop input or hooks.
static VOID CALLBACK drive(HWND, UINT, UINT_PTR, DWORD) {
    ui(GetTickCount64() - started < 12000, "dialog timeout");
    HWND h{};
    EnumThreadWindows(GetCurrentThreadId(), visit, LPARAM(&h));
    if (!h)
        return;
    auto setAction = [&](int action) {
        SendDlgItemMessageW(h, d::ActionList, CB_SETCURSEL, action, 0);
        SendMessageW(h, WM_COMMAND, MAKEWPARAM(d::ActionList, CBN_SELCHANGE),
                     LPARAM(GetDlgItem(h, d::ActionList)));
    };
    auto select = [&](int key) {
        SendDlgItemMessageW(h, d::List, LB_SETCURSEL, key, 0);
        SendMessageW(h, WM_COMMAND, MAKEWPARAM(d::List, LBN_SELCHANGE), LPARAM(GetDlgItem(h, d::List)));
    };
    auto button = [&](int id) { SendDlgItemMessageW(h, id, BM_CLICK, 0, 0); };
    auto finish = [&](int command) {
        ++stage;
        PostMessageW(h, WM_COMMAND, command, 0);
    };
    wchar_t text[256]{};
    switch (stage) {
    case 0:
        ui(SendDlgItemMessageW(h, d::List, LB_GETCOUNT, 0, 0) == p::keyCount, "key count");
        ui(!IsWindowEnabled(GetDlgItem(h, d::FontList)) && !IsDlgButtonChecked(h, d::UseShared), "opt-in");
        button(d::Style);
        ui(IsWindowEnabled(GetDlgItem(h, d::FontList)), "style controls");
        SendDlgItemMessageW(h, d::FontList, CB_SETCURSEL, 4, 0);
        SendDlgItemMessageW(h, d::RateList, CB_SETCURSEL, 6, 0);
        for (int id : {d::Lines, d::Persistence, d::Bell, d::Sync, d::Sound, d::Fm})
            button(id);
        setAction(p::Text);
        ui(IsWindowEnabled(GetDlgItem(h, d::Macro)), "text enabled");
        SetDlgItemTextW(h, d::Macro, L"Directory\r\nQuit\r\n");
        select(1);
        setAction(p::Backspace);
        finish(d::EditShared);
        return;
    case 1:
        if (IsWindowVisible(GetDlgItem(h, d::EditShared)))
            return;
        setAction(p::Text);
        SetDlgItemTextW(h, d::Macro, L"Shared");
        select(2);
        setAction(p::Control + 1);
        finish(IDOK);
        return;
    case 2:
        if (!IsWindowVisible(GetDlgItem(h, d::EditShared)))
            return;
        button(d::UseShared);
        select(2);
        GetDlgItemTextW(h, d::Note, text, 256);
        ui(std::wstring_view(text).find(L"Ctrl+B") != std::wstring_view::npos, "shared preview");
        finish(IDOK);
        return;
    case 3:
    case 4:
        ui(GetDlgItem(h, IDNO) && GetDlgItem(h, IDYES), "macro confirmation");
        ui(LOWORD(SendMessageW(h, DM_GETDEFID, 0, 0)) == IDNO, "safe default");
        finish(stage == 3 ? IDNO : IDYES);
        return;
    case 5:
        GetDlgItemTextW(h, d::Macro, text, 256);
        ui(std::wstring_view(text) == L"Directory\r\nQuit\r\n", "editor round trip");
        button(d::Clear);
        button(d::Style);
        finish(IDCANCEL);
        return;
    default:
        ui(false, "unexpected dialog");
    }
}
struct Temp {
    Temp() {
        wchar_t base[MAX_PATH]{};
        auto n = GetTempPathW(MAX_PATH, base);
        expect(n && n < MAX_PATH, "temp path");
        scratch = std::wstring(base) + L"Relay-prefs-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                  std::to_wstring(GetTickCount64());
        expect(fs::create_directory(scratch), "new temporary directory");
    }
    ~Temp() {
        std::error_code ec;
        fs::remove_all(scratch, ec);
    }
};
static void windows() {
    Temp temp;
    Board b;
    b.host = L"test.invalid";
    b.user = L"Operator";
    expect(relay::ini().starts_with(scratch + L"\\"), "isolated settings");
    started = GetTickCount64();
    auto timer = SetTimer(nullptr, 0, 50, drive);
    expect(timer != 0, "dialog timer");
    expect(p::edit(nullptr, b) && stage == 3, "dialog save");
    auto loaded = p::load(b);
    expect(loaded.overrideStyle && loaded.rate == 28800 && loaded.effects == 5 && loaded.face == 4 &&
               loaded.sound && loaded.fm && !loaded.bell && loaded.vsync && loaded.useGlobal,
           "style saved");
    auto key = [&](unsigned vk, bool repeat = false) {
        return p::invoke(nullptr, loaded, b, vk, 0, repeat, false);
    };
    expect(key(VK_F1, true) == "" && stage == 3, "suppress auto-repeat without prompt");
    expect(key(VK_F1) == "" && stage == 4, "rejected multiline");
    expect(key(VK_F1) == "Directory\rQuit\r" && stage == 5, "accepted multiline, local priority");
    expect(key(VK_F2) == "\b" && key(VK_F3) == "\x02" && !key(VK_F4), "single keys and shared fallback");
    expect(!p::edit(nullptr, b) && stage == 6 && p::load(b) == loaded, "cancel edits");
    KillTimer(nullptr, timer);
    std::cout << "PASS Win32 dialogs, per-board display, shared editor, macro confirmation and cancel\n";
    d::Store own{d::identity(b)};
    std::ifstream f(fs::path(own.path), std::ios::binary);
    std::string data((std::istreambuf_iterator<char>(f)), {});
    f.close();
    expect(!data.empty() && data.find("Directory") == data.npos, "encrypted preferences");
    Board alt = b;
    alt.host = L"TEST.INVALID";
    expect(p::load(alt) == loaded, "case insensitive host");
    alt.user = L"operator";
    expect(!p::load(alt).overrideStyle && !p::load(alt).useGlobal, "separate usernames");
    d::Store second{d::identity(alt)};
    expect(CopyFileW(own.path.c_str(), second.path.c_str(), TRUE) && !second.read(), "DPAPI board isolation");
    expect(p::forget(alt) && p::forget(alt), "idempotent forget");
    alt = b;
    alt.ssh = false;
    alt.user.clear();
    expect(!p::load(alt).overrideStyle, "separate protocols");
    alt.ws = 2;
    alt.host += L"/bbs";
    Board other = alt;
    other.host += L"2";
    expect(d::identity(alt) != d::identity(other), "route-bound");
    auto invalid = loaded;
    invalid.rate = 65000;
    expect(!p::save(b, invalid) && p::load(b) == loaded, "failed save preserves settings");
    p::Settings full;
    for (auto &binding : full.local)
        binding = {p::Text, std::string(p::maxText, 'A')};
    expect(p::save(b, full) && p::load(b) == full, "maximum profile");
    {
        std::ofstream broken(fs::path(own.path), std::ios::binary);
        broken << "broken";
    }
    expect(!own.read() && p::load(b) == p::Settings{}, "corrupt DPAPI disabled");
    const auto shared = d::Store(d::common).read();
    expect(p::forget(b) && !fs::exists(own.path) && shared && shared->local[0].text == "Shared",
           "board erase keeps shared shortcuts");
    expect(d::Store(d::common).erase(), "clear shared map");
    d::Store art{d::identity(b), L"art-"}, preview{d::identity(b), L"preview-"};
    std::string image(300 * 1024, '\0');
    image[8] = char(255);
    expect(!art.readBytes() && art.writeBytes(image) && art.readBytes() == image && !art.read(),
           "large binary record and preference cap");
    expect(!art.writeBytes(std::string(d::Store::maxPayload + 1, 'A')) && art.readBytes() == image,
           "oversized record preserves previous bytes");
    expect(CopyFileW(art.path.c_str(), preview.path.c_str(), TRUE) && !preview.readBytes(),
           "separate DPAPI contexts");
    expect(d::Store(d::identity(b), L"../").path.empty() && art.erase() && preview.erase(),
           "safe file prefixes");
    std::cout << "PASS DPAPI at rest, board isolation, invalid writes, corrupt file and deletion\n";
}
#endif
int main() try {
    core();
#ifdef _WIN32
    windows();
#endif
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
