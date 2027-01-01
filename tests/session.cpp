// Two real transports in the tab host. Run in a fresh private directory.
// Arguments: SSH host, port, account, expected pin, Telnet host, port,
// optional public handle prompt and erase count. SSH secret on stdin only.
// Use - for both user and pin to make the first connection Telnet.
// Loopback mode checks both application-level and SSH credentials.
// Live mode uses a local, operator-controlled "action" file. No remote input
// is ever interpreted as an instruction. No logs of raw traffic or key presses.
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
namespace fs = std::filesystem;
static int questions = 0;
static LRESULT CALLBACK testProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == Ask || m == UseSaved) {
        ++questions;
        return IDCANCEL;
    }
    if (m == Verify && readConfig(L"HostKeys", ((App *)GetWindowLongPtrW(h, GWLP_USERDATA))->board.key()) !=
                           wide(*reinterpret_cast<std::string *>(l)))
        return 0;
    if (m == Offer || m == BeepMsg)
        return 0;
    return wndProc(h, m, w, l);
}
int main(int argc, char **argv) try {
    if (argc != 7 && argc != 9)
        return 1;
    check(fs::create_directory("TAF Relay Native"), "must use fresh test directory");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    Board ssh, tel;
    ssh.ssh = true;
    ssh.host = wide(argv[1]);
    ssh.port = std::stoi(argv[2]);
    ssh.user = wide(argv[3]);
    ssh.grid = 1;
    ssh.profile = 11;
    tel.ssh = false;
    tel.host = wide(argv[5]);
    tel.port = std::stoi(argv[6]);
    tel.grid = 1;
    tel.profile = 3;
    if (ssh.user == L"-" && std::string_view(argv[4]) == "-") {
        ssh.user.clear();
        ssh.ssh = false;
        ssh.profile = 3;
    }
    bool local = ssh.ssh && ssh.host == L"127.0.0.1" && tel.host == ssh.host;
    const bool byKey = local && fs::exists("ephemeral.key");
    check(ssh.valid() && tel.valid(), "servers");
    if (ssh.ssh) {
        check(writeConfig(L"HostKeys", ssh.key(), wide(argv[4]).c_str()), "initialize pins");
        if (byKey) {
            auto path = fs::absolute("ephemeral.key");
            check(SshKey::assign(ssh, path) && SshKey::load(ssh).path == path,
                  "associate synthetic identity");
        } else {
            std::string pass;
            std::getline(std::cin, pass);
            bool stored = Vault::save(ssh, pass, true);
            Vault::wipe(pass);
            check(stored, "vault save");
        }
    }
    auto plan = login::guest();
    plan.enabled = true;
    plan.timeout = 65;
    if (argc == 9) {
        plan.steps.front().prompt = argv[7];
        plan.steps.front().erase = std::stoi(argv[8]);
    }
    if (local) {
        plan.steps[0].alternate = "Handle:";
        plan.steps[0].delayMs = 190;
        plan.steps.insert(plan.steps.begin(), {"More?", login::Action::Enter, "", 0, "Login:", 2});
    }
    if (tel.host == L"vert.synchro.net") {
        plan.steps.insert(plan.steps.begin(), {"More? Yes/no", login::Action::Enter, "", 0, "Login:", 2});
        plan.steps.back().delayMs = 180;
    }
    if (local)
        plan.steps[0].alternate = "Handle:";
    check(login::save(tel, plan), "save telnet plan");
    if (local) {
        plan.steps[0].alternate = "Login:";
        plan.steps.push_back({"Password:", login::Action::Secret, "", 0});
        check(Vault::saveSite(ssh, "site-fixture", true) && login::save(ssh, plan), "save second login");
    }
    auto mod = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = mod;
    wc.lpfnWndProc = testProc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Relay.Native";
    check(RegisterClassW(&wc), "Class");
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc), "Surface");
    wc.lpszClassName = L"Relay.Tabs";
    wc.lpfnWndProc = TabHost::proc;
    check(RegisterClassW(&wc), "Tabs");
    TabHost host;
    auto frame =
        CreateWindowExW(WS_EX_NOACTIVATE, L"Relay.Tabs", L"Relay QA", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                        36, 40, 952, 688, nullptr, nullptr, mod, &host);
    check(frame && host.add(), "create pages");
    ShowWindow(frame, SW_SHOWNOACTIVATE);
    if (!local || byKey)
        host.split(false);
    App *pages[] = {host.tabs[0].get(), host.tabs[1].get()};
    bool split = host.primary && IsWindowVisible(pages[0]->hwnd) && IsWindowVisible(pages[1]->hwnd);
    check(split == (!local || byKey), "requested pane layout");
    for (int i = 0; i < 2; i++) {
        auto a = pages[i];
        // Mirror opening the directory for each dial so this tab sees the previous save.
        a->directory = Directory{};
        a->directory.current = i ? tel : ssh;
        if (local) {
            check(a->directory.remember(), "save QA board");
            if (byKey) {
                prefs::Settings p;
                p.local[0] = {prefs::Text, i ? "b" : "a"};
                check(prefs::save(a->directory.current, p), "save per-board macros");
                if (!i)
                    check(calling::allow(ssh, true), "enable synthetic preview");
            }
        }
        a->audio.enabled = false;
        a->vsync = false;
        a->start(false);
    }
    auto start = GetTickCount64(), last = start, recordAt = static_cast<ULONGLONG>(0);
    bool stop = false, overlap = false, recorded[2]{}, matched[2]{}, changed[2]{}, background = false;
    std::wstring prior[2], expectedText[2];
    // Compare only visible characters. Concealed cells and text underneath
    // images are deliberately removed by the recorder. Count changes without
    // persisting the contents of any hidden cell.
    auto visibleText = [](Frame f) {
        for (auto &c : f.cells)
            if ((c.attr & 32) || (c.fg & 0xffffff) == (c.bg & 0xffffff)) {
                c.ch = U' ';
                c.mark[0] = c.mark[1] = 0;
            }
        for (auto &im : f.images)
            if (im)
                for (int y = std::max(0, im->y); y < std::min(f.rows, im->y + im->rows); ++y)
                    for (int x = std::max(0, im->x); x < std::min(f.cols, im->x + im->cols); ++x)
                        f.cells[y * f.cols + x] = Cell{};
        return contents(f);
    };
    std::vector<uint32_t> pixels[2], lastPixels[2];
    auto getPixels = [](App *a, std::vector<uint32_t> &data) {
        data.clear();
        return a->renderer->capture(a->visible, a->size.cw, a->size.ch, data) && !data.empty();
    };
    auto samePixels = [&](App *a, const std::vector<uint32_t> &expected) {
        std::vector<uint32_t> actual;
        return getPixels(a, actual) && actual == expected;
    };
    bool armed = false;
    bool denied = false, receiving = false, bothSeen = false, passedFiles = false;
    ULONGLONG completedAt = 0;
    auto startRecording = [&](int i) {
        if (recorded[i])
            return;
        prior[i] = contents(pages[i]->visible);
        expectedText[i] = visibleText(pages[i]->visible);
        getPixels(pages[i], pixels[i]);
        recorded[i] = pages[i]->beginRecord(i ? "tel.rly" : "ssh.rly");
    };
    for (;;) {
        MSG msg{};
        if (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT)
                break;
            if ((msg.message == WM_CLOSE && msg.hwnd == frame) || msg.message == HostGone) {
                stop = true;
                continue;
            }
            if (host.key(msg))
                continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else
            host.waitUI(10);
        auto now = GetTickCount64();
        if (now - last < 60)
            continue;
        last = now;
        if (pages[0]->live && pages[1]->live)
            overlap = true;
        if (pages[0]->unread || pages[1]->unread)
            background = true;
        std::string cmd;
        if (!local) {
            std::ifstream f("action");
            if (f && std::getline(f, cmd)) {
                f.close();
                fs::remove("action");
            }
            if (cmd == "stop")
                stop = true;
            if (cmd == "record") {
                startRecording(0);
                startRecording(1);
            }
            if (cmd == "end") {
                pages[0]->endRecord();
                pages[1]->endRecord();
            }
        }
        if (now - start > (local ? 15000 : 135000))
            stop = true;
        std::ofstream stat("status");
        stat << "seconds=" << (now - start) / 1000 << " active=" << host.current << " overlap=" << overlap
             << " unread=" << background << " manualQuestions=" << questions << "\n";
        for (int i = 0; i < 2; i++) {
            auto a = pages[i];
            auto text = contents(a->visible);
            bool ready = text.find(i ? L"READY TEL" : L"READY SSH") != text.npos;
            if (local && a->loginFlow.active() && !a->canRecord())
                denied = true;
            if (!local && cmd.size() > 1 && cmd[0] == '0' + i) {
                host.show(i, false);
                // A one-shot, operator-approved download to an empty private folder.
                // Never enable this on Telnet. No received file is opened or executed.
                if (cmd.substr(1) == "arm" && i == 0 && a->board.ssh && a->live &&
                    a->board.host == L"nightlinebbs.com" && fs::create_directory("received")) {
                    a->endRecord();
                    a->loginFlow.abort();
                    armed = true;
                }
                if (cmd.substr(1) == "down" && a->live)
                    a->send("\x1b[B");
                if (cmd.substr(1) == "rec")
                    startRecording(i);
                if (cmd.substr(1) == "bye" && a->link) {
                    a->stopping = true;
                    a->link->stop();
                }
                if (cmd.substr(1) == "end")
                    a->endRecord();
                if (cmd.substr(1) == "abort")
                    a->loginFlow.abort();
                if (cmd[1] == 'k' && cmd.size() == 3 && a->live) {
                    SendMessageW(a->hwnd, WM_CHAR, cmd[2] == '|' ? '\r' : cmd[2], 1);
                }
            }
            if (!local && i == 0 && armed && a->files.offered && a->live && !a->files.active()) {
                armed = false;
                a->files.offered = false;
                a->files.queueApproved(Protocol::Zmodem, false, false, {fs::absolute("received")});
                host.manager.open(host);
            }
            if (local && ready && a->live && !recorded[i])
                startRecording(i);
            if (recorded[i] && a->writing && text != prior[i])
                changed[i] = true;

            stat << i << " live=" << a->live << " received=" << a->received.load()
                 << " busy=" << a->files.active() << " offer=" << a->files.offered.load()
                 << " draws=" << a->presentedSerial << " login=" << bytes(a->loginFlow.status())
                 << " writing=" << a->writing << " changed=" << changed[i] << " "
                 << bytes(a->renderer->name()) << (a->link ? "" : " closed") << "\n";
            if (!local && a->live && !a->files.active()) {
                // Test-only inspection of public prompts and approved QA screens.
                std::ofstream out(i ? "tel-screen" : "ssh-screen");
                out << bytes(text);
            }
            if (stop && a->link && !a->stopping) {
                a->loginFlow.abort();
                a->stopping = true;
                a->link->stop();
            }
        }
        for (int i = 0; i < 2; i++)
            if (recorded[i] && pages[i]->writing) {
                // Retain the last complete frame before stopping in local QA.
                if (!stop && local)
                    getPixels(pages[i], lastPixels[i]);
            }
        if (local && recorded[0] && recorded[1] && !recordAt) {
            recordAt = now;
            for (int i = 0; i < 2; ++i) {
                host.show(i, false);
                if (byKey) {
                    BYTE state[256]{}, none[256]{};
                    GetKeyboardState(state);
                    SetKeyboardState(none);
                    MSG key{pages[i]->hwnd, WM_KEYDOWN, VK_F1, 1};
                    bool handled = host.key(key);
                    SetKeyboardState(state);
                    check(handled, "macro dispatch");
                } else {
                    auto page = pages[i];
                    std::wstring error;
                    auto program = script::parse(i ? "wait 4 \"READY TEL\"\ntext \"b\"\nstop"
                                                   : "wait 4 \"READY SSH\"\ntext \"a\"\nstop",
                                                 error);
                    check(bool(program), "parse test menu");
                    page->desk.program = program;
                    page->desk.filename = L"Loopback.relay";
                    page->scriptView();
                    check(page->desk.overlay &&
                              contents(page->desk.review).find(L"READY") != std::wstring::npos,
                          "review");
                    SendMessageW(page->hwnd, WM_CHAR, '!', 1);
                    page->send("!");
                    page->menu({10, 10}); // local review must block the status popup too
                    check(page->localKey(VK_ESCAPE, 0, false) && !page->desk.overlay, "close review");
                    check(page->scriptFlow.begin(*program), "start test plan");
                }
            }
        }
        if (local && recordAt && now - recordAt >= 750 && changed[0] && changed[1] && !receiving && !stop) {
            receiving = true;
            for (int i = 0; i < 2; i++) {
                auto a = pages[i];
                a->endRecord();
                auto dir = fs::current_path() / (i ? "tel-files" : "ssh-files");
                fs::create_directory(dir);
                a->receiveFiles(ReceiveBase, {dir});
            }
            host.manager.open(host);
            bothSeen = host.manager.rows.size() == 2 && host.transfers->snapshot(true).size() == 2;
        }
        if (local && receiving && !completedAt && host.transfers->snapshot(true).empty()) {
            host.manager.refresh(true);
            auto &rows = host.manager.rows;
            passedFiles = bothSeen && rows.size() == 2 && rows[0].tab != rows[1].tab &&
                          ListView_GetItemCount(host.manager.list) == 2;
            for (auto &r : rows)
                passedFiles &=
                    r.phase == TransferPhase::Successful && r.files == 1 && r.bytes == 128 && r.wire >= 128;
            for (int i = 0; i < 2; i++) {
                std::ifstream f(i ? "tel-files/download.bin" : "ssh-files/download.bin", std::ios::binary);
                std::string data{std::istreambuf_iterator<char>(f), {}};
                passedFiles &= data == std::string(128, i ? 'T' : 'S');
            }
            host.manager.command(IDCANCEL);
            completedAt = now;
        }
        if (completedAt && now - completedAt > 220)
            stop = true;
        if (!pages[0]->link && !pages[1]->link)
            break;
    }
    bool ok = overlap && !questions && (!local || passedFiles);
    std::ofstream result("result");
    if (!local) {
        for (const auto &row : host.transfers->snapshot())
            result << "transfer=" << bytes(row.protocol) << " bytes=" << row.bytes << " files=" << row.files
                   << " complete=" << (row.phase == TransferPhase::Successful) << "\n";
    }
    if (local) {
        auto a = calling::Stats(ssh), b = calling::Stats(tel);
        calling::Pixels data;
        bool previews = calling::load(ssh, true, data) == byKey && !calling::load(tel, true, data);
        bool history = a.calls == 1 && b.calls == 1 && a.received > 0 && b.received > 0;
        result << "history=" << history << " previews=" << previews << " macros=" << byKey << "\n";
        ok &= history && previews;
    }
    if (local)
        result << "twoActive=" << bothSeen << " bothReceived=" << passedFiles << " sshKey=" << byKey << "\n";
    result << "split=" << split << " overlap=" << overlap << " unread=" << background
           << " manualQuestions=" << questions << " recordingBlockedDuringLogin=" << denied << "\n";
    for (int i = 0; i < 2; i++) {
        auto a = pages[i];
        result << i << " rx=" << a->received.load() << " login=" << bytes(a->loginFlow.status())
               << " recorded=" << recorded[i] << " changed=" << changed[i];
        if (recorded[i]) {
            fs::path path = i ? "tel.rly" : "ssh.rly";
            auto replay = host.add();
            if (replay && replay->openReplay(path)) {
                replay->replay.pause(true);
                replay->replay.seek(0);
                replay->playTick();
                matched[i] = samePixels(replay, pixels[i]);
                const bool visibleMatch = contents(replay->visible) == expectedText[i];
                result << " visibleText=" << visibleMatch
                       << " textEqual=" << (contents(replay->visible) == prior[i])
                       << " pixels=" << pixels[i].size() << " exact=" << matched[i];
                matched[i] &= visibleMatch;
                replay->replay.seek(replay->replay.duration());
                replay->playTick();
                auto final = contents(replay->visible);
                if (local)
                    matched[i] &= samePixels(replay, lastPixels[i]);
                if (local)
                    matched[i] &= final.find(i ? L"OK TEL" : L"OK SSH") != final.npos &&
                                  final.find(L"fixture") == final.npos;
                result << " duration=" << replay->replay.duration() << " bytes=" << fs::file_size(path)
                       << " replay=" << matched[i];
            }
        }
        result << "\n";
        if (local)
            ok &= matched[i] && changed[i] && denied && (split || background) &&
                  a->loginFlow.state() == login::State::Done;
        else
            ok &= matched[i];
    }
    bool erased = !ssh.ssh || (Vault::forget(ssh) && !Vault::exists(ssh));
    if (byKey)
        erased &= SshKey::forget(ssh) && !SshKey::assigned(ssh) && fs::exists("ephemeral.key");
    result << "erased=" << erased << "\n";
    result.close();
    host.shutdown();
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT)
            break;
        DispatchMessageW(&msg);
    }
    return ok && erased ? 0 : 4;
} catch (const std::exception &e) {
    std::ofstream("failure") << e.what();
    return 2;
}
