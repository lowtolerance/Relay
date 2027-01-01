#pragma once
#include "model.hpp"
#include "serial.hpp"
#include <optional>
#include "resource.h"
#include <algorithm>
#include <functional>
#include <map>
#include <array>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#include <sstream>
#include <string>
#include <vector>
#include <windows.h>

namespace relay {
inline std::wstring wide(std::string_view s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(n, 0);
    if (n)
        MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}
inline std::string bytes(std::wstring_view s, bool legacy = false) {
    UINT cp = legacy ? 437 : CP_UTF8;
    int n = WideCharToMultiByte(cp, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    if (n)
        WideCharToMultiByte(cp, 0, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
inline std::string_view resource(int id) {
    auto module = GetModuleHandleW(nullptr);
    auto r = FindResourceW(module, MAKEINTRESOURCEW(id), RT_RCDATA);
    if (!r)
        return {};
    return {static_cast<const char *>(LockResource(LoadResource(module, r))), SizeofResource(module, r)};
}
inline std::wstring iniPath() {
    wchar_t buf[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, SHGFP_TYPE_CURRENT, buf)))
        return {};
    std::wstring folder = std::wstring(buf) + L"\\TAF Relay Native";
    CreateDirectoryW(folder.c_str(), nullptr);
    auto p = folder + L"\\boards.ini";
    auto f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD size;
        WriteFile(f, "\xff\xfe", 2, &size, nullptr);
        CloseHandle(f);
    }
    return p;
}
inline const std::wstring &ini() {
    static auto p = iniPath();
    return p;
}
inline std::wstring readConfig(const wchar_t *section, const std::wstring &key) {
    wchar_t buf[1024]{};
    if (!ini().empty())
        GetPrivateProfileStringW(section, key.c_str(), L"", buf, 1024, ini().c_str());
    return buf;
}
inline bool writeConfig(const wchar_t *sec, const std::wstring &key, const wchar_t *value) {
    return !ini().empty() && WritePrivateProfileStringW(sec, key.c_str(), value, ini().c_str());
}
inline bool validHost(const std::wstring &s) {
    return s.size() <= 253 && !s.empty() &&
           s.find_first_not_of(L"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-:") ==
               s.npos;
}
struct Board {
    std::wstring host = L"nightlinebbs.com", user;
    int port = 22, profile = 0, grid = 0;
    bool ssh = true;
    std::wstring name, group;
    bool favorite = false;
    int ws = 0; // 0 legacy, 2 ws, 3 wss
    std::wstring hostname() const { return ws ? host.substr(0, host.find('/')) : host; }
    std::wstring route() const {
        auto i = host.find('/');
        return i == host.npos ? L"/" : host.substr(i);
    }
    enum { Telnet = 0, Ssh = 1, Ws = 2, Wss = 3, TelnetTLS = 4, RLogin = 5, Serial = 6, Raw = 7, RawTLS = 8 };
    int extra = 0;
    int protocol() const { return extra ? extra : ws ? ws : int(ssh); }
    void setProtocol(int p) {
        ssh = p == Ssh;
        ws = (p == Ws || p == Wss) ? p : 0;
        extra = (p >= 0 && p <= 3) ? 0 : p;
    }
    std::wstring transport() const {
        switch (protocol()) {
        case Ssh:
            return L"SSH";
        case Telnet:
            return L"Telnet";
        case Ws:
            return L"WS";
        case Wss:
            return L"WSS";
        case TelnetTLS:
            return L"Telnet TLS";
        case RLogin:
            return L"RLogin";
        case Serial:
            return L"Serial";
        case Raw:
            return L"Raw TCP";
        case RawTLS:
            return L"Raw TLS";
        default:
            return L"Invalid";
        }
    }
    bool cleartext() const { return !ssh && ws != Wss && extra != TelnetTLS && extra != RawTLS; }
    bool confirm(HWND owner) const {
        if (!cleartext() || extra == Serial)
            return true;
        std::wstring msg = L"Connect over unencrypted " + transport() +
                           L"? Anything sent, including passwords, can be read in transit.";
        return MessageBoxW(owner, msg.c_str(), address().c_str(),
                           MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) == IDYES;
    }
    std::wstring iconKey() const {
        if (extra)
            return L"p" + std::to_wstring(extra) + L"-" + key();
        return (ws == 3 ? L"wss-" : ws == 2 ? L"ws-" : ssh ? L"ssh-" : L"telnet-") + key();
    }
    std::wstring infoKey() const {
        std::wstring out = iconKey() + L"-";
        for (wchar_t c : ws ? route() : user)
            for (int n : {12, 8, 4, 0})
                out += L"0123456789ABCDEF"[(c >> n) & 15];
        return out;
    }
    bool metadataOK() const {
        return name.size() <= 64 && group.size() <= 32 && (name + group).find_first_of(L"|\r\n") == name.npos;
    }
    std::wstring title() const {
        std::wstring label = favorite ? L"★  " : L"";
        if (!group.empty())
            label += L"[" + group + L"]  ";
        if (!name.empty())
            label += name + L"   ·   ";
        return label + display();
    }
    std::wstring key() const { return hostname() + L"@" + std::to_wstring(port); }
    std::wstring address() const {
        if (extra == Serial)
            return host + L" at " + std::to_wstring(port) + L" baud";
        auto host = hostname();
        return (host.find(':') != host.npos ? L"[" + host + L"]" : host) + L":" + std::to_wstring(port) +
               (ws ? route() : L"");
    }
    std::wstring display() const {
        return (transport() + L"   ") +
               ((ssh || extra == RLogin) && !user.empty() ? user + L"@" : std::wstring{}) + address();
    }
    static bool commodore(int id) { return id == 4 || id == 10; }
    static int defaultGrid(int id) { return commodore(id) ? 4 : id == 5 ? 5 : id >= 3 ? 1 : 0; }
    const char *term() const {
        constexpr const char *names[] = {
            "xterm-kitty", "xterm-direct", "xterm-256color", "ansi-bbs", "petscii", "atascii", "ansi-bbs",
            "vt100",       "vt220",        "vt320",          "petscii",  "cterm",   "xterm"};
        return names[profile];
    }
    Options options(int cols, int rows, int cw, int ch) const {
        return {cols,
                rows,
                cw,
                ch,
                profile == 3 || profile == 6 || profile == 11,
                profile == 0 || profile == 6 || profile == 1,
                profile >= 3   ? 16
                : profile == 2 ? 256
                               : 24,
                commodore(profile) ? 1
                : profile == 5     ? 2
                                   : 0,
                profile == 6,
                profile >= 7 && profile <= 9 ? profile - 6 : 0,
                profile == 10,
                profile == 2 || profile == 3 || profile == 11,
                profile == 11};
    }
    bool valid() const {
        if (extra && (ssh || ws || extra < TelnetTLS || extra > RawTLS || (!user.empty() && extra != RLogin)))
            return false;
        if (extra == RLogin &&
            std::any_of(user.begin(), user.end(), [](wchar_t c) { return c < 33 || c > 126; }))
            return false;
        if (extra == Serial && !serial::portNumber(bytes(host)))
            return false;
        if (ws) {
            if (ssh || !user.empty() || (ws != 2 && ws != 3) || host.size() > 253)
                return false;
            for (auto c : route())
                if (c < 33 || c > 126 || c == '|' || c == '#' || c == '?')
                    return false;
        }
        return validHost(hostname()) && user.size() <= 128 && user.find_first_of(L"\n\r|") == user.npos &&
               (extra == Serial ? serial::validBaud(port) : (port >= 1 && port <= 65535)) && profile >= 0 &&
               profile < 13 && grid >= 0 && grid < 6;
    }
    std::wstring packed() const {
        return host + L"|" + std::to_wstring(port) + L"|" + std::to_wstring(protocol()) + L"|" +
               std::to_wstring(profile) + L"|" + std::to_wstring(grid) + L"|" + user;
    }
};
struct Directory {
    static constexpr size_t capacity = 1024;
    std::function<void(HWND, const Board &)> credentials, automate, keys, preferences;
    std::function<void(HWND, const Board &, int, DRAWITEMSTRUCT *)> artwork;
    std::function<bool(HWND, Directory &)> importBoards;
    std::function<bool(const Board &)> eraseUser;
    std::vector<Board> boards;
    Board current;
    std::optional<Board> opening;
    std::vector<int> matching(std::wstring_view query) const {
        std::vector<int> hits;
        for (bool pinned : {true, false})
            for (size_t i = 0; i < boards.size(); ++i) {
                auto &b = boards[i];
                if (b.favorite != pinned)
                    continue;
                auto title = b.title();
                if (query.empty() || FindNLSStringEx(LOCALE_NAME_INVARIANT, FIND_FROMSTART | NORM_IGNORECASE,
                                                     title.data(), int(title.size()), query.data(),
                                                     int(query.size()), nullptr, nullptr, nullptr, 0) >= 0)
                    hits.push_back(int(i));
            }
        return hits;
    }
    // Read the two tables once when the directory opens. Per-row profile
    // calls make large imported lists disproportionately expensive.
    struct Compare {
        bool operator()(const std::wstring &a, const std::wstring &b) const {
            return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) ==
                   CSTR_LESS_THAN;
        }
    };
    using Table = std::map<std::wstring, std::wstring, Compare>;
    static Table readTable(const wchar_t *section, const wchar_t *path = ini().c_str()) {
        Table values;
        if (ini().empty())
            return values;
        for (DWORD n = 4096; n <= 4 * 1024 * 1024; n *= 2) {
            std::vector<wchar_t> buf(n);
            DWORD used = GetPrivateProfileSectionW(section, buf.data(), n, path);
            if (used == n - 2)
                continue;
            for (auto v = buf.data(); v < buf.data() + used && *v; v += wcslen(v) + 1) {
                std::wstring row = v;
                auto split = row.find(L'=');
                if (split != row.npos)
                    values.emplace(row.substr(0, split), row.substr(split + 1));
            }
            break;
        }
        return values;
    }
    Directory() {
        auto records = readTable(L"Boards"), labels = readTable(L"Labels");
        for (size_t i = 0; i < capacity; i++) {
            auto s = records[std::to_wstring(i)];
            if (s.empty())
                break;
            std::wistringstream in(s);
            Board b;
            std::getline(in, b.host, L'|');
            auto number = [&]() {
                std::wstring val;
                std::getline(in, val, L'|');
                return _wtoi(val.c_str());
            };
            b.port = number();
            b.setProtocol(number());
            b.profile = number();
            b.grid = number();
            std::getline(in, b.user);
            if (b.valid()) {
                auto metadata = labels[b.infoKey()];
                std::wistringstream parts(metadata);
                std::wstring pin;
                std::getline(parts, pin, L'|');
                std::getline(parts, b.name, L'|');
                std::getline(parts, b.group);
                b.favorite = pin == L"1";
                if (!b.metadataOK()) {
                    b.name.clear();
                    b.group.clear();
                    b.favorite = false;
                }
                boards.push_back(b);
            }
        }
        if (boards.empty())
            boards.push_back(Board{});
        current = boards.front();
    }
    bool save() const {
        if (ini().empty() || boards.size() > capacity)
            return false;
        std::wstring section;
        for (size_t i = 0; i < boards.size(); i++) {
            section += std::to_wstring(i) + L"=" + boards[i].packed();
            section.push_back(0);
        }
        if (section.empty())
            section.push_back(0);
        return WritePrivateProfileSectionW(L"Boards", section.c_str(), ini().c_str()) != 0;
    }
    bool remember() {
        if (!current.valid() || !current.metadataOK())
            return false;
        auto previous = boards;
        std::erase_if(boards, [&](const auto &b) {
            return CompareStringOrdinal(b.hostname().c_str(), -1, current.hostname().c_str(), -1, TRUE) ==
                       CSTR_EQUAL &&
                   b.port == current.port && b.protocol() == current.protocol() &&
                   (!b.ws || b.route() == current.route()) && b.ssh == current.ssh &&
                   (b.user == current.user || b.user.empty());
        });
        // An imported directory is a collection, not an eviction queue.
        if (boards.size() >= capacity) {
            boards = std::move(previous);
            return false;
        }
        boards.insert(boards.begin(), current);
        auto meta = std::to_wstring(current.favorite) + L"|" + current.name + L"|" + current.group;
        if (!save()) {
            boards = std::move(previous);
            return false;
        }
        if (writeConfig(L"Labels", current.infoKey(), meta.c_str()))
            return true;
        boards = std::move(previous);
        save();
        return false;
    }
    static INT_PTR CALLBACK proc(HWND d, UINT msg, WPARAM w, LPARAM l) {
        auto *dir = reinterpret_cast<Directory *>(GetWindowLongPtrW(d, DWLP_USER));
        auto add = [&](int id, const wchar_t *name) {
            SendDlgItemMessageW(d, id, CB_ADDSTRING, 0, (LPARAM)name);
        };
        auto select = [&](int id, int n) { SendDlgItemMessageW(d, id, CB_SETCURSEL, n, 0); };
        auto index = [&](int id) { return int(SendDlgItemMessageW(d, id, CB_GETCURSEL, 0, 0)); };
        auto selected = [&]() {
            int k = index(IN_RECENT);
            return k < 0 ? -1 : int(SendDlgItemMessageW(d, IN_RECENT, CB_GETITEMDATA, k, 0));
        };
        auto refresh = [&]() {
            wchar_t query[129]{};
            GetDlgItemTextW(d, IN_FILTER, query, 129);
            SendDlgItemMessageW(d, IN_RECENT, CB_RESETCONTENT, 0, 0);
            for (int i : dir->matching(query)) {
                auto title = dir->boards[i].title();
                auto at = SendDlgItemMessageW(d, IN_RECENT, CB_ADDSTRING, 0, (LPARAM)title.c_str());
                if (at >= 0)
                    SendDlgItemMessageW(d, IN_RECENT, CB_SETITEMDATA, at, i);
            }
            select(IN_RECENT, 0);
            EnableWindow(GetDlgItem(d, IN_REMOVE), selected() >= 0);
        };
        auto fields = [&](const Board &b) {
            SetDlgItemTextW(d, IN_NICK, b.name.c_str());
            SetDlgItemTextW(d, IN_GROUP, b.group.c_str());
            CheckDlgButton(d, IN_PIN, b.favorite ? BST_CHECKED : BST_UNCHECKED);
            SetDlgItemTextW(d, IN_HOST, b.host.c_str());
            SetDlgItemTextW(d, IN_USER, b.user.c_str());
            SetDlgItemInt(d, IN_PORT, b.port, FALSE);
            select(IN_PROTO, b.protocol() < 2 ? !b.ssh : b.protocol());
            select(IN_MODE, b.profile);
            select(IN_SIZE, b.grid);
        };
        auto state = [&]() {
            bool ssh = index(IN_PROTO) == 0;
            EnableWindow(GetDlgItem(d, IN_ICONS), index(IN_MODE) == 6);
            int proto = index(IN_PROTO);
            EnableWindow(GetDlgItem(d, IN_USER), ssh || proto == Board::RLogin);
            SetDlgItemTextW(d, IN_USERNAME,
                            proto == Board::RLogin ? L"Remote user (default guest)" : L"SSH username");
            SetDlgItemTextW(d, IN_ENDPOINT,
                            proto == Board::Serial       ? L"COM device"
                            : (proto == 2 || proto == 3) ? L"Host and path"
                                                         : L"Host");
            SetDlgItemTextW(d, IN_NUMBER, proto == Board::Serial ? L"Baud" : L"Port");
            EnableWindow(GetDlgItem(d, IN_VAULT), ssh);
            EnableWindow(GetDlgItem(d, IN_KEYS), ssh);
            EnableWindow(GetDlgItem(d, IN_FORGET), ssh);
            SetDlgItemTextW(
                d, IN_TIP,
                proto == Board::Serial
                    ? L"Local COM1 to COM256, 8 data bits, no parity, 1 stop bit. Enter baud rate."
                : proto == Board::RLogin
                    ? L"RLogin sends your remote username in plain text. Use only with trusted boards."
                : proto == Board::TelnetTLS
                    ? L"Telnet over verified TLS. Requires a TLS port and a trusted server certificate."
                : proto == Board::Raw
                    ? L"Plain TCP, no Telnet negotiation. Avoid passwords on unencrypted connections."
                : proto == Board::RawTLS
                    ? L"Verified TLS without Telnet negotiation. Use a hostname covered by the certificate."
                : index(IN_PROTO) == 3 ? L"Verified TLS WebSocket. Enter host/path and port separately."
                : index(IN_PROTO) == 2
                    ? L"Unencrypted WebSocket. Enter host/path and port separately. Avoid passwords."
                : ssh ? L"Verify the server fingerprint on your first call. You can save a password "
                        L"after verification."
                      : L"Telnet sends everything in plain text, including passwords. Use "
                        L"only with a trusted board.");
        };
        auto data = [&]() {
            Board b;
            wchar_t host[256]{}, user[132]{};
            GetDlgItemTextW(d, IN_HOST, host, 256);
            GetDlgItemTextW(d, IN_USER, user, 132);
            wchar_t name[65]{}, group[33]{};
            GetDlgItemTextW(d, IN_NICK, name, 65);
            GetDlgItemTextW(d, IN_GROUP, group, 33);
            b.name = name;
            b.group = group;
            b.favorite = IsDlgButtonChecked(d, IN_PIN) == BST_CHECKED;
            b.host = host;
            int proto = index(IN_PROTO);
            b.setProtocol(proto < 2 ? 1 - proto : proto);
            b.user = b.ssh || b.extra == Board::RLogin ? user : L"";
            b.port = GetDlgItemInt(d, IN_PORT, nullptr, false);
            b.profile = index(IN_MODE);
            b.grid = index(IN_SIZE);
            return b;
        };
        auto card = [&](int action = 0, DRAWITEMSTRUCT *draw = nullptr) {
            if (dir && dir->artwork)
                dir->artwork(d, data(), action, draw);
        };
        if (msg == WM_DRAWITEM && w == IN_CARD && dir) {
            card(IN_CARD, reinterpret_cast<DRAWITEMSTRUCT *>(l));
            return TRUE;
        }
        if (msg == WM_INITDIALOG) {
            dir = reinterpret_cast<Directory *>(l);
            SetWindowLongPtrW(d, DWLP_USER, l);
            SendDlgItemMessageW(d, IN_FILTER, EM_SETLIMITTEXT, 128, 0);
            SendDlgItemMessageW(d, IN_NICK, EM_SETLIMITTEXT, 64, 0);
            SendDlgItemMessageW(d, IN_GROUP, EM_SETLIMITTEXT, 32, 0);
            SendDlgItemMessageW(d, IN_RECENT, CB_SETDROPPEDWIDTH, 535, 0);
            refresh();
            add(IN_PROTO, L"SSH");
            add(IN_PROTO, L"Telnet");
            add(IN_PROTO, L"WS");
            add(IN_PROTO, L"WSS");
            for (auto p : {L"Telnet TLS", L"RLogin", L"Serial", L"Raw TCP", L"Raw TLS"})
                add(IN_PROTO, p);
            for (auto s :
                 {L"TAF Auto  /  Kitty", L"Truecolor  /  UTF-8", L"256 colors  /  UTF-8",
                  L"ANSI 16  /  CP437", L"PETSCII  /  Commodore", L"ATASCII  /  Atari",
                  L"RIP  /  ANSI graphics", L"DEC  /  VT100", L"DEC  /  VT220", L"DEC  /  VT320",
                  L"PETSCII  /  Text start", L"CTerm  /  CP437 + audio", L"TAF  /  UTF-8 text, 16 colors"})
                add(IN_MODE, s);
            for (auto s : {L"Fit window", L"80 × 25", L"80 × 50", L"132 × 43", L"40 × 25", L"40 × 24"})
                add(IN_SIZE, s);
            SendDlgItemMessageW(d, IN_USER, EM_SETLIMITTEXT, 128, 0);
            SendDlgItemMessageW(d, IN_HOST, EM_SETLIMITTEXT, 253, 0);
            if (dir->opening) {
                const auto &entry = *dir->opening;
                select(IN_RECENT, -1);
                for (size_t n = 0; n < dir->boards.size(); ++n) {
                    auto index = SendDlgItemMessageW(d, IN_RECENT, CB_GETITEMDATA, n, 0);
                    if (size_t(index) < dir->boards.size() &&
                        dir->boards[index].infoKey() == entry.infoKey()) {
                        select(IN_RECENT, int(n));
                        break;
                    }
                }
                EnableWindow(GetDlgItem(d, IN_REMOVE), selected() >= 0);
                fields(entry);
            } else if (int i = selected(); i >= 0)
                fields(dir->boards[i]);
            else
                fields(dir->current);
            state();
            card();
            SetFocus(GetDlgItem(d, index(IN_PROTO) == 0 ? IN_USER : IN_HOST));
            return FALSE;
        }
        if (msg != WM_COMMAND || !dir)
            return FALSE;
        switch (LOWORD(w)) {
        case IN_NICK:
        case IN_HOST:
        case IN_USER:
        case IN_PORT:
            if (HIWORD(w) == EN_CHANGE)
                card();
            return FALSE;
        case IN_ART:
        case IN_CLEARART:
        case IN_PREVIEW:
        case IN_RESETSTATS:
            card(LOWORD(w));
            break;
        case IN_PREFS: {
            auto b = data();
            if (!b.valid())
                MessageBoxW(d, L"Enter a valid address first.", L"Board preferences", MB_OK);
            else if (dir->preferences)
                dir->preferences(d, b);
            break;
        }
        case IN_FILTER:
            if (HIWORD(w) == EN_CHANGE) {
                refresh();
                if (int i = selected(); i >= 0)
                    fields(dir->boards[i]);
                else {
                    Board blank;
                    blank.host.clear();
                    fields(blank);
                }
                state();
                card();
            }
            break;
        case IN_ICONS: {
            auto b = data();
            if (!b.valid() || b.profile != 6) {
                MessageBoxW(d, L"Choose a valid RIP host and port first.", L"RIP icons", MB_OK);
                break;
            }
            auto key = b.iconKey();
            if (!readConfig(L"RipIcons", key).empty()) {
                int answer =
                    MessageBoxW(d, L"Select another folder? Choose No to detach the existing folder.",
                                L"RIP icons", MB_YESNOCANCEL);
                if (answer == IDCANCEL)
                    break;
                if (answer == IDNO) {
                    writeConfig(L"RipIcons", key, nullptr);
                    break;
                }
            }
            Microsoft::WRL::ComPtr<IFileOpenDialog> picker;
            if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                        IID_PPV_ARGS(&picker))))
                break;
            if (FAILED(picker->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_DONTADDTORECENT |
                                          FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR)))
                break;
            picker->SetTitle((L"Local RIP icons for " + b.address()).c_str());
            Microsoft::WRL::ComPtr<IShellItem> item;
            PWSTR path = nullptr;
            if (SUCCEEDED(picker->Show(d)) && SUCCEEDED(picker->GetResult(&item)) &&
                SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                if (wcslen(path) > 1000 || !writeConfig(L"RipIcons", key, path))
                    MessageBoxW(d, L"Unable to save the icon folder.", L"RIP icons", MB_OK);
                CoTaskMemFree(path);
            }
            break;
        }
        case IN_MODE:
            if (HIWORD(w) == CBN_SELCHANGE) {
                int profile = index(IN_MODE);
                select(IN_SIZE, Board::defaultGrid(profile));
                state();
                card();
            }
            break;
        case IN_PROTO:
            if (HIWORD(w) == CBN_SELCHANGE) {
                int proto = index(IN_PROTO);
                constexpr int defaults[] = {22, 23, 80, 443, 992, 513, 115200, 23, 443};
                if (proto < 0 || proto >= int(std::size(defaults)))
                    break;
                SetDlgItemInt(d, IN_PORT, defaults[proto], FALSE);
                bool classic = proto == 1 || proto >= 4;
                select(IN_MODE, classic ? 3 : 0);
                select(IN_SIZE, classic ? 1 : 0);
                if (proto == Board::RLogin || proto == 0)
                    SetDlgItemTextW(d, IN_USER, L"");
                if (proto == Board::Serial)
                    SetDlgItemTextW(d, IN_HOST, L"COM1");
                else if (serial::portNumber(bytes(data().host)))
                    SetDlgItemTextW(d, IN_HOST, L"");
                state();
                card();
            }
            break;
        case IN_RECENT:
            if (HIWORD(w) == CBN_SELCHANGE) {
                int i = selected();
                if (i >= 0 && i < int(dir->boards.size()))
                    fields(dir->boards[i]);
                state();
                card();
            }
            break;
        case IN_IMPORT:
            if (dir->importBoards && dir->importBoards(d, *dir)) {
                SetDlgItemTextW(d, IN_FILTER, L"");
                refresh();
                if (int idx = selected(); idx >= 0)
                    fields(dir->boards[idx]);
                state();
                card();
            }
            break;
        case IN_KEYS:
        case IN_VAULT:
        case IN_STEPS: {
            auto b = data();
            if (!b.valid() || (b.ssh && b.user.empty())) {
                MessageBoxW(d, L"Enter a valid host, port and SSH username if using SSH.", L"Relay", MB_OK);
                break;
            }
            auto &edit = LOWORD(w) == IN_KEYS    ? dir->keys
                         : LOWORD(w) == IN_VAULT ? dir->credentials
                                                 : dir->automate;
            if (edit)
                edit(d, b);
            break;
        }
        case IN_REMOVE: {
            int i = selected();
            if (i >= 0 && i < int(dir->boards.size()) &&
                MessageBoxW(d,
                            L"Remove this entry, login data, SSH key association, preferences, call "
                            L"statistics and artwork? Your "
                            L"key file and the server fingerprint will be retained.",
                            L"Remove board", MB_YESNO | MB_DEFBUTTON2) == IDYES) {
                if (dir->eraseUser && !dir->eraseUser(dir->boards[i])) {
                    MessageBoxW(d, L"Unable to remove all login data. The entry has been retained.", L"Relay",
                                MB_OK);
                    break;
                }
                auto removed = dir->boards[i];
                dir->boards.erase(dir->boards.begin() + i);
                if (!dir->save()) {
                    dir->boards.insert(dir->boards.begin() + i, removed);
                    MessageBoxW(d, L"The directory could not be saved. Sign-in data has been cleared.",
                                L"Relay", MB_OK);
                    break;
                }
                writeConfig(L"Labels", removed.infoKey(), nullptr);
                refresh();
                dir->current = dir->boards.empty() ? Board{} : dir->boards.front();
                fields(selected() < 0 ? dir->current : dir->boards[selected()]);
                state();
                card();
            }
            break;
        }
        case IN_FORGET: {
            auto b = data();
            if (b.valid() &&
                MessageBoxW(d, (L"Forget the saved SSH fingerprint for " + b.address() + L"?").c_str(),
                            L"Forget key", MB_YESNO | MB_DEFBUTTON2) == IDYES)
                writeConfig(L"HostKeys", b.key(), nullptr);
            break;
        }
        case IDCANCEL:
            EndDialog(d, 0);
            break;
        case IN_SAVE:
        case IDOK: {
            auto b = data();
            if (!b.metadataOK()) {
                MessageBoxW(d, L"Remove the | character from the name or group.", L"Board directory", MB_OK);
                break;
            }
            if (LOWORD(w) == IN_SAVE) {
                if (!b.valid()) {
                    MessageBoxW(d, L"Enter a valid host and port.", L"Board directory", MB_OK);
                    break;
                }
                dir->current = b;
                if (!dir->remember()) {
                    MessageBoxW(d, L"Unable to save. Check storage and the 1,024-board limit.",
                                L"Board directory", MB_OK);
                    break;
                }
                SetDlgItemTextW(d, IN_FILTER, L"");
                refresh();
                for (int i = 0; i < int(dir->boards.size()); ++i)
                    if (SendDlgItemMessageW(d, IN_RECENT, CB_GETITEMDATA, i, 0) == 0)
                        select(IN_RECENT, i);
                fields(b);
                state();
                card();
                break;
            }
            if (!b.valid() || (b.ssh && b.user.empty())) {
                MessageBoxW(d,
                            L"Enter host and port. SSH requires a username. For WS or WSS use host/path "
                            L"without scheme or query.",
                            L"Check connection", MB_ICONINFORMATION);
                break;
            }
            if (!b.confirm(d))
                break;
            dir->current = b;
            if (!dir->remember() &&
                MessageBoxW(d, L"Could not save to the directory. Connect once without saving?", L"Relay",
                            MB_YESNO | MB_DEFBUTTON2) != IDYES)
                break;
            EndDialog(d, 1);
            break;
        }
        default:
            return FALSE;
        }
        return TRUE;
    }
    bool choose(HWND owner) {
        return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_CALL), owner, proc,
                               (LPARAM)this) == 1;
    }
};
struct Challenge {
    std::wstring text;
    std::string answer;
    static INT_PTR CALLBACK proc(HWND d, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(d, DWLP_USER, l);
            SetDlgItemTextW(d, IN_LABEL, reinterpret_cast<Challenge *>(l)->text.c_str());
            SendDlgItemMessageW(d, IN_SECRET, EM_SETLIMITTEXT, 512, 0);
            return TRUE;
        }
        if (msg != WM_COMMAND)
            return FALSE;
        if (LOWORD(w) == IDOK) {
            wchar_t value[513]{};
            int n = GetDlgItemTextW(d, IN_SECRET, value, 513);
            auto *self = reinterpret_cast<Challenge *>(GetWindowLongPtrW(d, DWLP_USER));
            self->answer = bytes(std::wstring_view(value, n));
            SecureZeroMemory(value, sizeof(value));
            SetDlgItemTextW(d, IN_SECRET, L"");
            EndDialog(d, 1);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) {
            EndDialog(d, 0);
            return TRUE;
        }
        return FALSE;
    }
};
} // namespace relay
