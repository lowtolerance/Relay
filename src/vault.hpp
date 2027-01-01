#pragma once
#include "config.hpp"
#include <dpapi.h>
#include <wincrypt.h>
#include <array>
#include <cstring>
#include <string_view>

namespace relay {
// Each account has two independent secrets. Only the SSH authentication
// callback may request the transport secret. Scripts can request site() only.
class Vault {
    static constexpr size_t maxBytes = 2048;
    static constexpr std::string_view magic = "RelayCredential1";
    struct Blob {
        DATA_BLOB value{};
        Blob() = default;
        Blob(const Blob &) = delete;
        Blob &operator=(const Blob &) = delete;
        ~Blob() {
            if (value.pbData) {
                SecureZeroMemory(value.pbData, value.cbData);
                LocalFree(value.pbData);
            }
        }
        std::string_view data() const {
            if (!value.pbData)
                return {};
            return {reinterpret_cast<const char *>(value.pbData), value.cbData};
        }
        bool automatic() const { return data()[magic.size()] == 1; }
        std::string_view password() const { return data().substr(magic.size() + 1); }
    };
    template <class T, size_t N> struct Scratch {
        T data[N]{};
        ~Scratch() { SecureZeroMemory(data, sizeof(data)); }
    };
    static bool account(const Board &b) {
        if (!b.ssh || !b.valid() || b.user.empty())
            return false;
        for (auto ch : b.user)
            if (ch < 32 || (ch >= 127 && ch <= 159) || (ch >= 0x202a && ch <= 0x202e) ||
                (ch >= 0x2066 && ch <= 0x2069))
                return false;
        return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, b.user.data(), int(b.user.size()), nullptr, 0,
                                   nullptr, nullptr) > 0;
    }
    static bool validSecret(std::string_view s) {
        if (s.empty() || s.size() > maxBytes)
            return false;
        for (unsigned char c : s)
            if (c < 32 || c == 127)
                return false;
        auto n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
        return n > 0 && n <= 512;
    }
    static std::string pin(const Board &b) {
        if (!account(b))
            return {};
        auto p = bytes(readConfig(L"HostKeys", b.key()));
        if (p.size() != 50 || !p.starts_with("SHA256:") ||
            p.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ+/", 7) !=
                p.npos)
            return {};
        return p;
    }
    static std::string identity(const Board &b, bool site) {
        auto host = bytes(b.host);
        for (auto &c : host)
            if (c >= 'A' && c <= 'Z')
                c = char(c - 'A' + 'a');
        return std::string(site ? "Relay/1/site/ssh|" : "Relay/1/auth/ssh|") + host + "|" +
               std::to_string(b.port) + "|" + bytes(b.user);
    }
    static DATA_BLOB asData(std::string &s) { return {DWORD(s.size()), reinterpret_cast<BYTE *>(s.data())}; }
    static bool remove(const Board &b, bool site) {
        auto file = path(b, site);
        if (file.empty())
            return false;
        auto attr = GetFileAttributesW(file.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES)
            return GetLastError() == ERROR_FILE_NOT_FOUND;
        if (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            return false;
        return DeleteFileW(file.c_str()) != 0;
    }
    static bool put(const Board &b, std::string_view hostKey, bool site, std::string_view secret,
                    bool autoLogin) {
        if (hostKey.empty() || hostKey != pin(b) || !validSecret(secret))
            return false;
        auto file = path(b, site);
        if (file.empty())
            return false;
        auto attr = GetFileAttributesW(file.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES &&
            (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            return false;
        auto context = identity(b, site) + "|" + std::string(hostKey);
        auto entropy = asData(context);
        Scratch<BYTE, magic.size() + 1 + maxBytes> plain;
        std::memcpy(plain.data, magic.data(), magic.size());
        plain.data[magic.size()] = BYTE(autoLogin);
        std::memcpy(plain.data + magic.size() + 1, secret.data(), secret.size());
        DATA_BLOB input{DWORD(magic.size() + 1 + secret.size()), plain.data};
        Blob encrypted;
        if (!CryptProtectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                              &encrypted.value))
            return false;
        SecureZeroMemory(plain.data, sizeof plain.data);
        auto tmp = file + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                   std::to_wstring(GetCurrentThreadId()) + L"." + std::to_wstring(GetTickCount64()) + L".tmp";
        auto h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                             FILE_ATTRIBUTE_NOT_CONTENT_INDEXED | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        DWORD n = 0;
        bool ok = WriteFile(h, encrypted.value.pbData, encrypted.value.cbData, &n, nullptr) &&
                  n == encrypted.value.cbData && FlushFileBuffers(h);
        if (!CloseHandle(h))
            ok = false;
        if (ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return true;
        DeleteFileW(tmp.c_str());
        return false;
    }
    static bool get(const Board &b, std::string_view hostKey, bool site, Blob &result) {
        if (hostKey.empty() || hostKey != pin(b))
            return false;
        auto file = path(b, site);
        if (file.empty())
            return false;
        auto h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (h == INVALID_HANDLE_VALUE)
            return false;
        BY_HANDLE_FILE_INFORMATION info{};
        std::array<BYTE, 16384> encrypted{};
        DWORD n = 0;
        bool ok = GetFileType(h) == FILE_TYPE_DISK && GetFileInformationByHandle(h, &info) &&
                  !(info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) &&
                  info.nNumberOfLinks == 1 && !info.nFileSizeHigh && info.nFileSizeLow > 0 &&
                  info.nFileSizeLow <= encrypted.size() &&
                  ReadFile(h, encrypted.data(), info.nFileSizeLow, &n, nullptr) && n == info.nFileSizeLow;
        CloseHandle(h);
        if (!ok)
            return false;
        auto context = identity(b, site) + "|" + std::string(hostKey);
        auto entropy = asData(context);
        DATA_BLOB input{n, encrypted.data()};
        if (!CryptUnprotectData(&input, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                                &result.value))
            return false;
        auto clear = result.data();
        return clear.size() > magic.size() + 1 && clear.starts_with(magic) &&
               uint8_t(clear[magic.size()]) <= 1 && validSecret(result.password());
    }
    static std::string read(const Board &b, std::string_view verified, bool site, bool approved) {
        Blob plain;
        if (!get(b, verified, site, plain) || (!approved && !plain.automatic()))
            return {};
        std::string result;
        // Keep even short credentials out of movable small-string buffers.
        result.reserve(std::max(size_t(64), plain.password().size()));
        result.append(plain.password());
        return result;
    }

    struct Dialog {
        Board board;
        std::string fingerprint;
        bool site = false, stored = false, usable = false;
        void refresh(HWND d) {
            auto file = path(board, site);
            stored = !file.empty() && GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
            Blob old;
            usable = stored && get(board, fingerprint, site, old);
            SetDlgItemTextW(d, 714,
                            !stored ? L"No password saved for this account."
                            : usable
                                ? L"Saved. Leave the password blank to change only automatic sign-in."
                                : L"Saved password unavailable. Verify the host key or replace the password.");
            SetDlgItemTextW(d, 715, L"");
            SendDlgItemMessageW(d, 715, EM_EMPTYUNDOBUFFER, 0, 0);
            SetDlgItemTextW(d, 716,
                            site ? L"Allow my login script to send this &BBS password over verified SSH"
                                 : L"Use this password &automatically for verified SSH sign-in");
            CheckDlgButton(d, 716, usable && old.automatic() ? BST_CHECKED : BST_UNCHECKED);
            SetDlgItemTextW(d, 717,
                            site ? L"Only for the board's password prompt after SSH connects. Use a different "
                                   L"password from SSH."
                                 : L"Only for SSH password authentication. Login scripts and "
                                   L"keyboard-interactive prompts cannot use this password.");
            SetDlgItemTextW(d, 718, stored ? L"&Update" : L"&Save");
            EnableWindow(GetDlgItem(d, 719), stored);
            for (int id : {715, 716, 718})
                EnableWindow(GetDlgItem(d, id), !fingerprint.empty());
        }
        void clear(HWND d) {
            SetDlgItemTextW(d, 715, L"");
            SendDlgItemMessageW(d, 715, EM_EMPTYUNDOBUFFER, 0, 0);
        }
        void submit(HWND d) {
            if (pin(board) != fingerprint || fingerprint.empty()) {
                MessageBoxW(d, L"The saved SSH key changed. Reopen this dialog after verifying it.",
                            L"Password not saved", MB_OK | MB_ICONWARNING);
                return;
            }
            Scratch<wchar_t, 513> input;
            Scratch<char, maxBytes> utf8;
            int n = GetDlgItemTextW(d, 715, input.data, 513);
            bool automatic = IsDlgButtonChecked(d, 716) == BST_CHECKED;
            Blob old;
            std::string_view value;
            if (n) {
                int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data, n, utf8.data,
                                               int(sizeof utf8.data), nullptr, nullptr);
                if (size > 0)
                    value = {utf8.data, size_t(size)};
            } else if (usable && get(board, fingerprint, site, old))
                value = old.password();
            if (!validSecret(value)) {
                MessageBoxW(d, L"Enter a password of up to 512 characters without control characters.",
                            L"Password required", MB_OK | MB_ICONWARNING);
                SetFocus(GetDlgItem(d, 715));
                return;
            }
            if (n && stored &&
                MessageBoxW(d,
                            site ? L"Replace this account's saved BBS password?"
                                 : L"Replace this account's saved SSH password?",
                            L"Replace saved password", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES)
                return;
            if (!put(board, fingerprint, site, value, automatic)) {
                MessageBoxW(d,
                            L"Windows could not protect or save this password. Check the folder and try again.",
                            L"Password not saved", MB_OK | MB_ICONERROR);
                return;
            }
            clear(d);
            EndDialog(d, IDOK);
        }
    };
    static INT_PTR CALLBACK proc(HWND d, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(d, DWLP_USER, l);
            auto &self = *reinterpret_cast<Dialog *>(l);
            SetDlgItemTextW(d, 711, self.board.display().c_str());
            SetDlgItemTextW(d, 712,
                            self.fingerprint.empty()
                                ? L"Connect first and verify the SSH host key to enable saving."
                                : wide(self.fingerprint).c_str());
            SendDlgItemMessageW(d, 713, CB_ADDSTRING, 0, LPARAM(L"SSH sign-in"));
            SendDlgItemMessageW(d, 713, CB_ADDSTRING, 0, LPARAM(L"BBS password after SSH sign-in"));
            SendDlgItemMessageW(d, 713, CB_SETCURSEL, 0, 0);
            SendDlgItemMessageW(d, 715, EM_SETLIMITTEXT, 512, 0);
            self.refresh(d);
            return TRUE;
        }
        auto self = reinterpret_cast<Dialog *>(GetWindowLongPtrW(d, DWLP_USER));
        if (!self)
            return FALSE;
        if (msg == WM_CLOSE || (msg == WM_COMMAND && LOWORD(w) == IDCANCEL)) {
            self->clear(d);
            EndDialog(d, IDCANCEL);
            return TRUE;
        }
        if (msg != WM_COMMAND)
            return FALSE;
        switch (LOWORD(w)) {
        case 713:
            if (HIWORD(w) != CBN_SELCHANGE)
                return FALSE;
            self->site = SendDlgItemMessageW(d, 713, CB_GETCURSEL, 0, 0) == 1;
            self->refresh(d);
            return TRUE;
        case 718:
        case IDOK:
            if (IsWindowEnabled(GetDlgItem(d, 718)))
                self->submit(d);
            return TRUE;
        case 719:
            if (self->stored &&
                MessageBoxW(d,
                            self->site ? L"Forget this account's BBS password?"
                                       : L"Forget this account's SSH password?",
                            L"Forget saved password", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
                if (!remove(self->board, self->site)) {
                    MessageBoxW(d, L"The saved password could not be removed.", L"Relay", MB_OK | MB_ICONERROR);
                } else {
                    self->clear(d);
                    EndDialog(d, IDOK);
                }
            }
            return TRUE;
        }
        return FALSE;
    }

  public:
    static std::wstring path(const Board &b, bool site = false) {
        if (!account(b) || ini().empty())
            return {};
        auto slash = ini().find_last_of(L"\\/");
        if (slash == ini().npos)
            return {};
        auto id = identity(b, site);
        BYTE digest[32]{};
        DWORD size = sizeof digest;
        if (!CryptHashCertificate2(L"SHA256", 0, nullptr, reinterpret_cast<const BYTE *>(id.data()),
                                   DWORD(id.size()), digest, &size) ||
            size != sizeof digest)
            return {};
        auto name = ini().substr(0, slash + 1) + L"credential-";
        for (auto c : digest) {
            name += L"0123456789abcdef"[c >> 4];
            name += L"0123456789abcdef"[c & 15];
        }
        return name + L".dpapi";
    }
    static bool save(const Board &b, std::string_view secret, bool automatic) {
        return put(b, pin(b), false, secret, automatic);
    }
    static bool saveSite(const Board &b, std::string_view secret, bool automatic) {
        return put(b, pin(b), true, secret, automatic);
    }
    static bool exists(const Board &b) {
        Blob data;
        return get(b, pin(b), false, data);
    }
    static bool automatic(const Board &b) {
        Blob data;
        return get(b, pin(b), false, data) && data.automatic();
    }
    static std::string login(const Board &b, std::string_view verifiedPin, bool approved = false) {
        return read(b, verifiedPin, false, approved);
    }
    static std::string site(const Board &b, std::string_view verifiedPin) {
        return read(b, verifiedPin, true, false);
    }
    static bool forget(const Board &b) {
        bool a = remove(b, false), s = remove(b, true);
        return a && s;
    }
    static void wipe(std::string &s) noexcept {
        if (!s.empty())
            SecureZeroMemory(s.data(), s.size());
        s.clear();
    }
    static bool manage(HWND owner, const Board &board) {
        if (!account(board)) {
            MessageBoxW(owner,
                        L"Choose an SSH board and enter a username. Relay never stores passwords for Telnet.",
                        L"Saved passwords", MB_OK | MB_ICONINFORMATION);
            return false;
        }
        Dialog state{board, pin(board)};
        auto result =
            DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(710), owner, proc, LPARAM(&state));
        if (result == -1)
            MessageBoxW(owner, L"Could not open the saved passwords dialog.", L"Relay", MB_OK | MB_ICONERROR);
        return result == IDOK;
    }
};
} // namespace relay
