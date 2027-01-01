#pragma once
// Included after App. The frame owns the sessions. Each session window retains
// its terminal, connection, input modes, transfer worker and rendering surface.
struct TabHost {
    HWND hwnd{};
    std::shared_ptr<TransferLog> transfers = std::make_shared<TransferLog>();
    TransferManager<TabHost> manager;
    uint64_t sequence = 0;
    std::vector<std::unique_ptr<App>> tabs;
    int current = -1, hover = -1;
    bool quitting = false, full = false;
    HFONT font{};
    WINDOWPLACEMENT placement{sizeof(placement)};
    std::wstring lastStrip;
    std::wstring title;
    ~TabHost() {
        if (font)
            DeleteObject(font);
    }
    App *active() const { return current < 0 || current >= int(tabs.size()) ? nullptr : tabs[current].get(); }
    int px(int v) const { return MulDiv(v, GetDpiForWindow(hwnd), 96); }
    int bar() const { return full ? 0 : px(40); }
    int width() const {
        RECT rc{};
        GetClientRect(hwnd, &rc);
        return std::max(px(34), std::min(px(224), (int(rc.right) - px(48)) / std::max(1, int(tabs.size()))));
    }
    std::wstring label(const App &app) const {
        if (app.replay.active())
            return L"Replay";
        if (app.landing)
            return app.desk.page == 1 ? L"Offline mail" : app.desk.page == 2 ? L"Scripts" : L"Boards";
        auto &b = app.board;
        return !b.name.empty() ? b.name : b.host;
    }
    void poll() {
        // Repaint only when a label, a status indicator or the active tab changes.
        std::wstring next(1, wchar_t(current + 1));
        for (auto &p : tabs) {
            next += label(*p);
            next += wchar_t(1 + int(p->live) + 2 * int(p->recorder.active()) + 4 * int(p->unread) +
                            8 * int(p->replay.active()));
        }
        if (next != lastStrip) {
            lastStrip = std::move(next);
            update();
        }
    }
    void update() {
        RECT r{};
        GetClientRect(hwnd, &r);
        r.bottom = bar();
        InvalidateRect(hwnd, &r, FALSE);
        if (auto a = active()) {
            auto t = label(*a) + L"   ·   TAF Relay";
            if (a->recorder.active())
                t = L"REC    " + t;
            if (t != title) {
                title = t;
                SetWindowTextW(hwnd, t.c_str());
            }
        }
    }
    App *primary{}, *secondary{};
    bool stacked = false, dragging = false;
    int ratio = 500;
    RECT divider{};
    int locate(const App *page) const {
        for (size_t i = 0; i < tabs.size(); ++i)
            if (tabs[i].get() == page)
                return int(i);
        return -1;
    }
    bool paired(const App *page) const { return page && (page == primary || page == secondary); }
    void split(bool rows) {
        auto a = active();
        if (!a || quitting)
            return;
        if (!primary) {
            App *other = nullptr;
            for (size_t n = 1; n < tabs.size(); ++n) {
                auto p = tabs[(current + n) % tabs.size()].get();
                if (!p->closing && IsWindow(p->hwnd)) {
                    other = p;
                    break;
                }
            }
            if (!other)
                other = add();
            if (!other || other == a)
                return;
            primary = a;
            secondary = other;
        }
        stacked = rows;
        layout();
    }
    void pane(int cmd) {
        if (cmd == SplitAcross || cmd == SplitDown)
            split(cmd == SplitDown);
        else if (primary && cmd == OtherPane)
            show(locate(active() == primary ? secondary : primary));
        else if (cmd == OnePane) {
            primary = secondary = nullptr;
            layout();
        }
    }
    void waitUI(DWORD timeout) {
        HANDLE clocks[2]{};
        App *owners[2]{};
        DWORD count = 0;
        for (auto p : {primary ? primary : active(), secondary})
            if (p && p->retryClock && p->retryPending) {
                clocks[count] = p->retryClock;
                owners[count++] = p;
            }
        auto i = MsgWaitForMultipleObjectsEx(count, clocks, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (i < count)
            owners[i]->retryPaint();
    }
    void layout() {
        if (IsIconic(hwnd))
            return;
        if (active())
            active()->unread = false;
        RECT r{};
        GetClientRect(hwnd, &r);
        if (primary)
            InvalidateRect(hwnd, &divider, FALSE);
        r.top = bar();
        RECT left = r, right = r;
        divider = {};
        if (primary) {
            auto &hi = stacked ? left.bottom : left.right;
            auto &lo = stacked ? right.top : right.left;
            const int gap = px(7);
            int span = std::max(1, int(hi - lo) - gap);
            int minimum = std::min(span / 2, stacked ? px(134) : px(150));
            hi = lo + std::clamp(MulDiv(span, ratio, 1000), minimum, span - minimum);
            lo = hi + gap;
            divider = r;
            (stacked ? divider.top : divider.left) = hi;
            (stacked ? divider.bottom : divider.right) = lo;
            InvalidateRect(hwnd, &divider, FALSE);
        }
        for (auto &a : tabs) {
            if (!a->hwnd || !IsWindow(a->hwnd))
                continue;
            bool visible = primary ? paired(a.get()) : active() == a.get();
            bool shown = GetWindowLongPtrW(a->hwnd, GWL_STYLE) & WS_VISIBLE;
            if (!visible) {
                if (shown)
                    ShowWindow(a->hwnd, SW_HIDE);
                continue;
            }
            bool changed = a->fullscreen != full;
            a->fullscreen = full;
            auto box = a.get() == secondary ? right : left;
            RECT old{};
            GetWindowRect(a->hwnd, &old);
            MapWindowPoints(HWND_DESKTOP, hwnd, (LPPOINT)&old, 2);
            if (!EqualRect(&old, &box))
                SetWindowPos(a->hwnd, nullptr, box.left, box.top, std::max(1L, box.right - box.left),
                             std::max(1L, box.bottom - box.top), SWP_NOZORDER | SWP_NOACTIVATE);
            else if (changed)
                a->layout();
            if (!shown)
                ShowWindow(a->hwnd, SW_SHOWNOACTIVATE);
            a->unread = false;
        }
        update();
    }
    void show(int index, bool focus = true) {
        if (index < 0 || index >= int(tabs.size()) || !IsWindow(tabs[index]->hwnd) || tabs[index]->closing)
            return;
        auto next = tabs[index].get();
        auto old = active();
        if (old && old != next && IsWindow(old->hwnd)) {
            old->keys.release();
            old->releaseRip();
            if (GetCapture() == old->surface)
                ReleaseCapture();
        }
        if (primary && !paired(next))
            (old == secondary ? secondary : primary) = next;
        current = index;
        layout();
        if (focus && GetFocus() != next->hwnd)
            SetFocus(next->hwnd);
        InvalidateRect(next->surface, nullptr, FALSE);
    }
    App *add() {
        if (quitting)
            return nullptr;
        if (tabs.size() >= 12) {
            MessageBoxW(hwnd, L"This window has 12 tabs. Open another window with Ctrl+Shift+N.", L"Relay",
                        MB_ICONINFORMATION);
            return nullptr;
        }
        auto page = std::make_unique<App>();
        page->host = hwnd;
        page->tabID = ++sequence;
        page->files.attach(transfers, page->tabID);
        auto h = CreateWindowExW(0, L"Relay.Native", L"Relay session",
                                 WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 1, 1, hwnd, nullptr,
                                 GetModuleHandleW(nullptr), page.get());
        if (!h)
            return nullptr;
        tabs.push_back(std::move(page));
        layout();
        show(int(tabs.size() - 1));
        return active();
    }
    void close(int index) {
        if (index < 0 || index >= int(tabs.size()))
            return;
        auto &a = *tabs[index];
        if (!a.closing && IsWindow(a.hwnd))
            a.stop(true);
    }
    void remove(App *dead) {
        auto it = std::find_if(tabs.begin(), tabs.end(), [&](auto &p) { return p.get() == dead; });
        if (it == tabs.end() ||
            reinterpret_cast<App *>(GetWindowLongPtrW((*it)->hwnd, GWLP_USERDATA)) == dead)
            return;
        int n = int(it - tabs.begin());
        bool focus = n == current;
        App *survivor = nullptr;
        if (paired(dead)) {
            survivor = dead == primary ? secondary : primary;
            primary = secondary = nullptr;
        }
        tabs.erase(it);
        if (n < current)
            --current;
        if (tabs.empty()) {
            current = -1;
            DestroyWindow(hwnd);
            return;
        }
        if (survivor && !quitting && !survivor->closing && IsWindow(survivor->hwnd)) {
            if (focus)
                current = -1;
            show(locate(survivor), focus);
            return;
        }
        if (focus) {
            current = -1;
            if (!quitting)
                for (int i = 0; i < int(tabs.size()); ++i) {
                    auto index = (std::min(n, int(tabs.size() - 1)) + i) % int(tabs.size());
                    if (IsWindow(tabs[index]->hwnd) && !tabs[index]->closing) {
                        show(index);
                        break;
                    }
                }
        }
        update();
    }
    void shutdown() {
        if (quitting)
            return;
        for(auto &tab:tabs)
            if(tab->desk.post.pending()){
                if(!tab->confirmDiscard(L"Discard all unsaved QWK replies in this window? Choose No to export them first."))return;
                break;
            }
        int calls = 0;
        for (auto &p : tabs)
            calls += bool(p->link);
        if (calls && MessageBoxW(hwnd,
                                 (L"Close all tabs and disconnect " + std::to_wstring(calls) +
                                  L" call(s)? Recordings will be finalized.")
                                     .c_str(),
                                 L"Exit Relay", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return;
        quitting = true;
        for (auto &p : tabs) {
            if (!IsWindow(p->hwnd))
                continue;
            p->closing = true;
            if (p->link) {
                p->scriptFlow.abort();
                p->loginFlow.abort();
                p->stopping = true;
                p->link->stop();
            } else
                DestroyWindow(p->hwnd);
        }
    }
    void toggle() {
        full = !full;
        if (full) {
            GetWindowPlacement(hwnd, &placement);
            MONITORINFO info{sizeof(info)};
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info);
            auto r = info.rcMonitor;
            SetWindowLongPtrW(hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN);
            SetWindowPos(hwnd, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED);
        } else {
            SetWindowLongPtrW(hwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN);
            SetWindowPlacement(hwnd, &placement);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
        }
        layout();
    }
    void draw() {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        RECT strip{};
        GetClientRect(hwnd, &strip);
        strip.bottom = bar();
        auto fill = [&](RECT r, COLORREF color) {
            SetDCBrushColor(dc, color);
            FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
        };
        fill(strip, RGB(12, 18, 29));
        if (primary) {
            fill(divider, RGB(33, 48, 68));
            auto grip = divider;
            auto &start = stacked ? grip.left : grip.top;
            auto &end = stacked ? grip.right : grip.bottom;
            auto mid = (start + end) / 2;
            start = mid - px(18);
            end = mid + px(18);
            InflateRect(&grip, stacked ? 0 : -px(2), stacked ? -px(2) : 0);
            fill(grip, dragging ? RGB(86, 240, 200) : RGB(133, 159, 192));
        }
        auto old = SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        auto text = [&](RECT r, const std::wstring &value, bool center, COLORREF color) {
            SetTextColor(dc, color);
            DrawTextW(dc, value.c_str(), -1, &r,
                      DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                          (center ? DT_CENTER : DT_LEFT));
        };
        const int step = width(), h = bar();
        if (h) {
            int x = 0;
            for (int i = 0; i < int(tabs.size()); ++i, x += step) {
                auto &a = *tabs[i];
                bool on = i == current;
                fill({x + 1, px(3), x + step - 1, h}, on           ? RGB(34, 48, 68)
                                                      : i == hover ? RGB(28, 39, 56)
                                                                   : RGB(19, 28, 43));
                if (on)
                    fill({x + 1, h - px(2), x + step - 1, h}, RGB(86, 240, 200));
                else if (paired(&a))
                    fill({x + 1, h - px(2), x + step - 1, h}, RGB(110, 152, 230));
                bool rec = a.recorder.active();
                COLORREF led = rec                 ? RGB(255, 103, 105)
                               : a.unread          ? RGB(255, 202, 114)
                               : a.live            ? RGB(86, 240, 200)
                               : a.replay.active() ? RGB(175, 151, 255)
                                                   : RGB(120, 143, 174);
                if (step >= px(72)) {
                    fill({x + px(10), h / 2 - px(3), x + px(16), h / 2 + px(3)}, led);
                    auto name = label(a);
                    if (rec)
                        name = L"REC  " + name;
                    text({x + px(22), 1, x + step - px(26), h}, name, false,
                         on ? RGB(240, 249, 255) : RGB(178, 193, 215));
                    text({x + step - px(25), 0, x + step - 1, h}, L"×", true, RGB(171, 187, 207));
                } else
                    text({x + 1, 0, x + step - 1, h}, std::to_wstring(i + 1), true, led);
            }
            text({x + px(2), 0, x + px(42), h}, L"+", true, RGB(107, 239, 207));
        }
        SelectObject(dc, old);
        EndPaint(hwnd, &ps);
    }
    bool key(MSG &m) {
        if (manager.route(m))
            return true;
        auto a = active();
        if (!a || (m.hwnd != hwnd && m.hwnd != a->hwnd && m.hwnd != a->surface))
            return false;
        if (m.message != WM_KEYDOWN && m.message != WM_SYSKEYDOWN && m.message != WM_KEYUP &&
            m.message != WM_SYSKEYUP)
            return false;
        if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) {
            bool repeat = (m.lParam & (1LL << 30)) != 0;
            auto mod = mods();
            auto v = m.wParam;
            if ((mod == 4 || mod == 5) && v == VK_TAB) {
                int n = int(tabs.size());
                show((current + n + (mod == 5 ? -1 : 1)) % n);
                return true;
            }
            if (mod == 2 && v >= '1' && v <= '9') {
                if (!repeat)
                    show(int(v - '1'));
                return true;
            }
            if (mod == 5 && (v == 'T' || v == 'Q')) {
                if (!repeat) {
                    if (v == 'T')
                        add();
                    else
                        close(current);
                }
                return true;
            }
        }
        return a->key(m);
    }
    void renewFont() {
        if (font)
            DeleteObject(font);
        font = CreateFontW(-px(14), 0, 0, 0, FW_MEDIUM, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                           L"Segoe UI");
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto t = (TabHost *)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (m == WM_NCCREATE) {
            t = (TabHost *)reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams;
            t->hwnd = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)t);
        }
        if (!t)
            return DefWindowProcW(h, m, w, l);
        switch (m) {
        case WM_CREATE: {
            BOOL dark = TRUE;
            DwmSetWindowAttribute(h, 20, &dark, sizeof(dark));
            t->renewFont();
            SetTimer(h, 8, 400, nullptr);
            return t->add() ? 0 : -1;
        }
        case WM_TIMER:
            if (w == 8)
                t->poll();
            return 0;
        case WM_SIZE:
            t->layout();
            return 0;
        case WM_MOUSEWHEEL:
            if (!t->tabs.empty()) {
                int n = int(t->tabs.size());
                t->show((t->current + n + (GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1)) % n);
            }
            return 0;
        case WM_SETFOCUS:
            if (t->active())
                SetFocus(t->active()->hwnd);
            return 0;
        case HostPane:
            t->pane(int(w));
            return 0;
        case HostFocus: {
            auto page = reinterpret_cast<App *>(l);
            if (t->paired(page) && page != t->active())
                t->show(t->locate(page), false);
            return 0;
        }
        case WM_SETCURSOR:
            if ((HWND)w == h && LOWORD(l) == HTCLIENT && t->primary) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(h, &pt);
                if (t->dragging || PtInRect(&t->divider, pt)) {
                    SetCursor(LoadCursorW(nullptr, t->stacked ? IDC_SIZENS : IDC_SIZEWE));
                    return TRUE;
                }
            }
            break;
        case WM_LBUTTONDOWN:
            if (t->primary && PtInRect(&t->divider, {GET_X_LPARAM(l), GET_Y_LPARAM(l)})) {
                SetCapture(h);
                t->dragging = true;
                InvalidateRect(h, &t->divider, FALSE);
            }
            return 0;
        case WM_CAPTURECHANGED:
            t->dragging = false;
            InvalidateRect(h, &t->divider, FALSE);
            return 0;
        case WM_MOUSEMOVE: {
            if (t->dragging && t->primary) {
                RECT box{};
                GetClientRect(h, &box);
                int span = (t->stacked ? box.bottom - t->bar() : box.right) - t->px(7);
                int pos = t->stacked ? GET_Y_LPARAM(l) - t->bar() : GET_X_LPARAM(l);
                if (span > 0)
                    t->ratio = std::clamp(MulDiv(pos - t->px(7) / 2, 1000, span), 200, 800);
                t->layout();
                return 0;
            }
            int i = GET_X_LPARAM(l) / t->width();
            if (i != t->hover) {
                t->hover = i;
                t->update();
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, h, 0};
                TrackMouseEvent(&track);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            t->hover = -1;
            t->update();
            return 0;
        case WM_LBUTTONUP:
        case WM_MBUTTONUP:
        case WM_RBUTTONUP: {
            if (t->dragging && m == WM_LBUTTONUP) {
                ReleaseCapture();
                return 0;
            }
            int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l), step = t->width(), n = int(t->tabs.size());
            if (x < 0 || y < 0 || y >= t->bar())
                return 0;
            int i = x / step;
            if (x >= step * n) {
                if (x < step * n + t->px(44) && m == WM_LBUTTONUP)
                    t->add();
                return 0;
            }
            if (m == WM_MBUTTONUP || (m == WM_LBUTTONUP && step >= t->px(72) && x % step > step - t->px(25)))
                t->close(i);
            else {
                t->show(i);
                if (m == WM_RBUTTONUP && t->active()) {
                    POINT pt{x, y};
                    ClientToScreen(h, &pt);
                    t->active()->menu(pt);
                }
            }
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            t->draw();
            return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO *>(l)->ptMinTrackSize = {t->px(600), t->px(455)};
            return 0;
        case WM_DPICHANGED: {
            RECT r = *reinterpret_cast<RECT *>(l);
            t->renewFont();
            SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            t->layout();
            return 0;
        }
        case HostTransfers:
            if (!t->quitting)
                t->manager.open(*t);
            return 0;
        case HostAdd:
            t->add();
            return 0;
        case HostDrop:
            for (int i = 0; i < int(t->tabs.size()); ++i)
                if (t->tabs[i].get() == reinterpret_cast<App *>(l)) {
                    t->close(i);
                    break;
                }
            return 0;
        case HostGone:
            t->remove(reinterpret_cast<App *>(l));
            return 0;
        case HostFull:
            t->toggle();
            return 0;
        case WM_CLOSE:
            t->shutdown();
            return 0;
        case WM_DESTROY:
            KillTimer(h, 8);
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
};
