#pragma once
#include "transfers.hpp"
#include "config.hpp"
#include "transfer_log.hpp"
#include <deque>
#include <atomic>
#include <mutex>
#include <shobjidl.h>
#include <wrl/client.h>
namespace relay {
constexpr UINT Offer = WM_APP + 10;
constexpr int SendBase = 2200, ReceiveBase = 2210, AbortFiles = 2220, Transfers = 2221;
inline constexpr const wchar_t *protocolNames[] = {L"XMODEM", L"YMODEM", L"YMODEM-G", L"ZMODEM", L"Kermit"};
class FilePanel {
    using Path = std::filesystem::path;
    struct Request {
        Protocol protocol;
        bool upload = false, resume = false;
        std::vector<Path> paths;
    };
    std::mutex mutex;
    std::deque<Request> requests;
    std::deque<std::wstring> history;
    std::wstring progress;
    std::atomic<bool> cancel{false};
    std::atomic<bool> hasWork{false};
    // Only the network worker touches these during a call.
    ZDetector detect;
    Transfer engine;
    bool started = false;
    ULONGLONG expiresAt = 0, nextUpdate = 0, nextOffer = 0;
    Request current;
    std::wstring peer;
    std::shared_ptr<TransferLog> ledger;
    uint64_t tabID = 0, call = 0, wire = 0;
    TransferRow entry;
    bool connected = false;
    // Lock order is always FilePanel then TransferLog. The UI snapshots
    // the log before asking a specific FilePanel to act on an ID.
    void report(TransferPhase phase, std::wstring message) {
        if (!ledger || !entry.id || !entry.active())
            return;
        entry.phase = phase;
        entry.result = std::move(message);
        if (!entry.active())
            entry.ended = GetTickCount64();
        ledger->post(entry);
    }
    void update(TransferPhase endState = TransferPhase::Failed) {
        if (!started)
            return;
        auto now = GetTickCount64();
        if (engine.active() && now < nextUpdate)
            return;
        nextUpdate = now + 140;
        auto text = std::wstring(protocolNames[int(current.protocol)]) + L"   " + wide(engine.status()) +
                    L"   " + wide(engine.name()).substr(0, 80) + L"   " + std::to_wstring(engine.done());
        if (engine.total())
            text += L" / " + std::to_wstring(engine.total());
        text += L" bytes";
        std::lock_guard g(mutex);
        if (ledger) {
            entry.file = wide(engine.name()).substr(0, 180);
            entry.bytes = engine.done();
            entry.total = engine.total();
            entry.files = unsigned(engine.completed());
            entry.wire = wire;
            report(engine.active()    ? TransferPhase::Running
                   : engine.success() ? TransferPhase::Successful
                                      : endState,
                   endState == TransferPhase::Interrupted ? L"Disconnected" : wide(engine.status()));
        }
        if (engine.active()) {
            progress = text + L"   ·   Esc cancels";
            return;
        }
        started = false;
        progress = endState == TransferPhase::Cancelled ? L"Transfer cancelled" : text;
        expiresAt = now + 5000;
        if (!ledger) {
            history.push_front(peer + L"   " + (current.upload ? L"↑ " : L"↓ ") + text + L"   (" +
                               std::to_wstring(engine.completed()) + L" files)");
            if (history.size() > 48)
                history.pop_back();
        }
        hasWork = !requests.empty();
    }
    static std::vector<Path> pick(HWND owner, bool upload, Protocol p) {
        using Microsoft::WRL::ComPtr;
        ComPtr<IFileOpenDialog> picker;
        if (FAILED(
                CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&picker))))
            return {};
        DWORD flags = FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT | FOS_PATHMUSTEXIST;
        if (!upload)
            flags |= FOS_PICKFOLDERS;
        else
            flags |= FOS_FILEMUSTEXIST | (p == Protocol::Xmodem ? 0 : FOS_ALLOWMULTISELECT);
        if (FAILED(picker->SetOptions(flags)))
            return {};
        std::wstring title = protocolNames[int(p)];
        title += upload ? L" — choose files to upload" : L" — choose a download folder";
        picker->SetTitle(title.c_str());
        picker->SetOkButtonLabel(upload ? L"Upload" : L"Receive here");
        if (FAILED(picker->Show(owner)))
            return {};
        ComPtr<IShellItemArray> items;
        DWORD n = 0;
        if (FAILED(picker->GetResults(&items)) || FAILED(items->GetCount(&n)) || n > 256)
            return {};
        std::vector<Path> paths;
        for (DWORD i = 0; i < n; i++) {
            ComPtr<IShellItem> item;
            PWSTR s = nullptr;
            if (FAILED(items->GetItemAt(i, &item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &s)))
                return {};
            paths.emplace_back(s);
            CoTaskMemFree(s);
        }
        return paths;
    }

  public:
    std::atomic<bool> offered{false};
    bool active() const { return hasWork.load(); }
    std::wstring status() {
        std::lock_guard g(mutex);
        return hasWork || GetTickCount64() < expiresAt ? progress : L"";
    }
    void show(HWND h) {
        std::wstring log;
        {
            std::lock_guard g(mutex);
            if (hasWork)
                log = progress + L"\n\n";
            for (auto &entry : history)
                log += entry + L"\n";
        }
        MessageBoxW(h, log.empty() ? L"No transfers in this window yet." : log.c_str(),
                    L"Transfer history  /  Most recent first", MB_OK | MB_ICONINFORMATION);
    }
    void attach(std::shared_ptr<TransferLog> log, uint64_t id) {
        ledger = std::move(log);
        tabID = id;
    }
    uint64_t session() const { return call; }
    bool cancelIf(uint64_t id) {
        std::lock_guard g(mutex);
        if (!id || entry.id != id || !entry.active() || !hasWork)
            return false;
        cancel = true;
        return true;
    }
    void reset(Sender tx, std::wstring label) {
        std::lock_guard g(mutex);
        if (hasWork)
            report(TransferPhase::Interrupted, L"Disconnected");
        entry = {};
        wire = 0;
        ++call;
        connected = true;
        engine = Transfer{};
        engine.send = [this, tx = std::move(tx)](std::string_view data) {
            if (current.upload)
                wire += data.size();
            tx(data);
        };
        peer = std::move(label);
        nextOffer = 0;
        detect.reset();
        cancel = false;
        offered = false;
        hasWork = false;
        started = false;
        requests.clear();
        progress.clear();
        current = {};
    }
    void stop() { cancel = true; }
    void finish() {
        if (engine.active())
            engine.cancel();
        update(TransferPhase::Interrupted);
        std::lock_guard g(mutex);
        connected = false;
        report(TransferPhase::Interrupted, L"Disconnected");
        requests.clear();
        hasWork = false;
    }
    void choose(HWND h, int cmd, const std::function<bool()> &connected, std::vector<Path> files = {}) {
        bool up = cmd < ReceiveBase;
        Protocol p = Protocol(cmd - (up ? SendBase : ReceiveBase));
        if (!connected() || active())
            return;
        if (files.empty())
            files = pick(h, up, p);
        if (files.empty() || !connected())
            return;
        if (up) {
            std::wstring text = L"Send " + std::to_wstring(files.size()) + L" file(s) to " + peer + L" using " +
                                protocolNames[int(p)] + L"?\n\n" + files.front().wstring();
            if (MessageBoxW(h, text.c_str(), L"Confirm upload", MB_YESNO | MB_DEFBUTTON2) != IDYES)
                return;
        }
        bool resume = false;
        if (!up && p == Protocol::Zmodem) {
            int answer = MessageBoxW(h,
                                     L"Resume matching partial downloads if the sender verifies their "
                                     L"contents?\n\nExisting complete files will be kept.",
                                     L"ZMODEM receive", MB_YESNOCANCEL | MB_DEFBUTTON2);
            if (answer == IDCANCEL)
                return;
            resume = answer == IDYES;
        }
        if (!connected())
            return;
        queueApproved(p, up, resume, std::move(files));
    }
    // UI owner only. Call after approving the direction, target and selection.
    void queueApproved(Protocol p, bool up, bool resume, std::vector<Path> files) {
        if (files.empty() || files.size() > 256 || (!up && files.size() != 1))
            return;
        std::lock_guard g(mutex);
        if (hasWork || !connected || unsigned(p) >= std::size(protocolNames))
            return;
        entry = {};
        if (ledger) {
            entry.tab = tabID;
            entry.session = call;
            entry.board = peer;
            entry.upload = up;
            entry.began = GetTickCount64();
            entry.protocol = protocolNames[int(p)];
            if (up)
                entry.file = files.front().filename().wstring().substr(0, 180);
            entry.result = L"Preparing";
            ledger->insert(entry);
        }
        progress = L"Preparing transfer…";
        cancel = false;
        requests.push_back({p, up, resume, std::move(files)});
        hasWork = true;
    }
    // Called only by the worker, before parsing any incoming terminal bytes.
    void tick(bool writable) {
        if (!hasWork)
            return;
        if (cancel.exchange(false)) {
            if (engine.active())
                engine.cancel();
            if (started) {
                update(TransferPhase::Cancelled);
                return;
            }
            std::lock_guard g(mutex);
            report(TransferPhase::Cancelled, L"Cancelled");
            requests.clear();
            hasWork = false;
            progress = L"Transfer cancelled";
            expiresAt = GetTickCount64() + 3000;
            return;
        }
        if (!started) {
            {
                std::lock_guard g(mutex);
                if (requests.empty())
                    return;
                current = std::move(requests.front());
                requests.pop_front();
            }
            started = true;
            wire = 0;
            nextUpdate = 0;
            detect.reset();
            if (current.upload)
                engine.upload(current.protocol, std::move(current.paths));
            else
                engine.download(current.protocol, current.paths.front(), current.resume);
        }
        engine.tick(writable);
        update();
    }
    std::string_view receive(HWND hwnd, std::string_view s) {
        if (engine.active()) {
            auto count = engine.feed(s);
            if (!current.upload)
                wire += count;
            s.remove_prefix(count);
            update();
        }
        if (!s.empty() && !hasWork && detect.feed(s) && GetTickCount64() >= nextOffer &&
            !offered.exchange(true)) {
            nextOffer = GetTickCount64() + 15000;
            PostMessageW(hwnd, Offer, 0, 0);
        }
        return s;
    }
};
} // namespace relay
