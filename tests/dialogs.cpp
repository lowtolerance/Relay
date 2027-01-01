// Exercises only dialogs created by the private test thread. No global hooks.
#include <windows.h>
#include <shlobj.h>
#include <iostream>
#include <filesystem>
static HRESULT isolated(HWND, int, HANDLE, DWORD, LPWSTR out) {
    DWORD n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW isolated
#include "../src/main.cpp"
#undef SHGetFolderPathW
using namespace relay;
// Render the isolated dialog client into memory. Never capture the desktop.
static void preview(HWND d) {
    if (!std::filesystem::exists("save-demo"))
        return;
    SetDlgItemTextW(d, IN_NICK, L"Nightline");
    SetDlgItemTextW(d, IN_GROUP, L"Favorites");
    SetDlgItemTextW(d, IN_USER, L"");
    SetDlgItemTextW(d, IN_HOST, L"nightlinebbs.com");
    SetFocus(GetDlgItem(d, IN_FILTER));
    RECT r{};
    GetClientRect(d, &r);
    int w = r.right, h = r.bottom;
    auto dc = CreateCompatibleDC(nullptr);
    void *data{};
    BITMAPINFO info{{sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB}};
    auto bmp = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
    if (bmp) {
        auto old = SelectObject(dc, bmp);
        PrintWindow(d, dc, PW_CLIENTONLY);
        GdiFlush();
        auto pixels = static_cast<uint32_t *>(data);
        std::ofstream("directory.png", std::ios::binary) << capture::png({pixels, pixels + w * h}, w, h);
        SelectObject(dc, old);
        DeleteObject(bmp);
    }
    DeleteDC(dc);
}
static int stage = 0;
static bool pass = true;
static ULONGLONG started = 0;
static VOID CALLBACK drive(HWND, UINT, UINT_PTR, DWORD) {
    auto d = GetActiveWindow();
    if (GetTickCount64() - started > 12000) {
        std::cerr << "Timeout stage " << stage << "\n";
        ExitProcess(3);
    }
    if (!d || !IsWindowVisible(d))
        return;
    if (stage == 7 && GetDlgItem(d, 785)) {
        if (!(SendDlgItemMessageW(d, 785, LB_GETCOUNT, 0, 0) == 2)) {
            std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
            pass = false;
        }
        SetDlgItemTextW(d, 782, L"second");
        if (!(SendDlgItemMessageW(d, 785, LB_GETCOUNT, 0, 0) == 1)) {
            std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
            pass = false;
        }
        SendMessageW(d, WM_COMMAND, 784, 0);
        SetDlgItemTextW(d, 782, L"");
        if (!(SendDlgItemMessageW(d, 785, LB_GETSELCOUNT, 0, 0) == 1)) {
            std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
            pass = false;
        }
        SetDlgItemTextW(d, 787, L"Demo group");
        stage = 8;
        PostMessageW(d, WM_COMMAND, IDOK, 0);
        return;
    }
    if (stage == 8 && GetDlgItem(d, 812)) {
        if (!(SendDlgItemMessageW(d, 812, EM_GETPASSWORDCHAR, 0, 0) != 0)) {
            std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
            pass = false;
        }
        SetDlgItemTextW(d, 812, L"synthetic-passphrase");
        stage = 9;
        PostMessageW(d, WM_COMMAND, IDOK, 0);
        return;
    }
    if (GetDlgItem(d, IN_VAULT)) {
        if (stage == 0) {
            if (!(IsWindowEnabled(GetDlgItem(d, IN_KEYS)) && IsWindowEnabled(GetDlgItem(d, IN_IMPORT)))) {
                std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                pass = false;
            }
            if (!IsWindowVisible(GetDlgItem(d, IN_CARD))) {
                std::cerr << "Missing card\n";
                pass = false;
            }
            if (!IsWindowEnabled(GetDlgItem(d, IN_PREFS))) {
                std::cerr << "Disabled preferences\n";
                pass = false;
            }
            preview(d);
            for (int id : {4, 5, 6, 7, 8, 3, 2, 1, 0}) {
                SendDlgItemMessageW(d, IN_PROTO, CB_SETCURSEL, id, 0);
                SendMessageW(d, WM_COMMAND, MAKEWPARAM(IN_PROTO, CBN_SELCHANGE), 0);
                int ports[] = {22, 23, 80, 443, 992, 513, 115200, 23, 443};
                if (!(GetDlgItemInt(d, IN_PORT, nullptr, FALSE) == unsigned(ports[id]))) {
                    std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                    pass = false;
                }
                if (!(!!IsWindowEnabled(GetDlgItem(d, IN_KEYS)) == (id == 0))) {
                    std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                    pass = false;
                }
                if (!(!!IsWindowEnabled(GetDlgItem(d, IN_USER)) == (id == 0 || id == 5))) {
                    std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                    pass = false;
                }
            }
            SetDlgItemTextW(d, IN_HOST, L"test.invalid");
            SetDlgItemTextW(d, IN_USER, L"Operator");
            SetDlgItemInt(d, IN_PORT, 22, FALSE);
            stage = 1;
            PostMessageW(d, WM_COMMAND, IN_VAULT, 0);
        } else if (stage == 2) {
            stage = 3;
            PostMessageW(d, WM_COMMAND, IN_STEPS, 0);
        } else if (stage == 4) {
            stage = 5;
            PostMessageW(d, WM_COMMAND, IN_VAULT, 0);
        } else if (stage == 6) {
            stage = 7;
            PostMessageW(d, WM_COMMAND, IDCANCEL, 0);
        }
    } else if (GetDlgItem(d, 715)) {
        if (stage == 1) {
            if (!(IsWindowEnabled(GetDlgItem(d, 715)) && IsDlgButtonChecked(d, 716) == BST_UNCHECKED)) {
                std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                pass = false;
            }
            if (!(SendDlgItemMessageW(d, 715, EM_GETPASSWORDCHAR, 0, 0) != 0)) {
                std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                pass = false;
            }
            SetDlgItemTextW(d, 715, L"test-dialog-only");
            CheckDlgButton(d, 716, BST_CHECKED);
            stage = 2;
            PostMessageW(d, WM_COMMAND, 718, 0);
        } else if (stage == 5) {
            if (!(GetWindowTextLengthW(GetDlgItem(d, 715)) == 0 &&
                  IsDlgButtonChecked(d, 716) == BST_CHECKED)) {
                std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
                pass = false;
            }
            stage = 6;
            PostMessageW(d, WM_COMMAND, IDCANCEL, 0);
        }
    } else if (stage == 3 && GetDlgItem(d, 749)) {
        if (!(IsDlgButtonChecked(d, 742) == BST_UNCHECKED)) {
            std::cerr << "Dialog check at " << __LINE__ << " stage " << stage << "\n";
            pass = false;
        }
        SendMessageW(d, WM_COMMAND, 749, 0);
        CheckDlgButton(d, 742, BST_CHECKED);
        SetDlgItemTextW(d, 750, L"Handle:");
        SetDlgItemTextW(d, 757, L"Alias:");
        SetDlgItemInt(d, 759, 250, FALSE);
        SetDlgItemInt(d, 743, 12, FALSE);
        stage = 4;
        PostMessageW(d, WM_COMMAND, IDOK, 0);
    }
}
int main() try {
    check(std::filesystem::create_directory("TAF Relay Native"), "fresh directory");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Board b;
    b.host = L"test.invalid";
    b.user = L"Operator";
    auto pin = std::string("SHA256:") + std::string(43, 'A');
    check(writeConfig(L"HostKeys", b.key(), wide(pin).c_str()), "pin setup");
    App app;
    started = GetTickCount64();
    auto timer = SetTimer(nullptr, 0, 70, drive);
    check(timer, "timer");
    app.start(true);
    check(stage == 7 && pass && !app.link, "directory dialogs, disabled defaults and masked input");
    auto plan = syncterm::parse(L"[First]\nAddress=one.invalid\n[Second]\nAddress=two.invalid\n");
    syncterm::Dialog demo{plan};
    auto answer = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(780), nullptr,
                                  syncterm::Dialog::proc, (LPARAM)&demo);
    check(answer == IDOK && stage == 8 && pass && plan.group == L"Demo group" && plan.count() == 1 &&
              plan.selected[0],
          "SyncTERM preview controls");
    SshKey::Prompt request{b};
    SshKey::prompt(nullptr, request);
    KillTimer(nullptr, timer);
    check(stage == 9 && pass && request.answer == "synthetic-passphrase", "masked key prompt");
    std::cout << "PASS SyncTERM preview, filtered selection, group and local key passphrase dialog\n";
    check(Vault::login(b, pin) == "test-dialog-only", "saved credentials");
    auto p = login::load(b);
    check(p.enabled && p.timeout == 12 && p.steps.size() == 1 && p.steps[0].prompt == "Handle:" &&
              p.steps[0].value == "guest" && p.steps[0].alternate == "Alias:" && p.steps[0].delayMs == 250,
          "guest editor");
    check(app.directory.eraseUser(b) && !Vault::exists(b) && !login::load(b).enabled, "clear account");
    Directory list;
    list.boards.clear();
    for (int id = 0; id < 9; ++id) {
        Board item = b;
        item.setProtocol(id);
        if (id != 1 && id != 5)
            item.user.clear();
        if (id == 6) {
            item.host = L"COM12";
            item.port = 115200;
        }
        if (id == 2 || id == 3)
            item.host += L"/bbs";
        check(item.valid(), "valid endpoint");
        list.current = item;
        check(list.remember(), "save board mode");
    }
    Directory reloaded;
    check(reloaded.boards.size() == 9, "all board modes distinct");
    for (int i = 0; i < 9; i++)
        check(reloaded.boards[i].packed() == list.boards[i].packed(), "roundtrip");
    using namespace calling;
    check(!enabled(b), "screen saving off by default");
    Pixels pic, decoded;
    check(gallery::thumbnail({}, width, height, pic) && save(b, false, pic) && load(b, false, decoded) &&
              pic == decoded,
          "art thumbnail");
    check(allow(b, true) && enabled(b) && save(b, true, pic) && load(b, true, decoded), "screen opt in");
    Board other = b;
    other.user = L"other";
    check(!enabled(other) && !load(other, true, decoded) && !load(other, false, decoded),
          "other account isolated");
    check(allow(b, false) && !load(b, true, decoded) && load(b, false, decoded), "disable removes screen");
    check(Stats(b).add(b, 76, 1234) && Stats(b).add(b, 9, 300), "stats");
    Stats saved(b);
    check(saved.calls == 2 && saved.seconds == 85 && saved.received == 1534, "stats totals");
    prefs::Profile pref;
    pref.overrideStyle = true;
    pref.face = 4;
    pref.rate = 2400;
    pref.vsync = true;
    check(prefs::save(b, pref), "save style");
    app.board = b;
    auto prior = app.face;
    app.loadSettings();
    check(app.face == 4 && app.rate == 2400 && app.vsync, "apply preferences");
    app.board = other;
    app.loadSettings();
    check(app.face == prior && !app.rate && !app.vsync, "restore defaults");
    check(app.directory.eraseUser(b) && !load(b, false, decoded) && !Stats(b).calls, "clear metadata");
    std::cout << "PASS nine transports, art, opt-in preview removal, stats and preference isolation\n";
    b.user.clear();
    check(app.directory.eraseUser(b), "blank user directory entry");
    std::cout << "PASS directory, saved-password controls, guest editor, opt-ins, reopen and remove\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << "\n";
    return 1;
}
