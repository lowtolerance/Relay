// Manual test build, never shipped in the executable. Run in a fresh, private folder.
// Arguments: host port profile [user verified-host-key]. SSH password from stdin only.
// The controller writes commands to "action". No board input is interpreted as a command.
#include <windows.h>
#include <shlobj.h>
#include <iostream>
#include <set>
#include <filesystem>
static HRESULT isolated(HWND,int,HANDLE,DWORD,LPWSTR out) {
    auto n=GetCurrentDirectoryW(MAX_PATH,out);
    return n&&n<MAX_PATH?S_OK:E_FAIL;
}
#define SHGetFolderPathW isolated
#include "../src/main.cpp"
#undef SHGetFolderPathW
#include "session_meter.hpp"
using namespace relay;
static bool trusted=false,offer=false,armed=false;
static unsigned bells=0;
static std::string pass,pin;
static LRESULT CALLBACK testProc(HWND h,UINT m,WPARAM w,LPARAM l) {
    if(m==Verify) return trusted=(!pin.empty() && *reinterpret_cast<std::string*>(l)==pin);
    if(m==Ask) {
        if(trusted) reinterpret_cast<Challenge*>(l)->answer=std::exchange(pass,{});
        return 0;
    }
    if(m==BeepMsg)++bells;
    if(m==Offer){offer=true;return 0;}
    return wndProc(h,m,w,l);
}
int main(int argc,char**argv)try{
    if(argc!=4&&argc!=6)return 1;
    if(!std::filesystem::create_directory("received"))return 2;
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    auto mod=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};wc.hInstance=mod;wc.lpfnWndProc=testProc;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.lpszClassName=L"Relay.Native";check(RegisterClassW(&wc),"Class");
    wc.lpszClassName=L"Relay.Surface";check(RegisterClassW(&wc),"Surface");
    App app;SessionMeter meter;
    Board b;b.host=wide(argv[1]);b.port=std::stoi(argv[2]);b.profile=std::stoi(argv[3]);b.grid=Board::defaultGrid(b.profile);
    b.ssh=argc==6;
    if(b.ssh){b.user=wide(argv[4]);pin=argv[5];std::getline(std::cin,pass);}
    check(b.valid(),"Profile");app.board=app.directory.current=b;
    HWND h=CreateWindowExW(0,L"Relay.Native",L"Relay board test",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,0,0,955,670,nullptr,nullptr,mod,&app);
    check(h&&app.surface,"Window");app.audio.enabled=true;app.bell=true;app.vsync=false;
    ShowWindow(h,SW_SHOWNA);app.start(false);
    auto start=GetTickCount64(),last=start;
    std::wstring status;
    for(;;){
       MSG m{};
       if(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message==WM_QUIT)break;TranslateMessage(&m);DispatchMessageW(&m);}
       else app.waitUI(8);
       auto now=GetTickCount64();
       if(app.audio.submitted.load()) meter.tick(now);
       if(app.link&&now-last<100)continue;
       last=now;
       std::string cmd;
       if(app.live){
         std::ifstream a("action");
         if(a&&std::getline(a,cmd)){a.close();std::filesystem::remove("action");}
         if(cmd=="!ARM") armed=true;
         else if(cmd=="!SEND" && b.host==L"127.0.0.1" && !app.files.active()){
             // Only a known generated fixture can be sent, on loopback.
             if(!std::filesystem::create_directory("outbound"))return 4;
             auto path=std::filesystem::absolute("outbound/RETURN.BIN");
             std::ofstream fixture(path,std::ios::binary);
             for(int i=0;i<32767;++i)fixture.put(char(i&255));
             fixture.close();
             if(!fixture)return 5;
             app.files.queueApproved(Protocol::Zmodem,true,false,{path});
         }
         else if(cmd=="!CLICK" && b.host==L"127.0.0.1"){
             RECT rect{};GetClientRect(app.surface,&rect);
             LPARAM pt=MAKELPARAM(rect.right*50/640,rect.bottom*60/350);
             SendMessageW(app.surface,WM_LBUTTONDOWN,MK_LBUTTON,pt);
             SendMessageW(app.surface,WM_LBUTTONUP,0,pt);
         }
         else if(cmd=="!CHAR" && b.host==L"127.0.0.1")SendMessageW(h,WM_CHAR,'m',0);
         else if(cmd=="!ENTERBUTTON" && app.visible.regions.size()==1){
             // Limit a manual live test to the sole Enter-only region.
             auto item=app.visible.regions.front();
             if(item.command=="\r"){
                 RECT rect{};GetClientRect(app.surface,&rect);
                 LPARAM pt=MAKELPARAM(rect.right*(item.left+item.right+1)/1280,
                                     rect.bottom*(item.top+item.bottom+1)/700);
                 SendMessageW(app.surface,WM_LBUTTONDOWN,MK_LBUTTON,pt);
                 SendMessageW(app.surface,WM_LBUTTONUP,0,pt);
             }
         }
         else if(cmd=="!CANCEL")app.files.stop();
         else if(cmd=="!BELL")app.bell=true;
         else if(cmd=="!DOWN")app.send("\033[B");
         else if(cmd=="!UP")app.send("\033[A");
         else if(cmd=="!ESC")app.send("\033");
         else if(cmd.starts_with("key ")){
            cmd.erase(0,4);std::replace(cmd.begin(),cmd.end(),'|','\r');app.send(cmd);
         }
         if(offer&&armed&&!app.files.active()){
            offer=armed=false;app.files.offered=false;
            app.files.queueApproved(Protocol::Zmodem,false,false,{std::filesystem::absolute("received")});
         }
       }
       if(app.link&&(cmd=="!STOP"||now-start>420000)&&!app.stopping){app.stopping=true;app.link->stop();}
       if(auto result=app.files.status();!result.empty())status=result;
       std::ofstream out("next");
       out<<"t="<<(now-start)/1000<<" online="<<app.live<<" pin="<<trusted<<" rx="<<app.received.load()<<" draw="<<app.presentedSerial<<" "<<bytes(app.renderer->name())<<" regions="<<app.visible.regions.size()<<" bel="<<bells<<" audioError="<<app.audio.failed.load()
       <<" sound="<<app.audio.submitted.load()<<" nonzero="<<app.audio.audible.load()<<" peak="<<app.audio.peak.load()<<" sessionPeak="<<meter.peak<<" commands="<<app.audioCommands.load()
       <<" offer="<<offer<<" arm="<<armed<<" busy="<<app.files.active()<<" "<<bytes(status)<<"\n";
       if(!app.link)out<<app.reason<<"\n";
       if(app.live&&b.profile==6&&app.visible.regions.size()==1)
          out<<"EnterButton="<<(app.visible.regions.front().command=="\r")<<"\n";
       if(app.live&&!app.files.active())out<<bytes(contents(app.visible));
       out.close();MoveFileExW(L"next",L"screen",MOVEFILE_REPLACE_EXISTING);
       if(!app.link)break;
    }
    return 0;
}catch(...){return 3;}
