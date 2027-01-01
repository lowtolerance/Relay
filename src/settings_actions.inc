// App-local routing. The menu, preview and keyboard share the same action ids.
void settingsAction(int id) {
    if (desk.page != 4 || desk.overlay || !landing)
        return;
    auto &center = desk.settings;
    if (center.editing) {
        if (id >= 570 && id < 586)
            center.digit(id - 570);
        else if (id == 562 && !center.code.empty())
            center.code.pop_back();
        else
            center.choose(id);
    } else if (id == 510) {
        auto saved = center.save();
        if (saved == settings::SaveResult::conflict)
            alert(L"Workspace settings changed in another tab or window. Close Settings and reopen it to see the latest choices.");
        else if (saved != settings::SaveResult::ok)
            alert(L"Could not save the workspace. Your changes are still in preview.");
    } else if (id == 512) {
        center.discard();
        localAction(1);
        return;
    } else if (id == 513) {
        start();
        return;
    } else if (id == 514) {
        auto selected = desk.target();
        if (!selected.valid())
            alert(L"Select a board on the Boards page first.");
        else
            prefs::edit(host ? host : hwnd, selected);
    } else {
        center.choose(id);
    }
    welcome();
}
bool settingsKey(WPARAM key, unsigned mod, bool repeat) {
    auto &center = desk.settings;
    if (key >= VK_F1 && key <= VK_F12)
        return false;
    if (center.editing) {
        if (key == VK_BACK)
            settingsAction(562);
        else if (!repeat) {
            if (key == VK_ESCAPE)
                settingsAction(561);
            else if (key == VK_RETURN)
                settingsAction(560);
            else if (key >= '0' && key <= '9')
                settingsAction(570 + int(key - '0'));
            else if (key >= VK_NUMPAD0 && key <= VK_NUMPAD9)
                settingsAction(570 + int(key - VK_NUMPAD0));
            else if (key >= 'A' && key <= 'F')
                settingsAction(580 + int(key - 'A'));
        }
        return true;
    }
    if (key == VK_UP || key == VK_DOWN)
        center.move(key == VK_UP ? -1 : 1);
    else if (key == VK_TAB)
        center.row = (center.row + ((mod & 1) ? 4 : 1)) % 5;
    else if (key == VK_HOME || key == VK_END)
        center.row = key == VK_HOME ? 0 : 4;
    else if (key == VK_LEFT || key == VK_RIGHT)
        center.change(key == VK_LEFT ? -1 : 1);
    else if (repeat)
        return true;
    else if (key == VK_RETURN || key == VK_SPACE)
        center.change(1);
    else {
        switch (key) {
        case 'H': settingsAction(538); break;
        case 'S': settingsAction(510); break;
        case 'R': settingsAction(511); break;
        case VK_ESCAPE: settingsAction(512); break;
        case 'D': settingsAction(513); break;
        case 'K': settingsAction(514); break;
        default: break;
        }
        return true;
    }
    welcome();
    return true;
}
