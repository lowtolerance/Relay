// Hidden Relay client for an isolated Nightline and TAF-Retro test instance.
// Build in a matching checkout with tests/rbi-internet.ps1 -BuildOnly.
// Run tests/rbi-internet.ps1 -SkipBuild with the following environment.
// RBI_HOST, RBI_PORT, RBI_USER and RBI_PIN (OpenSSH SHA256), optional temporary
// RBI_PASSWORD. RBI_MODE defaults to ssh. ws/wss append the path to RBI_HOST.
// RBI_BEFORE and RBI_KEYS specify public keys in ms from online and first frame
// respectively, e.g. 500:ENTER,2000:RIGHT:350,3200:X. Never put secrets here.
// RBI_SEARCH at RBI_SEARCH_MS sends /search terms and Enter via the keyboard.
// RBI_SHOTS supplies PNG times in ms from first frame. RBI_TEXT=1 saves local
// text for menu navigation only. RBI_STATE=1 adds public hex to the frame CSV.
// RBI_CHECK=0 permits streams without TAF-Retro's CRC and pad snapshot.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <iostream>
#include <zlib.h>

static HRESULT rbiTestFolder(HWND, int, HANDLE, DWORD, LPWSTR out) {
    auto n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW rbiTestFolder
#include "../src/main.cpp"
#undef SHGetFolderPathW

namespace {
using namespace relay;
std::string env(const char* name, std::string fallback = {}) {
    char buf[8192]{};
    auto n = GetEnvironmentVariableA(name, buf, DWORD(sizeof buf));
    check(n < sizeof buf, "Environment value too long");
    return n ? std::string(buf, n) : fallback;
}
int number(const char* name, int fallback, int low, int high) {
    auto value = std::stoi(env(name, std::to_string(fallback)));
    check(value >= low && value <= high, name);
    return value;
}
std::string pin;
bool pinned = false, answered = false;
LRESULT CALLBACK qaProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == Verify) {
        const auto &actual = *reinterpret_cast<std::string*>(l);
        if (pin.empty() || actual != pin) return FALSE;
        pinned = wndProc(h,m,w,l) != 0;
        return pinned;
    }
    if (m == Ask) {
        auto& req = *reinterpret_cast<Challenge*>(l);
        if (pinned && !answered && req.text.ends_with(L"\nSSH password")) {
            answered = true;
            req.answer = env("RBI_PASSWORD");
            SetEnvironmentVariableA("RBI_PASSWORD",nullptr);
        }
        return 0;
    }
    if (m == AskKey || m == UseSaved || m == Offer || m == BeepMsg) return 0;
    return wndProc(h,m,w,l);
}
struct KeyEvent {
    int at, vk;
    bool up;
};
int keyCode(std::string name) {
    if (name.size() == 1) {
        auto c = name[0];
        if (c >= 'a' && c <= 'z') c -= 32;
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
        if (c == '/') return VK_OEM_2;
        if (c == ' ') return VK_SPACE;
        if (c == '-') return VK_OEM_MINUS;
    }
    static const std::map<std::string,int> names{
        {"ENTER",VK_RETURN},{"SPACE",VK_SPACE},{"TAB",VK_TAB},{"ESC",VK_ESCAPE},
        {"SLASH",VK_OEM_2},{"BACK",VK_BACK},{"UP",VK_UP},{"DOWN",VK_DOWN},
        {"LEFT",VK_LEFT},{"RIGHT",VK_RIGHT},{"F1",VK_F1},{"F2",VK_F2}
    };
    check(names.count(name), "Unsupported keyboard event");
    return names.at(name);
}
struct Plan {
    std::vector<KeyEvent> events;
    size_t index{};
    void add(int at, int vk, int hold) {
        check(at >= 0 && at <= 900000 && hold > 0 && hold <= 60000, "Script timing");
        events.push_back({at,vk,false});
        events.push_back({at+hold,vk,true});
    }
    Plan(const char *name, bool search = false) {
        std::istringstream s(env(name));
        std::string event;
        while (std::getline(s,event,',')) {
            auto a = event.find(':'), b = event.find(':',a+1);
            check(a!=event.npos, "Bad timed key");
            add(std::stoi(event.substr(0,a)),keyCode(event.substr(a+1,b-a-1)),
                b==event.npos?90:std::stoi(event.substr(b+1)));
        }
        if (search && !env("RBI_SEARCH").empty()) {
            int at = number("RBI_SEARCH_MS",2000,0,90000);
            for (char c: "/" + env("RBI_SEARCH")) {
                add(at,keyCode(std::string(1,c)),22);
                at += 55;
            }
            add(at+150,VK_RETURN,80);
        }
        std::stable_sort(events.begin(),events.end(),[](auto a,auto b){return a.at<b.at;});
    }
};
int padBit(int vk) {
    switch(vk) {
    case VK_RIGHT:case 'D':return 128;
    case VK_LEFT:case 'A':return 64;
    case VK_UP:case 'W':return 16;
    case VK_DOWN:case 'S':return 32;
    case VK_RETURN:return 8;
    case VK_TAB:case VK_BACK:return 4;
    case 'Z':case 'J':return 1;
    case VK_SPACE:case 'K':case 'X':return 256;
    default:return 0;
    }
}
void save(const std::string &path, const std::string &content) {
    std::ofstream f(path,std::ios::binary);
    f.write(content.data(),std::streamsize(content.size()));
    check(f.good(),"Writing test capture");
}
uint32_t word(const std::vector<uint8_t>& v, int i) {
    return uint32_t(v[i]) | uint32_t(v[i+1])<<8 | uint32_t(v[i+2])<<16 | uint32_t(v[i+3])<<24;
}
} // namespace

int main() try {
    using namespace relay;
    check(std::filesystem::is_empty(std::filesystem::current_path()),"Need fresh temporary profile");
    const std::map<std::string,int> modes{{"ssh",Board::Ssh},{"telnet",Board::Telnet},
        {"raw",Board::Raw},{"ws",Board::Ws},{"wss",Board::Wss}};
    Board target;
    target.host = wide(env("RBI_HOST"));
    target.setProtocol(modes.at(env("RBI_MODE","ssh")));
    target.port = number("RBI_PORT",0,1,65535);
    if (target.ssh) {
        target.user = wide(env("RBI_USER"));
        pin = env("RBI_PIN");
        check(!target.user.empty() && pin.starts_with("SHA256:") && pin.size()==50,"Missing username or SSH pin");
    }
    check(target.valid(),"Invalid board");
    if (target.ssh) check(writeConfig(L"HostKeys",target.key(),wide(pin).c_str()),"Temporary pin");
    const int seconds = number("RBI_SECONDS",15,1,900), startup = number("RBI_TIMEOUT",20,1,180);
    const int cols = number("RBI_COLS",96,40,180), rows = number("RBI_ROWS",45,20,90);
    const bool traceText = env("RBI_TEXT")=="1", traceState = env("RBI_STATE")=="1";
    const bool verify = env("RBI_CHECK","1")=="1";
    Plan before("RBI_BEFORE",true), game("RBI_KEYS");
    std::vector<int> shots;
    std::istringstream shotList(env("RBI_SHOTS","0," + std::to_string(seconds*330) + "," +
        std::to_string(seconds*660) + "," + std::to_string(seconds*950)));
    std::string val;
    while (std::getline(shotList,val,',')) shots.push_back(std::stoi(val));
    check(shots.size()<=64,"Too many captures");
    std::sort(shots.begin(),shots.end());
    size_t shot = 0;

    check(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)), "COM");
    struct Com { ~Com() { CoUninitialize(); } } com;
    auto mod = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = mod;
    wc.lpfnWndProc = qaProc;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"Relay.Native";
    check(RegisterClassW(&wc), "window class");
    wc.lpszClassName = L"Relay.Surface";
    check(RegisterClassW(&wc), "surface class");
    App app;
    auto win = CreateWindowExW(WS_EX_NOACTIVATE,L"Relay.Native",L"Relay RBI test",
        WS_POPUP | WS_CLIPCHILDREN,0,0,960,640,nullptr,nullptr,mod,&app);
    check(win && app.surface && !IsWindowVisible(win),"Hidden native window");
    check(!resource(ID_RBI).empty() && !app.desk.failed,"Bundled engines");
    app.zoom = 8;
    const int scale = std::clamp(MulDiv(app.zoom, GetDpiForWindow(win), 96), 5, 48);
    const int width = cols*scale, height = rows*2*scale;
    check(SetWindowPos(win,nullptr,0,0,width,height+app.bar,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE),"Size hidden window");
    app.directory.current = target;
    app.audio.enabled = false;
    app.bell = false;
    Renderer offscreen(app.surface,true);
    std::cout << "Hidden " << bytes(target.transport()) << " " << width << "x" << height
              << " " << bytes(app.renderer->name()) << " / " << bytes(offscreen.name()) << std::endl;
    std::ofstream frames("frames.csv"), keys("keys.csv");
    frames << "paint_ms,session,sequence,core_frame,pad,pixel_crc32,expected_crc32,received_bytes,audio_commands,kitty,state_hex\n";
    keys << "send_ms,vk,up,pad_bit,previous_sequence,previous_pad,kitty\n";
    frames << std::fixed << std::setprecision(3);
    keys << std::fixed << std::setprecision(3);
    std::cout << std::fixed << std::setprecision(3);
    auto start = Timer::now();
    auto ms = [&] { return std::chrono::duration<double,std::milli>(Timer::now()-start).count(); };
    app.start(false);
    check(app.link && app.size.cols==cols && app.size.rows==rows,"Grid");
    double online = -1, first = -1, last = -1, maxGap = 0;
    uint32_t prevSeq = 0, prevSession = 0, prevCrc = 0;
    int prevPad = 0, shown = 0, padChanges = 0, visualChanges = 0, mismatches = 0;
    int sessions = 0, d3dMismatch = 0, offscreenOnly = 0;
    uint64_t lastBytes = 0, initialBytes = 0;
    std::map<int,std::pair<bool,double>> pending;
    std::vector<double> replies;
    std::string screen;
    double lastText = -100;
    auto events = [&](Plan& plan, double base, bool playing) {
        while (plan.index<plan.events.size() && ms()-base>=plan.events[plan.index].at) {
            auto e = plan.events[plan.index++];
            int bit = padBit(e.vk);
            LPARAM scan = MapVirtualKeyW(UINT(e.vk),MAPVK_VK_TO_VSC);
            if (e.vk>=VK_LEFT && e.vk<=VK_DOWN) scan |= 256;
            MSG msg{};
            msg.hwnd = win;
            msg.message = e.up ? WM_KEYUP : WM_KEYDOWN;
            msg.wParam = e.vk;
            msg.lParam = 1 | (scan<<16) | (e.up ? LPARAM(3)<<30 : 0);
            auto sent = ms();
            if (!app.key(msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (playing) {
                keys << sent << ',' << e.vk << ',' << e.up << ',' << bit << ',' << prevSeq << ','
                     << prevPad << ',' << app.mode.kitty << '\n';
                if (bit) {
                    pending.erase(bit);
                    if (bool(prevPad & bit)==e.up) pending[bit] = {!e.up,sent};
                }
            }
        }
    };
    while (app.link) {
        app.waitUI(5);
        MSG msg{};
        if (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            check(msg.message!=WM_QUIT,"Unexpected teardown");
            DispatchMessageW(&msg);
        }
        if (!app.link) break;
        double now = ms();
        if (first<0 && now>=startup*1000) break;
        if (first>=0 && now-first>=seconds*1000) break;
        if (!app.live) continue;
        if (online<0) {
            online=now;
            std::cout << "Online at " << online << " ms, SSH pin verified " << pinned << std::endl;
        }
        auto& v = app.visible;
        bool scene = v.images.size()==1 && v.images.front() && v.images.front()->rbi;
        if (!scene) {
            if (traceText && now-lastText>100) {
                auto text=capture::text(v,false);
                if (text.find_first_not_of(" \r\n")!=text.npos && text!=screen) {
                    screen=text;
                    for (auto name: {"RBI_PASSWORD","RBI_USER","RBI_HOST"}) {
                        auto secret=env(name);
                        if (secret.empty()) continue;
                        for (size_t p=0;(p=screen.find(secret,p))!=screen.npos;p+=3) screen.replace(p,secret.size(),"***");
                    }
                    save(first<0?"before.txt":"after.txt",screen);
                }
                lastText=now;
            }
            if (first<0) events(before,online,false);
            else events(game,first,true); // A text menu may need input to resume the scene.
            continue;
        }
        // If the game started before the menu key came up, release it
        // before replaying another press of the same key in the game.
        if (first<0) app.keys.release();
        const auto &im = *v.images.front();
        const auto &f = *im.rbi;
        if (f.session!=prevSession || f.sequence!=prevSeq) {
            auto serial=app.presentedSerial;
            app.paint();
            // A service desktop may clip every GDI scanline in the hidden
            // window. In that case require an explicit offscreen draw.
            if (serial==app.presentedSerial) {
                check(offscreen.draw(v,app.size.cw,app.size.ch,false),"Offscreen draw");
                ++offscreenOnly;
            }
            double painted=ms();
            if (first<0) {
                first=painted;
                initialBytes=app.received.load();
                std::cout << "First RBI at " << first << " ms, " << im.w << "x" << im.h << " sequence "
                          << f.sequence << ", kitty " << app.mode.kitty << std::endl;
            }
            if (last>=0) maxGap=std::max(maxGap,painted-last);
            last=painted;
            lastBytes=app.received.load();
            auto crc=crc32(0,reinterpret_cast<const Bytef*>(im.pixels.data()),uInt(im.pixels.size()*4));
            const auto &state=f.state;
            const bool valid=f.snapshot && state.size()==12 && (word(state,4)>>16)==1;
            uint32_t core=valid?word(state,0):0, expected=valid?word(state,8):0;
            int pad=valid?int(word(state,4)&65535):0;
            if (verify && (!valid || crc!=expected)) ++mismatches;
            if (shown && prevCrc!=crc) ++visualChanges;
            if (f.session!=prevSession) ++sessions;
            if (pad!=prevPad) {
                ++padChanges;
                std::cout << "PAD " << pad << " at " << painted << " ms, core " << core << ", sequence " << f.sequence;
                for (auto i=pending.begin();i!=pending.end();) {
                    if (bool(pad & i->first)!=i->second.first) { ++i; continue; }
                    auto dt=painted-i->second.second;
                    if (i->second.first) replies.push_back(dt);
                    std::cout << " bit " << i->first << (i->second.first?" down ":" up ") << dt << " ms";
                    i=pending.erase(i);
                }
                std::cout << std::endl;
            }
            ++shown;
            prevCrc=crc; prevSeq=f.sequence; prevSession=f.session; prevPad=pad;
            frames << painted << ',' << f.session << ',' << f.sequence << ',' << core << ',' << pad << ','
                   << crc << ',' << expected << ',' << lastBytes << ',' << app.audioCommands.load() << ','
                   << app.mode.kitty << ',';
            if (traceState)
                for (size_t n=0;n<std::min<size_t>(64,state.size());++n)
                    frames << "0123456789abcdef"[state[n]>>4] << "0123456789abcdef"[state[n]&15];
            frames << '\n';
            if (shot<shots.size() && painted-first>=shots[shot]) {
                std::vector<uint32_t> pixels,d3d;
                check(app.renderer->capture(v,app.size.cw,app.size.ch,pixels),"Window capture");
                check(pixels.size()==size_t(width)*height,"Window dimensions");
                if (!offscreen.capture(v,app.size.cw,app.size.ch,d3d) || d3d!=pixels) ++d3dMismatch;
                std::string file="frame-"+std::to_string(++shot)+"-"+std::to_string(f.sequence)+".png";
                auto png=capture::png(pixels,width,height);
                check(!png.empty(),"PNG encoding");
                save(file,png);
            }
        }
        events(game,first,true);
    }
    if (app.link) {
        app.stopping=true;
        app.link->stop();
        while (app.link) {
            app.waitUI(10);
            MSG msg{};
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        }
    }
    if (online<0 || first<0) {
        // The network status is generated locally. Do not print board content.
        std::cerr << "No RBI, " << app.received.load() << " bytes. Status " << app.reason.substr(0,150) << '\n';
    }
    const auto duration=last-first;
    std::cout << "Frames " << shown << ", sessions " << sessions << ", last sequence " << prevSeq
              << ", changed " << visualChanges << ", mismatched " << mismatches << ", PAD changes " << padChanges
              << ", audio commands " << app.audioCommands.load() << ", captures " << shot
              << ", cross-renderer mismatches " << d3dMismatch << ", offscreen-only draws " << offscreenOnly
              << ", duration ms " << duration
              << ", max gap ms " << maxGap << ", total bytes " << app.received.load();
    if (duration>0) std::cout << ", window fps " << (shown-1)*1000/duration
                              << ", post-start B/s " << (lastBytes-initialBytes)*1000/duration;
    std::cout << std::endl;
    if (!replies.empty()) {
        std::sort(replies.begin(),replies.end());
        size_t n=replies.size();
        std::cout << "Keydown to matching pad frame after paint ms, n " << n
                  << ", median " << (replies[(n-1)/2]+replies[n/2])/2 << ", max " << replies.back() << std::endl;
    }
    check(!IsWindowVisible(win) && !app.audio.enabled && !app.audio.submitted,"Hidden, silent client");
    DestroyWindow(win);
    check(!target.ssh || pinned,"SSH pin failed");
    check(shown>=2 && shot && !mismatches && !d3dMismatch,"RBI frame verification");
    if (verify && !game.events.empty()) check(!replies.empty(),"No matching keydown state");
    return 0;
} catch (const std::exception &e) {
    std::cerr << "RBI Internet client error " << e.what() << '\n';
    return 1;
}
