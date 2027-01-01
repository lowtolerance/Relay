#pragma once
#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#ifdef _WIN32
#include "desktop.hpp"
#include <dpapi.h>
#include <wincrypt.h>
#endif

namespace relay::prefs {
inline constexpr const wchar_t *faces[]{L"Automatic",
                                        L"System",
                                        L"VGA 8\xD7"
                                        L"16",
                                        L"EGA 8\xD7"
                                        L"14",
                                        L"Commodore 64",
                                        L"Amiga Topaz",
                                        L"Atari ST"};
inline constexpr int rates[]{0, 300, 1200, 2400, 9600, 14400, 28800, 57600, 115200};
constexpr int keyCount = 47, maxText = 512;
constexpr int f1 = 0x70; // Win32 VK_F1
// The disk format has slots only for these keys. No malformed file or
// downloaded directory entry can bind Relay commands or character input.
constexpr int slot(unsigned vk, unsigned mod) {
    if (vk < f1 || vk >= f1 + 12)
        return -1;
    const int n = int(vk) - f1;
    switch (mod) {
    case 0:
        return n;
    case 1:
        return 12 + n;
    case 4:
        return 24 + n;
    case 2:
        return n == 3 ? -1 : 36 + n - (n > 3); // Alt+F4
    default:
        return -1;
    }
}
inline std::wstring label(int i) {
    constexpr const wchar_t *prefix[]{L"", L"Shift+", L"Ctrl+", L"Alt+"};
    return std::wstring(prefix[i / 12]) + L"F" + std::to_wstring(i % 12 + 1 + (i >= 39));
}
// Persisted action codes. Never evaluate escape sequences or interpolate values.
enum Action : int {
    Inherit,
    Text,
    Original,
    Ignore,
    Enter,
    Escape,
    Tab,
    BackTab,
    Backspace,
    Rubout,
    Up,
    Down,
    Right,
    Left,
    Home,
    End,
    Insert,
    DeleteKey,
    PgUp,
    PgDown,
    Function,
    Control = Function + 12,
    ActionCount = Control + 26
};
inline std::wstring actionName(int action) {
    constexpr const wchar_t *names[]{
        L"Default", L"Text macro", L"Original key", L"Ignore key",     L"Enter",
        L"Escape",  L"Tab",        L"Shift+Tab",    L"Backspace (BS)", L"Backspace (DEL)",
        L"Up",      L"Down",       L"Right",        L"Left",           L"Home",
        L"End",     L"Insert",     L"Delete",       L"Page Up",        L"Page Down"};
    static_assert(std::size(names) == Function);
    if (action >= Control)
        return std::wstring(L"Ctrl+") + wchar_t('A' + action - Control);
    if (action >= Function)
        return L"F" + std::to_wstring(1 + action - Function);
    return names[action];
}
struct Binding {
    int action = Inherit;
    std::string text;
    bool operator==(const Binding &) const = default;
    bool valid() const {
        if (action != Text)
            return action >= Inherit && action < ActionCount && text.empty();
        return !text.empty() && text.size() <= maxText &&
               std::all_of(text.begin(), text.end(),
                           [](unsigned char c) { return c == '\r' || (c >= 32 && c < 127); });
    }
    bool confirm() const { return action == Text && (text.size() > 300 || text.find('\r') != text.npos); }
};
inline std::optional<std::string> normalize(std::wstring_view raw) {
    std::string value;
    for (size_t i = 0; i < raw.size(); ++i) {
        wchar_t c = raw[i];
        if (c == '\r' && i + 1 < raw.size() && raw[i + 1] == '\n')
            ++i;
        if (c == '\r' || c == '\n')
            value += '\r';
        else if (c >= 32 && c < 127)
            value += char(c);
        else
            return {};
        if (value.size() > maxText)
            return {};
    }
    return value;
}
inline std::wstring editorText(std::string_view input) {
    std::wstring out;
    for (char c : input) {
        out += c;
        if (c == '\r')
            out += L'\n';
    }
    return out;
}
using Map = std::array<Binding, keyCount>;
struct Settings {
    bool overrideStyle = false;
    int face = 0, rate = 0;
    unsigned effects = 0;
    bool sound = false, fm = false, bell = true, vsync = false, useGlobal = false;
    Map local{};
    bool operator==(const Settings &) const = default;
    bool valid() const {
        return unsigned(face) < std::size(faces) && effects < 8 &&
               std::find(std::begin(rates), std::end(rates), rate) != std::end(rates) &&
               std::all_of(local.begin(), local.end(), [](auto &b) { return b.valid(); });
    }
};
struct Profile : Settings {
    Map shared{};
    const Binding *resolve(unsigned vk, unsigned mod) const {
        const int i = slot(vk, mod);
        if (i < 0)
            return nullptr;
        const auto &b = (useGlobal && local[i].action == Inherit) ? shared[i] : local[i];
        return b.action == Inherit || b.action == Original || !b.valid() ? nullptr : &b;
    }
};
// These are named, unmodified terminal keys. The caller bypasses dispatch
// entirely during Kitty keyboard reporting to preserve press/release pairs.
inline std::string keyBytes(int action, bool appCursor, int profile) {
    bool pet = profile == 4 || profile == 10, atari = profile == 5;
    if (action >= Control && action < ActionCount)
        return std::string(1, char(action - Control + 1));
    if (action >= Function && action < Control) {
        int n = action - Function;
        if (n < 4)
            return std::string("\x1bO") + char('P' + n);
        constexpr int id[]{15, 17, 18, 19, 20, 21, 23, 24};
        return "\x1b[" + std::to_string(id[n - 4]) + "~";
    }
    if (action >= Up && action <= End) {
        if ((pet || atari) && action <= Home) {
            constexpr unsigned char codes[][5]{{145, 17, 29, 157, 19}, {28, 29, 31, 30, 125}};
            return std::string(1, char(codes[atari][action - Up]));
        }
        return std::string(appCursor ? "\x1bO" : "\x1b[") + "ABCDHF"[action - Up];
    }
    if (action >= Insert && action <= PgDown)
        return std::string("\x1b[") + "2356"[action - Insert] + "~";
    switch (action) {
    case Enter:
        return atari ? "\x9b" : "\r";
    case Escape:
        return "\x1b";
    case Tab:
        return "\t";
    case BackTab:
        return "\x1b[Z";
    case Backspace:
        return pet ? "\x14" : atari ? "\x7e" : "\b";
    case Rubout:
        return "\x7f";
    default:
        return {};
    }
}
namespace detail {
// Bounded, versioned binary payload. The shared map uses its own file and
// DPAPI context. Board settings never contain copies of shared text.
inline std::string encode(const Settings &p) {
    if (!p.valid())
        return {};
    std::string s = "RPF1";
    s += char(p.overrideStyle | (p.sound << 1) | (p.fm << 2) | (p.bell << 3) | (p.vsync << 4) |
              (p.useGlobal << 5));
    s += char(p.face);
    s += char(p.effects);
    s += char(std::find(std::begin(rates), std::end(rates), p.rate) - std::begin(rates));
    for (auto &b : p.local) {
        s += char(b.action);
        if (b.action != Text)
            continue;
        s += char(b.text.size() & 255);
        s += char(b.text.size() >> 8);
        s += b.text;
    }
    return s;
}
inline std::optional<Settings> decode(std::string_view s) {
    if (s.size() < 8 || s.substr(0, 4) != "RPF1")
        return {};
    unsigned flags = (unsigned char)s[4], speed = (unsigned char)s[7];
    if (flags >= 64 || speed >= std::size(rates))
        return {};
    Settings p;
    p.overrideStyle = flags & 1;
    p.sound = flags & 2;
    p.fm = flags & 4;
    p.bell = flags & 8;
    p.vsync = flags & 16;
    p.useGlobal = flags & 32;
    p.face = (unsigned char)s[5];
    p.effects = (unsigned char)s[6];
    p.rate = rates[speed];
    s.remove_prefix(8);
    for (auto &b : p.local) {
        if (s.empty())
            return {};
        b.action = (unsigned char)s[0];
        s.remove_prefix(1);
        if (b.action != Text)
            continue;
        if (s.size() < 2)
            return {};
        auto n = size_t((unsigned char)s[0]) + 256u * (unsigned char)s[1];
        s.remove_prefix(2);
        if (!n || n > s.size() || n > maxText)
            return {};
        b.text = s.substr(0, n);
        s.remove_prefix(n);
    }
    if (!s.empty() || !p.valid())
        return {};
    return p;
}
} // namespace detail
#ifdef _WIN32
namespace detail {
static_assert(f1 == VK_F1);
inline std::wstring identity(const Board &board) {
    if (!board.valid())
        return {};
    auto key = board.infoKey();
    for (auto &c : key)
        if (c >= L'A' && c <= L'Z')
            c += 32;
    return L"Relay/preferences/v1/board/" + key;
}
inline constexpr wchar_t common[] = L"Relay/preferences/v1/shared";
struct Blob {
    DATA_BLOB data{};
    ~Blob() {
        if (data.pbData) {
            SecureZeroMemory(data.pbData, data.cbData);
            LocalFree(data.pbData);
        }
    }
};
struct File {
    HANDLE h;
    ~File() {
        if (h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
    }
};
struct Store {
    static constexpr DWORD maxPayload = 384 * 1024;
    static constexpr DWORD maxEncrypted = maxPayload + 4096;
    static constexpr DWORD maxPreferences = 32768;
    std::wstring id, path;
    explicit Store(std::wstring key, std::wstring prefix = L"preferences-") {
        if (key.empty() || key.size() > 4096 || prefix.empty() || prefix.size() > 32 ||
            prefix.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-") != prefix.npos ||
            ini().empty())
            return;
        id = prefix + L"/" + key;
        BYTE digest[32]{};
        DWORD n = sizeof digest;
        if (!CryptHashCertificate2(L"SHA256", 0, nullptr, entropy().pbData, entropy().cbData, digest, &n) ||
            n != sizeof digest)
            return;
        path = ini().substr(0, ini().find_last_of(L"\\/") + 1) + prefix;
        for (auto c : digest) {
            path += L"0123456789abcdef"[c >> 4];
            path += L"0123456789abcdef"[c & 15];
        }
        path += L".dpapi";
    }
    DATA_BLOB entropy() { return {DWORD(id.size() * sizeof(wchar_t)), reinterpret_cast<BYTE *>(id.data())}; }
    bool erase() const {
        if (path.empty())
            return false;
        auto attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
            return GetLastError() == ERROR_FILE_NOT_FOUND;
        if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
        return DeleteFileW(path.c_str()) != FALSE;
    }
    std::optional<std::string> readBytes() {
        bool missing = false;
        return decrypt(maxEncrypted, missing);
    }
    bool writeBytes(std::string packed) { return encrypt(packed, maxEncrypted); }
    std::optional<Settings> read() {
        bool missing = false;
        auto packed = decrypt(maxPreferences, missing);
        if (missing)
            return Settings{};
        if (!packed)
            return {};
        auto result = decode(*packed);
        SecureZeroMemory(packed->data(), packed->size());
        return result;
    }
    bool write(const Settings &p) {
        if (path.empty() || !p.valid())
            return false;
        if (p == Settings{})
            return erase();
        auto packed = encode(p);
        return encrypt(packed, maxPreferences);
    }

  private:
    std::optional<std::string> decrypt(DWORD limit, bool &missing) {
        if (path.empty())
            return {};
        File f{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
        if (f.h == INVALID_HANDLE_VALUE) {
            missing = GetLastError() == ERROR_FILE_NOT_FOUND;
            return {};
        }
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(f.h, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            info.nFileSizeHigh || !info.nFileSizeLow || info.nFileSizeLow > limit)
            return {};
        std::vector<BYTE> buf(info.nFileSizeLow);
        DWORD n = 0;
        if (!ReadFile(f.h, buf.data(), DWORD(buf.size()), &n, nullptr) || n != buf.size())
            return {};
        DATA_BLOB in{n, buf.data()}, bind = entropy();
        Blob clear;
        if (!CryptUnprotectData(&in, nullptr, &bind, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear.data))
            return {};
        if (!clear.data.cbData || clear.data.cbData > maxPayload)
            return {};
        return std::string(reinterpret_cast<char *>(clear.data.pbData), clear.data.cbData);
    }
    bool encrypt(std::string &packed, DWORD limit) {
        if (path.empty() || packed.empty() || packed.size() > maxPayload)
            return false;
        DATA_BLOB raw{DWORD(packed.size()), reinterpret_cast<BYTE *>(packed.data())}, bind = entropy();
        Blob blob;
        BOOL ok = CryptProtectData(&raw, L"Relay local data", &bind, nullptr, nullptr,
                                   CRYPTPROTECT_UI_FORBIDDEN, &blob.data);
        SecureZeroMemory(packed.data(), packed.size());
        if (!ok || blob.data.cbData > limit)
            return false;
        auto tmp = path + L"." + std::to_wstring(GetCurrentProcessId()) + L"-" +
                   std::to_wstring(GetCurrentThreadId()) + L"-" + std::to_wstring(GetTickCount64());
        {
            File f{CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL,
                               nullptr)};
            if (f.h == INVALID_HANDLE_VALUE)
                return false;
            DWORD n = 0;
            ok = WriteFile(f.h, blob.data.pbData, blob.data.cbData, &n, nullptr) && n == blob.data.cbData &&
                 FlushFileBuffers(f.h);
        }
        if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        DeleteFileW(tmp.c_str());
        return false;
    }
};
} // namespace detail
inline Profile load(const Board &b) {
    Profile p;
    if (auto saved = detail::Store(detail::identity(b)).read()) {
        static_cast<Settings &>(p) = std::move(*saved);
        if (p.useGlobal)
            if (auto shared = detail::Store(detail::common).read())
                p.shared = std::move(shared->local);
    }
    return p;
}
inline bool save(const Board &b, const Settings &p) { return detail::Store(detail::identity(b)).write(p); }
inline bool forget(const Board &b) { return detail::Store(detail::identity(b)).erase(); }
inline std::optional<std::string> invoke(HWND owner, const Profile &profile, const Board &board, WPARAM vk,
                                         unsigned mod, bool repeat, bool appCursor) {
    auto *b = profile.resolve(unsigned(vk), mod);
    if (!b)
        return {};
    if (repeat)
        return std::string{};
    if (b->action != Text)
        return keyBytes(b->action, appCursor, board.profile);
    auto payload = encodeInput(std::wstring(b->text.begin(), b->text.end()), board.profile);
    if (b->confirm()) {
        int count = int(std::count(b->text.begin(), b->text.end(), '\r'));
        std::wstring question = L"Send " + std::to_wstring(b->text.size()) + L" characters, including " +
                                std::to_wstring(count) + L" Enter keystrokes, to " + board.display() + L"?";
        if (board.cleartext())
            question += L"\nThis connection is unencrypted.";
        if (MessageBoxW(owner, question.c_str(), L"Confirm text macro",
                        MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
            return std::string{};
    }
    return payload;
}
namespace detail {
enum Widget {
    Panel = 900,
    Address,
    List,
    ActionList,
    Macro,
    Note,
    Clear,
    EditShared,
    UseShared,
    Style,
    FontList,
    RateList,
    Lines,
    Bloom,
    Persistence,
    Bell,
    Sound,
    Fm,
    Sync,
    StyleFrame,
    FontLabel,
    RateLabel,
    MacroLabel,
    PriorityLabel
};
struct Editor {
    const Board &board;
    bool global = false;
    Settings settings{};
    Map shared{};
    HWND d{};
    int index = 0;
    bool syncing = false, changedShared = false;
    bool check(int id) const { return IsDlgButtonChecked(d, id) == BST_CHECKED; }
    void tick(int id, bool on) const { CheckDlgButton(d, id, on ? BST_CHECKED : BST_UNCHECKED); }
    void enable(int id, bool on) const { EnableWindow(GetDlgItem(d, id), on); }
    void set(int id, const std::wstring &text) const { SetDlgItemTextW(d, id, text.c_str()); }
    int choice(int id) const { return int(SendDlgItemMessageW(d, id, CB_GETCURSEL, 0, 0)); }
    void combo(int id, const std::wstring &value, bool selected) const {
        auto n = SendDlgItemMessageW(d, id, CB_ADDSTRING, 0, LPARAM(value.c_str()));
        if (selected)
            SendDlgItemMessageW(d, id, CB_SETCURSEL, n, 0);
    }
    void alert(const wchar_t *text) const {
        MessageBoxW(d, text, L"Relay preferences", MB_OK | MB_ICONWARNING);
    }
    void enableStyle() const {
        for (int i = FontList; i <= Sync; ++i)
            enable(i, check(Style));
    }
    void showNote() const {
        int action = choice(ActionList);
        bool macro = action == Text;
        enable(Macro, macro);
        enable(MacroLabel, macro);
        enable(Clear, action != Inherit);
        if (macro) {
            set(Note, L"Use printable ASCII and line breaks (up to 512 characters). Relay asks before sending "
                      L"Enter or over 300 characters.");
        } else if (action == Original) {
            set(Note, L"Send the original key even when a shared shortcut is assigned.");
        } else if (action == Ignore) {
            set(Note, L"Do nothing when you press this shortcut.");
        } else if (action == Inherit && !global && check(UseShared) && shared[index].action != Inherit) {
            set(Note, L"Uses the shared shortcut    /    " + actionName(shared[index].action));
        } else if (action == Inherit) {
            set(Note, L"Relay sends the normal key. Choose a replacement key or a text macro above.");
        } else {
            set(Note, L"Send the selected key once per press. The shortcut's modifiers are not sent.");
        }
    }
    void select() {
        syncing = true;
        auto &b = settings.local[index];
        SendDlgItemMessageW(d, List, LB_SETCURSEL, index, 0);
        SendDlgItemMessageW(d, ActionList, CB_SETCURSEL, b.action, 0);
        set(Macro, editorText(b.text));
        showNote();
        syncing = false;
    }
    std::wstring row(int i, int action) const {
        auto value = label(i);
        if (action != Inherit)
            value += L"     " + actionName(action);
        else if (!global && check(UseShared) && shared[i].action != Inherit)
            value += L"     (shared)";
        return value;
    }
    void refresh(bool all) {
        syncing = true;
        auto oldTop = SendDlgItemMessageW(d, List, LB_GETTOPINDEX, 0, 0);
        if (all) {
            SendDlgItemMessageW(d, List, LB_RESETCONTENT, 0, 0);
            for (int i = 0; i < keyCount; ++i) {
                int action = i == index ? choice(ActionList) : settings.local[i].action;
                auto item = row(i, action);
                SendDlgItemMessageW(d, List, LB_ADDSTRING, 0, LPARAM(item.c_str()));
            }
        } else {
            auto item = row(index, choice(ActionList));
            SendDlgItemMessageW(d, List, LB_DELETESTRING, index, 0);
            SendDlgItemMessageW(d, List, LB_INSERTSTRING, index, LPARAM(item.c_str()));
        }
        SendDlgItemMessageW(d, List, LB_SETCURSEL, index, 0);
        SendDlgItemMessageW(d, List, LB_SETTOPINDEX, oldTop, 0);
        syncing = false;
        showNote();
    }
    bool capture() {
        Binding b{choice(ActionList), {}};
        if (b.action == Text) {
            wchar_t text[2 * maxText + 2]{};
            GetDlgItemTextW(d, Macro, text, int(std::size(text)));
            if (auto t = normalize(text))
                b.text = std::move(*t);
        }
        if (!b.valid()) {
            SendDlgItemMessageW(d, List, LB_SETCURSEL, index, 0);
            alert(L"Enter 1 to 512 printable ASCII characters or line breaks. To remove a mapping, choose "
                  L"Clear key.");
            SetFocus(GetDlgItem(d, Macro));
            return false;
        }
        settings.local[index] = std::move(b);
        return true;
    }
    void init() {
        SendDlgItemMessageW(d, Macro, EM_SETLIMITTEXT, 2 * maxText + 1, 0);
        if (global) {
            SetWindowTextW(d, L"Relay   /   Shared shortcuts");
            set(Address, L"Save updates every board that uses shared shortcuts. Board keys take priority.");
            for (int id = EditShared; id <= RateLabel; ++id)
                ShowWindow(GetDlgItem(d, id), SW_HIDE);
            ShowWindow(GetDlgItem(d, PriorityLabel), SW_HIDE);
            RECT delta{0, 0, 0, 122}, r{};
            MapDialogRect(d, &delta);
            for (int id : {IDOK, IDCANCEL}) {
                HWND button = GetDlgItem(d, id);
                GetWindowRect(button, &r);
                MapWindowPoints(nullptr, d, reinterpret_cast<POINT *>(&r), 2);
                SetWindowPos(button, nullptr, r.left, r.top - delta.bottom, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
            }
            GetWindowRect(d, &r);
            SetWindowPos(d, nullptr, r.left, r.top + delta.bottom / 2, r.right - r.left,
                         r.bottom - r.top - delta.bottom, SWP_NOZORDER);
        } else {
            set(Address, board.display());
            if (auto stored = Store(common).read())
                shared = std::move(stored->local);
            auto &s = settings;
            if (!s.overrideStyle) {
                s.face = std::clamp(_wtoi(readConfig(L"Display", L"Face").c_str()), 0, 6);
                s.effects = unsigned(_wtoi(readConfig(L"Display", L"CRT").c_str())) & 7;
                s.sound = readConfig(L"Sound", L"Enabled") == L"1";
                s.fm = readConfig(L"Sound", L"FM") == L"1";
            }
            tick(UseShared, s.useGlobal);
            tick(Style, s.overrideStyle);
            for (int i = 0; i < int(std::size(faces)); ++i)
                combo(FontList, faces[i], s.face == i);
            for (auto rate : rates)
                combo(RateList, rate ? std::to_wstring(rate) : L"Unlimited", s.rate == rate);
            tick(Lines, s.effects & 1);
            tick(Bloom, s.effects & 2);
            tick(Persistence, s.effects & 4);
            tick(Bell, s.bell);
            tick(Sound, s.sound);
            tick(Fm, s.fm);
            tick(Sync, s.vsync);
            enableStyle();
        }
        for (int i = 0; i < ActionCount; ++i)
            combo(ActionList, actionName(i), i == settings.local[0].action);
        refresh(true);
        select();
    }
    bool submit() {
        if (!capture())
            return false;
        Settings s;
        if (!global) {
            s.useGlobal = check(UseShared);
            if (check(Style)) {
                s.overrideStyle = true;
                s.face = choice(FontList);
                if (unsigned(choice(RateList)) >= std::size(rates))
                    return false;
                s.rate = rates[choice(RateList)];
                s.effects = check(Lines) | (check(Bloom) << 1) | (check(Persistence) << 2);
                s.bell = check(Bell);
                s.sound = check(Sound);
                s.fm = check(Fm);
                s.vsync = check(Sync);
            }
        }
        s.local = settings.local;
        if (!Store(global ? common : identity(board)).write(s)) {
            alert(L"Could not save these preferences under your Windows login. Your previous settings are "
                  L"unchanged.");
            return false;
        }
        return true;
    }
    static INT_PTR CALLBACK proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(hwnd, DWLP_USER, l);
            auto &e = *reinterpret_cast<Editor *>(l);
            e.d = hwnd;
            e.init();
            return TRUE;
        }
        auto e = reinterpret_cast<Editor *>(GetWindowLongPtrW(hwnd, DWLP_USER));
        if (!e || msg != WM_COMMAND || e->syncing)
            return FALSE;
        switch (LOWORD(w)) {
        case IDCANCEL:
            EndDialog(hwnd, IDCANCEL);
            break;
        case IDOK:
            if (e->submit())
                EndDialog(hwnd, IDOK);
            break;
        case Style:
            e->enableStyle();
            break;
        case UseShared:
            e->refresh(true);
            break;
        case EditShared:
            if (!e->global && Editor{e->board, true}.open(hwnd)) {
                e->changedShared = true;
                if (auto s = Store(common).read())
                    e->shared = std::move(s->local);
                e->refresh(true);
            }
            break;
        case Clear:
            e->settings.local[e->index] = {};
            e->select();
            e->refresh(false);
            break;
        case List:
            if (HIWORD(w) == LBN_SELCHANGE) {
                int next = int(SendDlgItemMessageW(hwnd, List, LB_GETCURSEL, 0, 0));
                if (next >= 0 && next < keyCount && next != e->index && e->capture()) {
                    e->index = next;
                    e->select();
                }
            }
            break;
        case ActionList:
            if (HIWORD(w) == CBN_SELCHANGE)
                e->refresh(false);
            break;
        default:
            return FALSE;
        }
        return TRUE;
    }
    bool open(HWND owner) {
        if (!board.valid())
            return false;
        auto saved = Store(global ? common : identity(board)).read();
        if (saved)
            settings = std::move(*saved);
        else if (MessageBoxW(owner,
                             L"Relay could not read these preferences. Start with defaults? Saving will "
                             L"replace the unreadable settings.",
                             L"Relay preferences", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES)
            return false;
        auto answer =
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(Panel), owner, proc, LPARAM(this));
        if (answer == -1)
            MessageBoxW(owner, L"Could not open preferences.", L"Relay", MB_OK | MB_ICONERROR);
        return answer == IDOK || changedShared;
    }
};
} // namespace detail
inline bool edit(HWND owner, const Board &board) { return detail::Editor{board}.open(owner); }
#endif
} // namespace relay::prefs
