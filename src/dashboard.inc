// Implemented inside App. Local UI state and terminal state never share
// an input stream, even while a script is being reviewed during a call.
bool localView() const {
    return (landing && !desk.failed) || desk.overlay;
}
void closeReview() {
    desk.overlay = false;
    desk.review = {};
    desk.page = 0;
    desk.held = 0;
    desk.searching = false;
    renderer->resize();
    applyStyle();
    statusBar();
}
#include "motion.inc"
#include "settings_actions.inc"
#include "art_actions.inc"
#include "reply_actions.inc"
void welcome() {
    endTransition();
    Frame before;
    if(landing && !desk.overlay && desk.drawnPage>=0 && desk.drawnPage!=desk.page &&
       desk.drawnPage!=1 && desk.drawnPage!=2 && !desk.failed)
        before=visible;
    desk.drawnPage=landing?desk.page:-1;
    bool ok =
        desk.render(desk.overlay ? desk.review : visible, size.cols, size.rows, ++generation, live, board);
    if (!ok) {
        if (desk.overlay)
            closeReview();
        else
            fallback();
        notice = L"Local TAF view unavailable. Ctrl+Shift+D opens the directory.";
    }
    if(ok)animateFrom(std::move(before));
    statusBar();
    InvalidateRect(surface, nullptr, FALSE);
}
void scriptView() {
    if (desk.overlay) {
        closeReview();
        return;
    }
    if (!landing) {
        if (!live || stopping || files.active() || loginFlow.active() || replay.active()) {
            alert(L"Wait for login and transfers to finish, or open Scripts in a new tab.");
            return;
        }
        if (scriptFlow.active()) {
            alert(L"Press Esc to stop the current script first.");
            return;
        }
        keys.release();
        releasePointer();
        clearSelection();
        releaseRip();
        desk.overlay = true;
        renderer->style(0, 0);
        renderer->resize();
    }
    desk.page = 2;
    desk.searching = false;
    desk.held = 0;
    welcome();
}
void runScript() {
    auto ready = [&] {
        return desk.overlay && desk.program && live && link && !stopping && !closing && !files.active() &&
               !mode.kitty && !loginFlow.active() && !scriptFlow.active() && !offset &&
               !Board::commodore(board.profile) && board.profile != 5;
    };
    if (!ready()) {
        alert(L"Open a script in an active text session after login. Exit scrollback, file transfers, Kitty "
              L"keyboard, PETSCII and ATASCII first.");
        return;
    }
    auto call = callId;
    auto msg = L"Run " + desk.filename + L" on " + board.display() + L"?\n\nUp to " +
               std::to_wstring(desk.program->sends()) +
               L" commands can be sent to the remote board. Only run scripts you have reviewed and trust. "
               L"Esc stops the script.";
    if (board.cleartext())
        msg += L"\n\nThis connection is unencrypted.";
    if (MessageBoxW(host ? host : hwnd, msg.c_str(), L"Run menu script",
                    MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES ||
        call != callId || !ready())
        return;
    if (scriptFlow.begin(*desk.program))
        closeReview();
}
void localAction(int id) {
    if (!localView() || !id)
        return;
    auto &box = desk.mail;
    if (desk.overlay && id == 1) {
        closeReview();
        return;
    }
    if (desk.overlay && id != 25 && id != 26 && id != 27 && id != 39)
        return;
    desk.searching = false;
    if(desk.page==1 && ((id>=40 && id<=48)|| id>=600)){replyAction(id);return;}
    if(desk.page==1 && desk.post.composing() && id!=39)return;
    if(id>=500 && id<600){settingsAction(id);return;}
    if(desk.page==3 && id>=300 && id<500){artAction(id);return;}
    if (id >= 1 && id <= 3) {
        desk.page = id - 1;
        if (!desk.page) {
            directory = Directory{};
            desk.update(directory);
        }
        if (desk.page == 1)
            box.reading = false;
    } else if (id >= 100) {
        int index = desk.first + id - 100;
        if (!desk.page && unsigned(index) < desk.matches.size()) {
            if (index == desk.cursor) {
                localAction(17);
                return;
            }
            desk.cursor = index;
        } else if (desk.page == 1 && unsigned(index) < box.hits.size()) {
            box.cursor = index;
            box.scroll = 0;
            box.reading = true;
        }
    } else
        switch (id) {
        case 4: desk.page=3; break;
        case 7: desk.page=4; break;
        case 5:
            command(PlayFile);
            return;
        case 6:
            command(Transfers);
            return;
        case 10:
        case 11:
        case 12:
        case 13:
        case 14:
            desk.filter = id == 14 ? (desk.filter + 1) % 4 : id - 10;
            desk.refresh();
            break;
        case 15:
            desk.searching = true;
            break;
        case 16:
            desk.sort = (desk.sort + 1) % 4;
            desk.refresh();
            break;
        case 17: {
            auto b = desk.target();
            if (b.valid())
                start(true, b);
            return;
        }
        case 18:
            if (!desk.matches.empty() && !desk.star())
                alert(L"Unable to update the favorite. Reopen the directory and try again.");
            break;
        case 20:
        case 25: {
            auto path = desk.browse(host ? host : hwnd, id == 25);
            if (path.empty() || !localView())
                return;
            std::wstring error;
            if(id==20 && !discardMail())return;
            if (!(id == 25 ? desk.loadScript(path, error) : box.open(path, error)))
                alert(error);
            else if(id==20)desk.post={};
            break;
        }
        case 21:
            box.cycleArea(1);
            break;
        case 22:
            box.reading = false;
            break;
        case 23:
        case 24:
            box.thread(id == 23);
            break;
        case 26:
            desk.program.reset();
            desk.filename.clear();
            desk.scriptLine = 0;
            break;
        case 27:
            runScript();
            return;
        case 28:
            if (desk.page == 1 && box.current()) {
                box.reading = true;
                box.scroll = 0;
            }
            break;
        case 39:
            command(OnePane);
            return;
        default:
            return;
        }
    welcome();
}
bool localKey(WPARAM key, unsigned mod, bool repeat) {
    if (!localView())
        return false;
    auto &box = desk.mail;
    if(desk.page==1 && desk.post.mode){
        if(desk.post.composing())return replyKey(key,mod,repeat);
        if(replyKey(key,mod,repeat))return true;
        if(key<VK_F1 || key>VK_F8)return true;
    }
    if (desk.searching) {
        if (key == VK_ESCAPE || key == VK_RETURN) {
            if (key == VK_ESCAPE) {
                desk.query().clear();
                desk.refresh();
            }
            desk.searching = false;
            welcome();
            return true;
        }
        if (key == VK_BACK) {
            if (!desk.query().empty())
                desk.query().pop_back();
            desk.refresh();
            welcome();
            return true;
        }
        if (key != VK_UP && key != VK_DOWN && key != VK_TAB)
            return false; // WM_CHAR carries text.
        desk.searching = false;
    }
    if (mod == 5 && (key == 'Z' || key == 'K' || key == 'X' || key == 'Y' || key == 'Q' || key == 'T'))
        return false;
    if (desk.overlay && mod)
        return true;
    if ((mod & 6) != 0)
        return false;
    if(desk.page==4 && settingsKey(key,mod,repeat))return true;
    if (key == VK_UP || key == VK_DOWN || key == VK_PRIOR || key == VK_NEXT || key == VK_HOME ||
        key == VK_END) {
        desk.move(key == VK_UP      ? -1
                  : key == VK_DOWN  ? 1
                  : key == VK_PRIOR ? -desk.height
                  : key == VK_NEXT  ? desk.height
                  : key == VK_HOME  ? -1000000
                                    : 1000000);
        welcome();
        return true;
    }
    if (repeat)
        return true;
    if (key == VK_ESCAPE) {
        if (desk.overlay)
            closeReview();
        else if (desk.page == 1 && box.reading)
            localAction(22);
        else if (desk.page)
            localAction(1);
        else {
            desk.search.clear();
            desk.sort = desk.filter = 0;
            desk.refresh();
            welcome();
        }
        return true;
    }
    if (!desk.overlay && key >= VK_F2 && key <= VK_F8) {
        localAction(int(key - VK_F2) + 1);
        return true;
    }
    if (key == VK_F1) {
        command(Info);
        return true;
    }
    if(desk.page==3)return artKey(key);
    if (key == VK_OEM_2 && desk.page < 2 && (!desk.page || !box.reading)) {
        localAction(15);
        return true;
    }
    if (key == VK_TAB && desk.page < 2) {
        if (!desk.page)
            localAction(10 + (desk.filter + (mod & 1 ? 3 : 1)) % 4);
        else {
            box.cycleArea(mod & 1 ? -1 : 1);
            welcome();
        }
        return true;
    }
    if (!desk.page) {
        if (key == VK_RETURN)
            localAction(17);
        else if (key == 'R')
            localAction(16);
        else if (key == 'S')
            localAction(18);
        else if (key == 'D')
            start();
        else if (key == VK_RIGHT || key == VK_LEFT)
            localAction(10 + (desk.filter + (key == VK_LEFT ? 3 : 1)) % 4);
        else if (key == VK_SPACE)
            localAction(15);
    } else if (desk.page == 1) {
        if (key=='R' && box.reading)localAction(40);
        else if(key=='B' && box.loaded)localAction(43);
        else if (key == 'O' || (key == VK_RETURN && !box.loaded))
            localAction(20);
        else if (key == VK_DELETE) {
            if(!discardMail())return true;
            desk.post={};
            box.close();
            welcome();
        } else if (box.reading) {
            if (key == 'T' || key == 'P')
                localAction(key == 'T' ? 24 : 23);
            else if (key == VK_LEFT || key == VK_RIGHT) {
                box.move(key == VK_LEFT ? -1 : 1);
                welcome();
            } else if (key == VK_BACK)
                localAction(22);
        } else if (key == VK_RETURN && box.current()) {
            box.reading = true;
            box.scroll = 0;
            welcome();
        }
    } else {
        if (key == 'O' || (key == VK_RETURN && !desk.program))
            localAction(25);
        else if (key == VK_DELETE)
            localAction(26);
        else if (key == VK_F9)
            localAction(27);
    }
    return true;
}
bool localChar(wchar_t c) {
    if (!localView())
        return false;
    if(desk.page==1 && desk.post.composing()){
        if(c>=32 && desk.post.insert(c))welcome();
        return true;
    }
    if (desk.searching && c >= 32 && c != 127 && !(c >= 0xd800 && c <= 0xdfff) && desk.query().size() < 96) {
        desk.query() += c;
        desk.refresh();
        welcome();
    }
    return true;
}
