// No real lists or settings. Exercise parsing everywhere and staging on Windows.
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
namespace fs=std::filesystem;
static fs::path sandbox;
static HRESULT isolated(HWND,int,HANDLE,DWORD,LPWSTR path) {
    if(sandbox.empty()||sandbox.native().size()>=MAX_PATH)return E_FAIL;
    lstrcpyW(path,sandbox.c_str());
    return S_OK;
}
#define SHGetFolderPathW isolated
#endif
#include "../src/import.hpp"
#ifdef _WIN32
#undef SHGetFolderPathW
#endif

static void check(bool ok,const char *label) {
    if(!ok)throw std::runtime_error(label);
}
static void parserTests() {
    using namespace relay::syncterm;
    auto p=parse(L"\ufeff; comment\r\nConnectionType = Raw\r\n"
        L"[Default SSH]\nAddress=ExaMple.invalid\nUserName=Ada\nPassword=ignored\n"
        L"[duplicate]\nAddress=example.invalid.\nUserName=Ada\n"
        L"[Other account]\nAddress=example.invalid\nUserName=ada\nTerminalType=cterm\n"
        L"[Telnet]\nConnectionType=Telnet\nAddress=example.invalid:2323\nUserName=ignored\nRIP=RIPv1\n"
        L"[Atari]\nconnectiontype=3\naddress = 192.0.2.2\nScreenMode=Atari\n"
        L"[Commodore]\nConnectionType=5\nAddress=[2001:db8::a]:2222\nScreenMode=C128-80col\n"
        L"[Duplicate IP]\nAddress=2001:0db8:0:0000::a\nPort=2222\n"
        L"[DEC]\rAddress = ssh://board.invalid:2345/\rTerminalType=VT220\rScreenMode=132x43\r"
        L"[Quoted]\nAddress : \"telnet://extra.invalid\"\nScreenMode=80x50\n"
        L"[SyncTERM-System-Cache]\nAddress=something.invalid\n",{},3);
    check(p.entries.size()==7&&p.duplicates==2&&!p.invalid&&!p.unsupported&&p.error.empty(),"valid list");
    check(p.count()==3&&p.selected[0]&&!p.selected[3],"capacity limit");
    auto &e=p.entries;
    check(e[0].ssh&&e[0].user==L"Ada"&&e[0].host==L"example.invalid"&&e[0].port==22,"SSH defaults");
    check(e[1].user==L"ada"&&e[1].profile==11,"accounts");
    check(!e[2].ssh&&e[2].user.empty()&&e[2].port==2323&&e[2].profile==6,"Telnet");
    check(e[3].profile==5&&e[3].grid==5&&e[3].port==23,"Atari");
    check(e[4].profile==4&&e[4].grid==1&&e[4].host==L"2001:db8::a","C128 IP");
    check(e[5].profile==8&&e[5].grid==3&&e[5].port==2345,"DEC");
    check(e[6].grid==2&&!e[6].ssh,"quoted URL");
    auto bad=parse(
        L"[Raw]\nAddress=bad.invalid\nConnectionType=Raw\n"
        L"[Old]\nAddress=bad.invalid\nBeDumb=true\n"
        L"[TLS]\nAddress=bad.invalid\nConnectionType=TelnetS\n"
        L"[Unknown]\nAddress=bad.invalid\nScreenMode=Prestel\n"
        L"[inject|label]\nAddress=bad.invalid\n"
        L"[no address]\nPort=100\n"
        L"[bad port]\nAddress=bad.invalid:100\nPort=101\n"
        L"[bad host]\nAddress=ssh://name:secret@bad.invalid\n"
        L"[bad user]\nAddress=bad.invalid\nUserName=bad|user\n"
        L"[bad IPv4]\nAddress=127.01.0.1\n"
        L"[bad IPv6]\nAddress=[::1::1]\n"
        L"[negative]\nAddress=bad.invalid\nPort=-1\n"
        L"[overflow]\nAddress=bad.invalid\nPort=65536\n"
        L"[duplicate]\nAddress=good.invalid\nAddress=bad.invalid\n"
        L"[\u202eabcd]\nAddress=bad.invalid\n");
    check(bad.entries.empty()&&bad.invalid==11&&bad.unsupported==4,"skip invalid, ambiguous and unsupported");
    check(!parse(L"").error.empty()&&!parse(L"Address=unsectioned").error.empty()&&
          !parse(std::wstring(L"[x]\0\n",5)).error.empty(),"bad file");
    Seen initial;
    initial.add({{},L"reserved.invalid",{},true,22});
    check(parse(L"[avoid]\nAddress=RESERVED.invalid.\nUsername=bob",initial).duplicates==1,"blank account");
    std::wstring list;
    for(int i=0;i<1300;++i)list+=L"[Test]\nAddress=host"+std::to_wstring(i)+L".invalid\n";
    auto many=parse(list);
    check(many.entries.size()==1300&&many.count()==1024,"large preview");
}

#ifdef _WIN32
struct Lab {
    Lab(){
        auto path=fs::temp_directory_path()/(L"relay-qa-import-"+std::to_wstring(std::random_device{}()));
        check(fs::create_directory(path),"create isolated test directory");
        sandbox=path;
    }
    ~Lab(){std::error_code ec;fs::remove_all(sandbox,ec);}
};
static std::string contents(const fs::path &file) {
    std::ifstream in(file,std::ios::binary);
    check(in.good(),"read test file");
    return {std::istreambuf_iterator<char>(in),{}};
}
static bool publish(relay::Directory &dir,relay::syncterm::Preview &p) {
    if(relay::syncterm::commit(dir,p))return true;
    std::wcerr<<p.error<<L"\n";
    return false;
}
static void windowsTests() {
    using namespace relay;
    using namespace relay::syncterm;
    Lab lab;
    Directory dir;
    check(fs::path(ini()).parent_path().parent_path()==sandbox,"isolated config");
    bool called=false;
    dir.credentials=[&](HWND,const Board&){called=true;};
    auto source=sandbox/L"syncterm.lst";
    const std::string sample="\xef\xbb\xbf[Demo \xc3\xa9]\r\nAddress=demo.invalid\r\n"
        "ConnectionType=SSH\r\nUsername=Ada\r\nPassword=synthetic-ignore\r\n"
        "SSHPrivateKey=synthetic-ignore\r\nFingerprint=synthetic-ignore\r\nWrenScripts=synthetic-ignore\r\n"
        "[Second]\r\nAddress=other.invalid\r\nConnectionType=Telnet\r\n";
    std::ofstream(source,std::ios::binary)<<sample;
    auto p=preview(source,dir);
    check(p.count()==2&&p.entries[0].name==L"Demo \u00e9","UTF-8 preview");
    p.selected[1]=0;
    auto original=contents(ini());
    check(publish(dir,p)&&dir.boards.size()==2,"commit first selection");
    check(contents(p.backup)==original&&contents(source)==sample,"exact backup and unmodified source");
    dir.credentials(nullptr,dir.boards.front());
    check(called,"callbacks preserved");
    Directory reload;
    check(reload.boards.size()==2&&reload.boards[1].name==p.entries[0].name&&
          reload.boards[1].group==L"SyncTERM"&&reload.boards[1].user==L"Ada","read installed data");
    auto p2=preview(source,reload);
    check(p2.count()==1&&p2.duplicates==1,"second preview");
    check(writeConfig(L"HostKeys",L"existing",L"old-pin")&&
          writeConfig(L"Extras",L"Preserve",L"custom-value"),"seed independent config");
    p2.group=L"Imported";
    original=contents(ini());
    check(publish(reload,p2)&&contents(p2.backup)==original,"second commit");
    check(readConfig(L"HostKeys",L"existing")==L"old-pin"&&readConfig(L"Extras",L"Preserve")==L"custom-value",
          "preserve pins and extensions");
    auto cfg=contents(ini());
    std::wstring secret=L"synthetic-ignore";
    check(cfg.find(std::string(reinterpret_cast<char *>(secret.data()),secret.size()*2))==cfg.npos,
          "no passwords, keys or scripts");
    check(!preview(source,reload).count()&&preview(source,reload).duplicates==2,"idempotent");
    auto stale=preview(source,dir);
    check(!commit(dir,stale)&&contents(ini())==cfg,"stale plan blocked");
    std::ofstream(source,std::ios::binary)<<"[caf\x82]\nAddress=dos.invalid\n";
    auto legacy=preview(source,reload);
    check(legacy.count()==1&&legacy.entries.front().name==L"caf\u00e9","CP437");
    std::wstring utf16=L"\ufeff[Wide]\nAddress=wide.invalid\n";
    std::ofstream(source,std::ios::binary).write(reinterpret_cast<const char *>(utf16.data()),utf16.size()*2);
    check(preview(source,reload).count()==1,"UTF-16");
    std::ofstream out(source,std::ios::binary);
    for(int i=0;i<1100;++i)out<<"[Long synthetic name for board "<<i<<"]\nAddress=host"<<i<<".invalid\n";
    out.close();
    auto large=preview(source,reload);
    check(large.count()==Directory::capacity-3&&publish(reload,large),"full import");
    Directory full;
    check(full.boards.size()==Directory::capacity&&full.boards.back().name==large.entries[large.count()-1].name,
          "large directory reload");
}
#endif

int main() try {
    parserTests();
#ifdef _WIN32
    windowsTests();
#endif
    std::cout<<"SyncTERM import tests passed\n";
    return 0;
} catch(const std::exception &e) {
    std::cerr<<"SyncTERM import test failed - "<<e.what()<<"\n";
    return 1;
}
