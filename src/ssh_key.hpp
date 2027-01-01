#pragma once
#include "network.hpp"
#include <array>
#include <cstdint>
#include <string_view>
#ifdef _WIN32
#include "config.hpp"
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace relay::sshkey {
inline constexpr size_t limit = 256 * 1024;
inline constexpr std::string_view alphabet =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
inline bool validPin(std::string_view pin) {
    return pin.size()==50 && pin.starts_with("SHA256:") &&
        pin.find_first_not_of(alphabet,7)==pin.npos && !(alphabet.find(pin.back())&3u);
}

// Only classify the public armor and OpenSSH cipher header to decide
// whether to show the local prompt. libssh2 validates and uses the key.
enum class Kind { invalid, plain, locked };
inline Kind envelope(std::string_view armor) {
    if (armor.empty() || armor.size()>limit || armor.find('\0')!=armor.npos) return Kind::invalid;
    while (!armor.empty() && (armor.back()=='\r' || armor.back()=='\n')) armor.remove_suffix(1);
    const auto eol=armor.find('\n');
    if (eol==armor.npos || eol>80) return Kind::invalid;
    auto line=armor.substr(0,eol);
    if (line.ends_with('\r')) line.remove_suffix(1);
    if (!line.starts_with("-----BEGIN ") || !line.ends_with("-----") || line.size()<=16)
        return Kind::invalid;
    const auto type=line.substr(11,line.size()-16);
    const auto footer="\n-----END "+std::string(type)+"-----";
    if (!armor.ends_with(footer) || armor.size()<=eol+1+footer.size()) return Kind::invalid;
    const auto body=armor.substr(eol+1,armor.size()-footer.size()-eol-1);
    if (body.find("-----")!=body.npos) return Kind::invalid;
    if (type=="ENCRYPTED PRIVATE KEY") return Kind::locked;
    if (type=="PRIVATE KEY") return Kind::plain;
    if (type=="EC PRIVATE KEY" || type=="RSA PRIVATE KEY" || type=="DSA PRIVATE KEY")
        return body.find("ENCRYPTED")!=body.npos || body.find("DEK-Info:")!=body.npos
            ? Kind::locked : Kind::plain;
    if (type!="OPENSSH PRIVATE KEY") return Kind::invalid;

    // openssh-key-v1 NUL, big-endian cipher length, cipher name.
    std::array<char,19+64> header{};
    size_t pos=0, len=0;
    unsigned bits=0,count=0;
    for (char ch:body) {
        if (ch=='\r' || ch=='\n') continue;
        auto digit=alphabet.find(ch);
        if (digit==alphabet.npos) return Kind::invalid;
        bits=(bits<<6)|unsigned(digit);
        count+=6;
        if (count<8) continue;
        count-=8;
        header[pos++]=char((bits>>count)&255);
        if (pos==19) {
            if (std::string_view(header.data(),18)!=std::string_view("openssh-key-v1\0\0\0\0",18))
                return Kind::invalid;
            len=static_cast<unsigned char>(header[18]);
            if (!len || len>64) return Kind::invalid;
        }
        if (pos==19+len)
            return std::string_view(header.data()+19,len)=="none" ? Kind::plain : Kind::locked;
    }
    return Kind::invalid;
}

inline bool localPath(const std::filesystem::path& path) {
    if (!path.is_absolute() || !path.has_filename() || path.native().size()>900 ||
        path.native().find(std::filesystem::path::value_type{})!=std::string::npos) return false;
#ifdef _WIN32
    const auto& raw=path.native();
    if (raw.size()<4 || !((raw[0]>=L'A' && raw[0]<=L'Z') || (raw[0]>=L'a' && raw[0]<=L'z')) ||
        raw[1]!=L':' || raw[2]!=L'\\' || raw.find_first_of(L"/:*?<>\"|",2)!=raw.npos) return false;
#endif
    unsigned depth=0;
    for (const auto& part:path.relative_path()) {
        if (part.empty() || part=="." || part==".." || ++depth>64) return false;
#ifdef _WIN32
        if (part.native().back()==L' ' || part.native().back()==L'.') return false;
        for (auto ch:part.native()) if (ch<32) return false;
#endif
    }
    return depth>0;
}

#ifdef _WIN32
inline bool localVolume(const std::filesystem::path& path) {
    wchar_t device[1024]{};
    if (!QueryDosDeviceW(path.root_name().c_str(),device,1024) ||
        !std::wstring_view(device).starts_with(L"\\Device\\HarddiskVolume")) return false;
    const auto drive=GetDriveTypeW(path.root_path().c_str());
    return drive==DRIVE_FIXED || drive==DRIVE_REMOVABLE;
}
struct KeyHandles {
    HANDLE list[64]{};
    unsigned count=0;
    ~KeyHandles(){while(count) CloseHandle(list[--count]);}
};
#endif
// Caller owns the wipe-on-return buffer even when reading fails.
inline bool read(const std::filesystem::path& path, std::string& data) {
    if (!localPath(path)) return false;
#ifdef _WIN32
    if (!localVolume(path)) return false;
    auto root=path.root_path();

    // Pin all components without share-delete. Refuse links, junctions,
    // network mappings, alternate streams and offline/cloud placeholders.
    KeyHandles handles;
    for (const auto& part:path.relative_path()) {
        root/=part;
        const bool file=root==path;
        // Treat names literally, including names that look like DOS devices.
        const auto literal=L"\\\\?\\"+root.native();
        const auto h=CreateFileW(literal.c_str(),file?GENERIC_READ:FILE_READ_ATTRIBUTES,
            file?FILE_SHARE_READ:(FILE_SHARE_READ|FILE_SHARE_WRITE),nullptr,OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | (file?0:FILE_FLAG_BACKUP_SEMANTICS),nullptr);
        if (h==INVALID_HANDLE_VALUE) return false;
        handles.list[handles.count++]=h;
        BY_HANDLE_FILE_INFORMATION info{};
        if (GetFileType(h)!=FILE_TYPE_DISK || !GetFileInformationByHandle(h,&info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE|
                                      FILE_ATTRIBUTE_RECALL_ON_OPEN|FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) ||
            bool(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)==file) return false;
        if (!file) continue;
        if (info.nNumberOfLinks!=1 || info.nFileSizeHigh || !info.nFileSizeLow ||
            info.nFileSizeLow>limit) return false;
        data.resize(info.nFileSizeLow);
        DWORD got=0;
        return ReadFile(h,data.data(),info.nFileSizeLow,&got,nullptr) && got==info.nFileSizeLow;
    }
    return false;
#else
    // Portable loopback tests, with the same no-links and size policy.
    struct Descriptor { int fd; ~Descriptor(){if(fd>=0)close(fd);} } at{open("/",O_RDONLY|O_DIRECTORY|O_CLOEXEC)};
    for (const auto& part:path.relative_path()) {
        int next=openat(at.fd,part.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
        if (next<0) return false;
        close(at.fd);
        at.fd=next;
    }
    struct stat info{};
    if (fstat(at.fd,&info)!=0 || !S_ISREG(info.st_mode) || info.st_nlink!=1 ||
        info.st_size<=0 || size_t(info.st_size)>limit || (info.st_mode&0077)) return false;
    data.resize(size_t(info.st_size));
    size_t got=0;
    while (got<data.size()) {
        auto n=::read(at.fd,data.data()+got,data.size()-got);
        if (n<=0) return false;
        got+=size_t(n);
    }
    return true;
#endif
}
}

#ifdef _WIN32
namespace relay {
struct SshKey {
    struct Prompt {
        Board board;
        std::string answer{};
        ~Prompt(){SecureZeroMemory(answer.data(),answer.size());}
    };
    static bool eligible(const Board& b) {
        return b.ssh && b.valid() && !b.user.empty() && b.user.find(L'\0')==b.user.npos;
    }
    static bool assigned(const Board& b) {
        return eligible(b) && !readConfig(L"SshKeys",b.infoKey()).empty();
    }
    static bool forget(const Board& b) {
        return !assigned(b) || writeConfig(L"SshKeys",b.infoKey(),nullptr);
    }
    static SshKeyFile load(const Board& b) {
        if (!eligible(b)) return {};
        auto entry=readConfig(L"SshKeys",b.infoKey());
        if (entry.empty()) return {};
        const auto pin=readConfig(L"HostKeys",b.key());
        // An association whose original pin was forgotten or changed must
        // never switch this connection to password authentication.
        if (sshkey::validPin(bytes(pin)) && entry.starts_with(pin+L"|")) {
            std::filesystem::path path(entry.substr(pin.size()+1));
            if (sshkey::localPath(path)) return {path,bytes(pin)};
        }
        return {{},"invalid"};
    }
    static bool assign(const Board& b, const std::filesystem::path& path) {
        if (!eligible(b) || !sshkey::localPath(path) || !sshkey::localVolume(path)) return false;
        auto pin=readConfig(L"HostKeys",b.key());
        if (!sshkey::validPin(bytes(pin))) return false;
        const auto entry=pin+L"|"+path.native();
        return writeConfig(L"SshKeys",b.infoKey(),entry.c_str()) && load(b).path==path;
    }
    static void manage(HWND parent, const Board& b) {
        constexpr auto title=L"Relay   /   SSH private key";
        if (!eligible(b)) {
            MessageBoxW(parent,L"Choose SSH and enter a board address, port and username.",title,MB_ICONINFORMATION);
            return;
        }
        if (assigned(b)) {
            const auto key=load(b);
            auto label=key.path.empty()?L"The saved key requires a valid host fingerprint and path.":key.path.native();
            auto message=b.display()+L"\n\n"+label+
                L"\n\nYes   Choose a different private key\nNo    Remove the association and allow password login"
                L"\nCancel   Keep the current setting\n\nRelay never deletes the key file.";
            const int choice=MessageBoxW(parent,message.c_str(),title,MB_YESNOCANCEL|MB_DEFBUTTON3|MB_ICONQUESTION);
            if (choice==IDNO && !forget(b))
                MessageBoxW(parent,L"Could not remove the SSH key setting.",title,MB_ICONWARNING);
            if (choice!=IDYES) return;
        }
        auto pin=readConfig(L"HostKeys",b.key());
        if (!sshkey::validPin(bytes(pin))) {
            MessageBoxW(parent,L"Connect once to verify and save this board's host fingerprint. "
                      L"You can cancel before entering a password, then choose your key.",title,MB_ICONINFORMATION);
            return;
        }
        Microsoft::WRL::ComPtr<IFileOpenDialog> pick;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&pick))) ||
            FAILED(pick->SetOptions(FOS_FORCEFILESYSTEM|FOS_FILEMUSTEXIST|FOS_PATHMUSTEXIST|
                                    FOS_NOCHANGEDIR|FOS_DONTADDTORECENT|FOS_NODEREFERENCELINKS))) {
            MessageBoxW(parent,L"Could not open the Windows file picker.",title,MB_ICONWARNING);
            return;
        }
        pick->SetTitle((L"Select a local OpenSSH or PEM private key for "+b.display()).c_str());
        if (FAILED(pick->Show(parent))) return;
        Microsoft::WRL::ComPtr<IShellItem> item;
        PWSTR raw=nullptr;
        if (FAILED(pick->GetResult(&item)) || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH,&raw))) return;
        const std::filesystem::path path(raw);
        CoTaskMemFree(raw);
        const auto confirm=b.display()+L"\n"+pin+L"\n\n"+path.native()+
            L"\n\nUse only this key for SSH sign-in? Relay saves the file path and requests the "
            L"passphrase locally when needed. SSH password sign-in stays off until you remove this association.";
        if (MessageBoxW(parent,confirm.c_str(),title,MB_OKCANCEL|MB_ICONQUESTION)!=IDOK) return;
        if (readConfig(L"HostKeys",b.key())!=pin || !assign(b,path))
            MessageBoxW(parent,L"Could not save the SSH key. Check the saved host fingerprint and choose a "
                             L"local file on a physical drive.",title,MB_ICONWARNING);
    }
    static INT_PTR CALLBACK dialog(HWND d, UINT msg, WPARAM w, LPARAM l) {
        if (msg==WM_INITDIALOG) {
            auto& p=*reinterpret_cast<Prompt*>(l);
            SetWindowLongPtrW(d,DWLP_USER,l);
            SetDlgItemTextW(d,811,p.board.display().c_str());
            SendDlgItemMessageW(d,812,EM_SETLIMITTEXT,512,0);
            return TRUE;
        }
        if (msg==WM_CLOSE || (msg==WM_COMMAND && (LOWORD(w)==IDCANCEL || LOWORD(w)==IDOK))) {
            auto& p=*reinterpret_cast<Prompt*>(GetWindowLongPtrW(d,DWLP_USER));
            if (msg==WM_COMMAND && LOWORD(w)==IDOK) {
                wchar_t buf[513]{};
                int n=GetDlgItemTextW(d,812,buf,513);
                if (n) {
                    p.answer.resize(2048);
                    int used=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,buf,n,
                                                 p.answer.data(),int(p.answer.size()),nullptr,nullptr);
                    p.answer.resize(size_t(used));
                }
                SecureZeroMemory(buf,sizeof(buf));
            }
            SetDlgItemTextW(d,812,L"");
            SendDlgItemMessageW(d,812,EM_EMPTYUNDOBUFFER,0,0);
            EndDialog(d,p.answer.empty()?IDCANCEL:IDOK);
            return TRUE;
        }
        return FALSE;
    }
    static void prompt(HWND parent, Prompt& p) {
        DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(810),parent,dialog,LPARAM(&p));
    }
};
}
#endif
