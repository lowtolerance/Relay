// Disposable native profiles only. Captures isolated D3D terminal surfaces.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <iostream>
static HRESULT scratch(HWND, int, HANDLE, DWORD, LPWSTR out) {
    auto n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW scratch
#include "../src/main.cpp"
#undef SHGetFolderPathW
using namespace relay;
namespace fs = std::filesystem;
#include "save_dialog.inc"
int main(int argc, char **argv) try {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    auto module = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpfnWndProc = wndProc;
    wc.lpszClassName = L"Relay.Native";
    check(RegisterClassW(&wc), "Native");
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc), "Surface");
    wc.lpszClassName = L"Relay.Tabs";
    wc.lpfnWndProc = TabHost::proc;
    check(RegisterClassW(&wc), "Tabs");
    TabHost host;
    HWND win = CreateWindowExW(WS_EX_NOACTIVATE, L"Relay.Tabs", L"Relay 0.11   /   Interface QA",
                               WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, 10, 15, 1180, 806, nullptr, nullptr,
                               module, &host);
    check(win && host.active(), "window");
    ShowWindow(win, SW_SHOWNOACTIVATE);
    auto &a = *host.active();
    auto &view = a.desk;
    check(!view.failed && a.localView() && view.matches.size() >= 13, "load JSX and board data");
    auto checkPage = [&](const char *name) {
        UpdateWindow(a.surface);
        std::vector<uint32_t> pixel;
        int w = a.size.cols * a.size.cw, h = a.size.rows * a.size.ch;
        check(a.renderer->capture(a.visible, a.size.cw, a.size.ch, pixel), "capture");
        auto png = capture::png(pixel, w, h);
        check(!png.empty(), "png");
        std::ofstream(std::string(name) + ".png", std::ios::binary) << png;
        std::cout << name << " " << w << " x " << h << " " << bytes(a.renderer->name()) << " "
                  << view.regions.size() << " actions\n";
    };
    auto key = [&](int k) {
        MSG m{a.hwnd, WM_KEYDOWN, WPARAM(k), 1};
        check(host.key(m), "key");
    };
    auto click = [&](int id) {
        for (auto r : view.regions)
            if (r.id == id) {
                auto pos = MAKELPARAM(r.x * a.size.cw + 1, r.y * a.size.ch + 1);
                SendMessageW(a.surface, WM_LBUTTONDOWN, MK_LBUTTON, pos);
                SendMessageW(a.surface, WM_LBUTTONUP, 0, pos);
                return;
            }
        throw std::runtime_error("missing target " + std::to_string(id));
    };
    std::cout << std::unitbuf;
    checkPage("boards");
    auto type = [&](std::wstring_view text) {
        for (auto c:text)SendMessageW(a.hwnd, WM_CHAR,c,1);
    };
#include "tour.inc"
    auto transition = [&](int kind) {
        BOOL on=TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&on,0);
        if(!on){check(!view.scene.active(),"Windows reduced motion");return;}
        check(view.scene.kind==kind, "selected motion");
        view.scene.began=GetTickCount64()-view.scene.duration/2;
        a.advanceTransition();
        a.paint();
        check(!view.scene.blended.cells.empty() && view.scene.previous>=0,"transition frame");
        std::vector<uint32_t> pixels;
        check(a.renderer->capture(view.scene.blended, a.size.cw, a.size.ch, pixels), "animated pixels");
        view.scene.began=GetTickCount64()-view.scene.duration-20;
        a.advanceTransition();
        check(!view.scene.active(),"transition complete");
        std::cout<<"PASS real D3D transition "<<kind<<" pixels "<<pixels.size()<<"\n";
    };
    key(VK_F8);
    transition(1);
    check(view.page==4 && !view.failed,"settings");
    click(521);
    click(542);
    click(552);
    click(510);
    check(settings::load().theme==1 && settings::load().motion==2 && settings::load().duration==260,"settings disk");
    checkPage("settings");
    key('H');
    for(char c:std::string("A4F7ED"))key(c);
    key(VK_RETURN);
    check(view.settings.current(true).custom==0xa4f7ed,"custom color");
    key(VK_ESCAPE);
    transition(2);
    check(view.page==0 && settings::load().custom!=0xa4f7ed,"cancel accent");
    checkPage("orchid");
    key(VK_F5);
    transition(2);
    check(view.page==3 && view.arts.files.size()==4,"art starter set");
    click(321);
    check(view.arts.info.title=="Meridian" && a.visible.images.size()==1,"preview");
    checkPage("art");
    click(308);
    check(view.arts.details && a.visible.images.empty(),"credits");
    click(308);
    click(303);
    type(L"TID");
    key(VK_RETURN);
    check(view.arts.hits.size()==1 && view.arts.info.title=="Tidal","art search");
    checkPage("tidal");
    key(VK_RETURN);
    auto player=FindWindowW(L"Relay.Gallery",nullptr);
    DWORD pid=0;
    if(player)GetWindowThreadProcessId(player,&pid);
    check(player && pid==GetCurrentProcessId(),"ANSI player");
    SendMessageW(player,WM_CLOSE,0,0);
    key(VK_F8);
    click(540);click(510);key(VK_F2);
    check(!view.scene.active(),"motion off");
    key(VK_F8);click(511);click(510);key(VK_F2);
    check(settings::load().theme==0,"reset");
    std::cout<<"PASS saved theme, RGB preview, motion, reset, ANSI preview, filter, credits and player\n";
    click(101);
    check(view.cursor == 1, "row hit");
    click(15);
    for (auto c : std::wstring(L"nightline ssh"))
        SendMessageW(a.hwnd, WM_CHAR, c, 1);
    check(view.matches.size() == 1 && view.target().ssh, "search route");
    key(VK_RETURN);
    key('S');
    click(12);
    check(view.matches.size() == 1 && view.target().favorite, "favorite");
    key(VK_ESCAPE);
    key(VK_TAB);
    check(view.filter == 1, "filter");
    auto data = fs::path([] {
                    wchar_t b[4096]{};
                    GetModuleFileNameW(nullptr, b, 4096);
                    return std::wstring(b);
                }())
                    .parent_path()
                    .parent_path();
    click(2);
    check(view.page == 1, "QWK navigation");
    std::wstring error;
    check(view.mail.open(data / "assets" / "Northstar.qwk", error), "open QWK");
    a.welcome();
    checkPage("mail");
    check(contents(a.visible).find(L"last ferry") != std::wstring::npos, "message preview");
    auto &message = view.mail.packet.messages[view.mail.hits[0]];
    message.isPrivate = true;
    a.welcome();
    check(contents(a.visible).find(L"last ferry") == std::wstring::npos &&
              contents(a.visible).find(L"Private message") != std::wstring::npos, "private excerpt withheld");
    message.isPrivate = false;
    a.welcome();
    click(28);
    check(view.mail.reading && contents(a.visible).find(L"After the last call") != std::wstring::npos,
          "message");
    checkPage("reading");
    key('R');
    check(view.post.composing(),"reply");
    type(L"I do. I read the art conference on the way home.");
    key(VK_RETURN);key(VK_RETURN);
    type(L"See you on the next ferry.");
    checkPage("reply");
    key(VK_F9);
    check(view.post.pending() && view.post.queue.size()==1 && view.post.mode==2,"queue");
    checkPage("outbox");
    key(VK_RETURN);key(VK_END);
    type(L"!");
    key(VK_F9);
    check(view.post.queue.size()==1 && view.post.queue.at(0).body.find(L"!")!=std::wstring::npos,"edit");
    auto dest=fs::current_path()/"NORTH.REP";
    if(argc==2 && std::string_view(argv[1])=="--dialogs"){
        SaveDialogTest::run(a,dest,true);
        check(view.post.queue.size()==1 && !fs::exists(dest),"cancel keeps queued letter");
        std::cout<<"PASS cancel export leaves Outbox intact\n";
        SaveDialogTest::run(a,dest,false);
        check(fs::file_size(dest)>128,"native export");
        std::cout<<"PASS export through Windows Save dialog\n";
    }else check(view.post.exportPacket(view.mail.packet,dest,error) && fs::file_size(dest)>128,"export");
    check(!view.post.pending(),"export clears queue");
    key(VK_ESCAPE);
    std::cout<<"PASS QWK compose, queue, edit and export NORTH.REP\n";
    key('T');
    check(view.mail.current()->number != 407, "thread");
    key('P');
    check(view.mail.current()->number == 407, "parent");
    key(VK_ESCAPE);
    key(VK_DELETE);
    check(!view.mail.loaded, "mail closed");
    key(VK_F4);
    check(view.page == 2 && view.loadScript(data / "Relay-Example.relay", error), "review file");
    a.welcome();
    checkPage("scripts");
    check(view.program && !a.scriptFlow.active() && !a.link, "preview has no effects");
    key(VK_F2);
    key(VK_ESCAPE);
    host.split(false);
    check(host.primary && host.secondary && !host.secondary->desk.failed, "smaller panes");
    checkPage("compact");
    host.pane(OnePane);
    check(!a.link && !view.failed, "offline only");
    std::cout << "PASS native TAF view, controls, search, favorites, QWK, threads, script and split panes\n";
    host.shutdown();
    MSG m{};
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE) && m.message != WM_QUIT)
        DispatchMessageW(&m);
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL hub " << e.what() << "\n";
    return 1;
}
