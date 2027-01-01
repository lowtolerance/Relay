#pragma once
// Included after App inside namespace relay. This dialog is owned by the
// frame and stays usable while network workers in other tabs are running.
template <class Host> struct TransferManager {
    HWND window{}, list{};
    Host *owner = nullptr;
    uint64_t seen = 0;
    std::vector<std::pair<uint64_t, uint64_t>> pages;
    std::wstring label(const TransferRow &row) const {
        for (size_t i = 0; i < pages.size(); ++i)
            if (pages[i].first == row.tab && pages[i].second == row.session)
                return std::to_wstring(i + 1) + L"   " + row.board;
        return L"—   " + row.board;
    }
    bool refreshing = false;
    std::vector<TransferRow> rows;
    int px(int value) const { return MulDiv(value, GetDpiForWindow(window), 96); }
    App *page(const TransferRow &row) const {
        for (auto &a : owner->tabs)
            if (a->tabID == row.tab && a->files.session() == row.session && !a->closing)
                return a.get();
        return nullptr;
    }
    int selected() const { return ListView_GetNextItem(list, -1, LVNI_SELECTED); }
    TransferRow *selectedRow() {
        int i = selected();
        return i >= 0 && i < int(rows.size()) ? &rows[i] : nullptr;
    }
    static std::wstring amount(uint64_t bytes) {
        if (bytes < 1024)
            return std::to_wstring(bytes) + L" B";
        auto divisor = bytes < 1048576 ? 1024ULL : 1048576ULL;
        return std::to_wstring(bytes / divisor) + L"." + std::to_wstring((bytes % divisor) * 10 / divisor) +
               (divisor == 1024 ? L" KiB" : L" MiB");
    }
    static std::wstring progress(const TransferRow &row) {
        std::wstring result = amount(row.bytes);
        if (row.total)
            result += L" / " + amount(row.total);
        return result;
    }
    static std::wstring state(const TransferRow &r) {
        if (r.phase == TransferPhase::Queued)
            return L"Queued";
        if (r.phase == TransferPhase::Successful)
            return L"Complete";
        if (r.phase == TransferPhase::Cancelled)
            return L"Cancelled";
        if (r.phase == TransferPhase::Interrupted)
            return L"Disconnected";
        if (r.phase == TransferPhase::Failed)
            return L"Failed";
        if (r.total)
            return std::to_wstring(std::min<uint64_t>(100, 100 * r.bytes / r.total)) + L"%";
        return r.result;
    }
    static uint64_t elapsed(const TransferRow &r) { return (r.ended ? r.ended : GetTickCount64()) - r.began; }
    static std::wstring speed(const TransferRow &r) {
        auto ms = elapsed(r);
        return ms && r.wire ? amount(r.wire * 1000 / ms) + L"/s" : L"—";
    }
    void buttons() {
        auto r = selectedRow();
        auto p = owner->active();
        bool has = r && page(*r);
        EnableWindow(GetDlgItem(window, MG_SWITCH), has);
        EnableWindow(GetDlgItem(window, MG_CANCEL), has && r->active());
        bool canStart =
            p && p->live && !p->stopping && !p->files.active() && !p->choosing && !p->loginFlow.active();
        for (int id : {MG_SEND, MG_RECV})
            EnableWindow(GetDlgItem(window, id), canStart);
        std::wstring bottom = canStart ? L"Upload and Receive use " + p->board.display()
                                       : L"Choose an idle, connected tab to start a transfer.";
        SetDlgItemTextW(window, 851, bottom.c_str());
        std::wstring line = rows.empty() ? L"Choose a protocol on the board, then start a transfer here."
                                         : L"Select a transfer for details.";
        if (r) {
            line = (r->upload ? L"Upload to " : L"Download from ") + r->board + L"   ·   " + r->file + L"\r\n" +
                   r->result + L"   ·   " + std::to_wstring(r->files) + L" completed   ·   " +
                   std::to_wstring(r->bytes) + L" bytes in current file   ·   " +
                   std::to_wstring(elapsed(*r) / 1000) + L" s" +
                   (has ? L"" : L"   ·   Original session closed");
        }
        SetDlgItemTextW(window, MG_DETAIL, line.c_str());
    }
    void columns() {
        RECT r{};
        GetClientRect(list, &r);
        int width = std::max(1, int(r.right) - px(4));
        int percent[] = {22, 10, 11, 21, 15, 11, 10};
        for (int i = 0; i < 7; i++)
            ListView_SetColumnWidth(list, i, width * percent[i] / 100);
    }
    void refresh(bool force = false) {
        auto log = owner->transfers;
        auto version = log->version();
        std::vector<std::pair<uint64_t, uint64_t>> now;
        for (const auto &a : owner->tabs)
            now.emplace_back(a->tabID, a->files.session());
        if (!force && version == seen && pages == now) {
            buttons();
            return;
        }
        seen = version;
        pages = std::move(now);
        auto focus = selectedRow();
        uint64_t keep = focus ? focus->id : 0;
        int top = ListView_GetTopIndex(list);
        rows = log->snapshot();
        auto running = std::count_if(rows.begin(), rows.end(), [](auto &r) { return r.active(); });
        auto finished = rows.size() - running;
        auto summary = std::to_wstring(running) + L" active     ·     " + std::to_wstring(finished) +
                       L" finished     ·     All tabs in this window";
        SetDlgItemTextW(window, MG_SUMMARY, summary.c_str());
        EnableWindow(GetDlgItem(window, MG_CLEAR), finished != 0);
        if (IsDlgButtonChecked(window, MG_ACTIVE) == BST_CHECKED)
            rows.resize(running);
        refreshing = true;
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        // Preserve selection by job ID when rows move or the filter changes.
        int sel = -1;
        while (ListView_GetItemCount(list) > int(rows.size()))
            ListView_DeleteItem(list, ListView_GetItemCount(list) - 1);
        for (int i = 0; i < int(rows.size()); ++i) {
            auto &r = rows[i];
            if (r.id == keep)
                sel = i;
            std::wstring text[] = {label(r),    r.upload ? L"Upload" : L"Receive",
                                   r.protocol,  r.file.empty() ? L"Waiting…" : r.file,
                                   progress(r), speed(r),
                                   state(r)};
            if (i >= ListView_GetItemCount(list)) {
                LVITEMW item{};
                item.mask = LVIF_TEXT;
                item.iItem = i;
                item.pszText = text[0].data();
                ListView_InsertItem(list, &item);
            }
            for (int j = 0; j < 7; ++j)
                ListView_SetItemText(list, i, j, text[j].data());
        }
        ListView_SetItemState(list, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        if (sel < 0 && !keep && !rows.empty())
            sel = 0;
        if (sel >= 0)
            ListView_SetItemState(list, sel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        if (top >= 0 && top < int(rows.size()))
            ListView_EnsureVisible(list, top, FALSE);
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, FALSE);
        refreshing = false;
        buttons();
    }
    void layout() {
        RECT rc{};
        GetClientRect(window, &rc);
        int w = rc.right, h = rc.bottom, margin = px(14), button = px(29);
        auto set = [&](int id, int x, int y, int width, int height) {
            MoveWindow(GetDlgItem(window, id), x, y, std::max(width, 1), std::max(height, 1), TRUE);
        };
        set(MG_SUMMARY, margin, px(13), w - px(170), px(22));
        set(MG_ACTIVE, w - px(125), px(10), px(110), px(25));
        set(MG_LIST, margin, px(43), w - 2 * margin, h - px(193));
        set(MG_DETAIL, margin, h - px(141), w - 2 * margin, px(46));
        int y = h - px(87);
        set(MG_PROTOCOL, margin, y, px(116), px(185));
        set(MG_SEND, px(138), y, px(92), button);
        set(MG_RECV, px(236), y, px(92), button);
        set(MG_SWITCH, w - px(366), y, px(96), button);
        set(MG_CANCEL, w - px(263), y, px(126), button);
        set(MG_CLEAR, w - px(130), y, px(116), button);
        set(851, margin, h - px(38), w - px(163), px(23));
        set(IDCANCEL, w - px(130), h - px(44), px(116), button);
        columns();
    }
    void jump() {
        if (auto row = selectedRow()) {
            auto a = page(*row);
            if (!a)
                return;
            for (size_t i = 0; i < owner->tabs.size(); i++)
                if (owner->tabs[i].get() == a) {
                    ShowWindow(window, SW_HIDE);
                    owner->show(int(i));
                    SetForegroundWindow(owner->hwnd);
                    break;
                }
        }
    }
    void command(int id) {
        if (id == IDCANCEL) {
            ShowWindow(window, SW_HIDE);
            SetForegroundWindow(owner->hwnd);
            return;
        }
        if (id == MG_CLEAR)
            owner->transfers->clearFinished();
        if (id == MG_SWITCH || id == IDOK) {
            jump();
            return;
        }
        if (id == MG_CANCEL) {
            if (auto r = selectedRow(); r && r->active()) {
                auto copy = *r;
                if (MessageBoxW(
                        window,
                        (L"Cancel this " + copy.protocol + L" transfer on " + copy.board + L"?\n\n" + copy.file)
                            .c_str(),
                        L"Cancel transfer", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES)
                    if (auto a = page(copy))
                        a->files.cancelIf(copy.id);
            }
        }
        if (id == MG_SEND || id == MG_RECV) {
            int p = int(SendDlgItemMessageW(window, MG_PROTOCOL, CB_GETCURSEL, 0, 0));
            auto a = owner->active();
            if (p >= 0 && p < 5 && a && a->live && !a->files.active() && !a->loginFlow.active() &&
                !a->stopping && !a->choosing) {
                ShowWindow(window, SW_HIDE);
                a->receiveFiles((id == MG_SEND ? SendBase : ReceiveBase) + p);
                if (IsWindow(window))
                    ShowWindow(window, SW_SHOW);
            }
        }
        if (window)
            refresh(true);
    }
    static INT_PTR CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        auto self = reinterpret_cast<TransferManager *>(GetWindowLongPtrW(h, DWLP_USER));
        if (msg == WM_INITDIALOG) {
            self = reinterpret_cast<TransferManager *>(l);
            self->window = h;
            self->list = GetDlgItem(h, MG_LIST);
            SetWindowLongPtrW(h, DWLP_USER, l);
            ListView_SetExtendedListViewStyle(self->list,
                                              LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
            int i = 0;
            for (auto text :
                 {L"Tab / board", L"Direction", L"Protocol", L"File", L"Progress", L"Wire rate", L"Status"}) {
                LVCOLUMNW col{};
                col.mask = LVCF_WIDTH | LVCF_TEXT;
                col.cx = 100;
                col.pszText = const_cast<wchar_t *>(text);
                ListView_InsertColumn(self->list, i++, &col);
            }
            for (auto text : protocolNames)
                SendDlgItemMessageW(h, MG_PROTOCOL, CB_ADDSTRING, 0, (LPARAM)text);
            SendDlgItemMessageW(h, MG_PROTOCOL, CB_SETCURSEL, 3, 0);
            self->layout();
            self->refresh(true);
            SetTimer(h, 1, 250, nullptr);
            return TRUE;
        }
        if (!self)
            return FALSE;
        switch (msg) {
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {self->px(740), self->px(373)};
            return TRUE;
        case WM_SIZE:
            self->layout();
            return TRUE;
        case WM_TIMER:
            if (IsWindowVisible(h))
                self->refresh();
            return TRUE;
        case WM_CLOSE:
            self->command(IDCANCEL);
            return TRUE;
        case WM_DESTROY:
            KillTimer(h, 1);
            self->list = self->window = nullptr;
            return TRUE;
        case WM_COMMAND:
            self->command(LOWORD(w));
            return TRUE;
        case WM_NOTIFY: {
            auto info = reinterpret_cast<NMHDR *>(l);
            if (info->idFrom != MG_LIST || self->refreshing)
                return FALSE;
            if (info->code == LVN_ITEMCHANGED)
                self->buttons();
            if (info->code == NM_DBLCLK)
                self->jump();
            return FALSE;
        }
        }
        return FALSE;
    }
    void open(Host &host) {
        owner = &host;
        if (!window) {
            INITCOMMONCONTROLSEX init{sizeof(init), ICC_LISTVIEW_CLASSES};
            if (!InitCommonControlsEx(&init) ||
                !CreateDialogParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ID_MANAGER), owner->hwnd, proc,
                                    (LPARAM)this)) {
                MessageBoxW(host.hwnd, L"Unable to open file transfers.", L"Relay", MB_OK | MB_ICONERROR);
                return;
            }
        }
        refresh(true);
        ShowWindow(window, SW_SHOW);
        SetForegroundWindow(window);
        SetFocus(list);
    }
    bool route(MSG &msg) {
        return window && IsWindowVisible(window) && (msg.hwnd == window || IsChild(window, msg.hwnd)) &&
               IsDialogMessageW(window, &msg);
    }
};
