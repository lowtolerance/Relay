// Included inside App. None of the artwork, keys or local filenames are
// forwarded to the terminal or written into the tab's recording.
void artAction(int id) {
    if (desk.page != 3 || !localView() || desk.overlay)
        return;
    auto &browser = desk.arts;
    desk.searching = false;
    if (id >= 320 && id < 320 + art::maxRows) {
        int index = browser.first + id - 320;
        if (unsigned(index) < browser.hits.size()) {
            if (index == browser.cursor)
                id = 302;
            browser.cursor = index;
        }
    }
    switch (id) {
    case 300:
    case 301: {
        auto path = art::choose(host ? host : hwnd, id == 301);
        if (!path.empty() && localView() && desk.page == 3 &&
            !(id == 301 ? browser.loadFolder(path) : browser.openFile(path)))
            alert(id == 301 ? L"Choose a local folder with .ans, .asc, .nfo or .diz files up to 2 MiB."
                            : L"Choose a readable local ANSI or CP437 text file up to 2 MiB.");
        break;
    }
    case 302:
        if (browser.load() && !gallery::open(host ? host : hwnd, browser.path()))
            alert(L"Could not open the artwork player.");
        break;
    case 303:
        desk.searching = true;
        break;
    case 304:
        browser.sort();
        break;
    case 305:
    case 306:
        browser.move(id == 305 ? 1 : -1);
        break;
    case 307:
        browser.samples();
        break;
    case 308:
        browser.details = !browser.details;
        break;
    }
    welcome();
}
bool artKey(WPARAM key) {
    switch (key) {
    case 'O': artAction(300); break;
    case 'F': artAction(301); break;
    case VK_RETURN:
    case VK_SPACE: artAction(302); break;
    case VK_OEM_2: artAction(303); break;
    case 'S': artAction(304); break;
    case VK_RIGHT: artAction(305); break;
    case VK_LEFT: artAction(306); break;
    case 'R': artAction(307); break;
    case 'I': artAction(308); break;
    }
    return true;
}
