#pragma once
// A terminal's RIP code receives this in-memory table, never a directory.
// All path handling stays inside the optional, local pack importer below.
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <dirent.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>
#endif

namespace relay {

struct RipIcon {
    static constexpr int W=640,H=350;
    static constexpr size_t maxEncoded=4+H*((W+7)/8)*4+1;
    int width=0,height=0;
    std::vector<uint8_t> pixels; // One four-bit palette index per pixel.

    // RIPscrip 1.54, "Icon file format". Borland BGI stores dimensions
    // minus one and four separately byte-padded planes per scanline.
    static std::optional<RipIcon> decode(std::string_view data){
        if(data.size()<4||data.size()>maxEncoded)return {};
        auto byte=[&](size_t i){return static_cast<uint8_t>(data[i]);};
        int w=1+byte(0)+(byte(1)<<8),h=1+byte(2)+(byte(3)<<8);
        if(w>W||h>H)return {};
        int stride=(w+7)/8;
        size_t bytes=4+size_t(h)*stride*4;
        // Original writers leave one undefined byte. Other writers omit it.
        if(data.size()!=bytes&&data.size()!=bytes+1)return {};
        RipIcon out{w,h,std::vector<uint8_t>(size_t(w)*h)};
        for(int y=0;y<h;++y){
            int offset=4+y*4*stride;
            for(int x=0;x<w;++x){
                int mask=128>>(x&7),index=0;
                for(int plane=0;plane<4;++plane){
                    index<<=1;
                    if(byte(offset+plane*stride+x/8)&mask)index|=1;
                }
                out.pixels[y*w+x]=uint8_t(index);
            }
        }
        return out;
    }
    bool fits(int x,int y)const{
        return width>0&&width<=W&&height>0&&height<=H&&
               size_t(width*height)==pixels.size()&&x>=0&&y>=0&&x<=W-width&&y<=H-height;
    }
    // x and y already include the active viewport's origin. Clip inside
    // the viewport, but reject an icon that would extend past the EGA page.
    bool stamp(std::vector<uint8_t>& page,int x,int y,int right,int bottom,int mode,int& budget)const{
        if(!fits(x,y)||page.size()!=W*H||mode<0||mode>4||x>right||y>bottom)return false;
        if(budget<int(pixels.size())){budget=0;return false;}
        budget-=int(pixels.size());
        for(int dy=0;dy<height&&y+dy<=bottom;++dy){
            for(int dx=0;dx<width&&x+dx<=right;++dx){
                auto& d=page[(y+dy)*W+x+dx];
                uint8_t src=pixels[dy*width+dx]&15;
                switch(mode){
                    case 0:d=src;break;
                    case 1:d^=src;break;
                    case 2:d|=src;break;
                    case 3:d&=src;break;
                    case 4:d=src^15;break;
                }
            }
        }
        return true;
    }
    // UI thread uses only an immutable shared icon and its frame's palette.
    void stampHeld(std::vector<uint32_t>& page,int x,int y,const std::array<uint32_t,16>& palette,
                   int right=W-1,int bottom=H-1)const{
        if(!fits(x,y)||page.size()!=W*H)return;
        for(int row=0;row<height&&row+y<=bottom;++row)
            for(int col=0;col<width&&col+x<=right;++col)
                page[(row+y)*W+x+col]=palette[pixels[row*width+col]&15];
    }
};

class RipIcons {
    using Ptr=std::shared_ptr<const RipIcon>;
    std::unordered_map<std::string,Ptr> entries;
    size_t used=0;
    bool insert(std::string name,RipIcon image){
        if(name.empty())return false;
        auto it=entries.find(name);
        if(it==entries.end()&&entries.size()>=maxEntries)return false;
        auto total=used+image.pixels.size();
        if(it!=entries.end())total-=it->second->pixels.size();
        if(total>maxPixels)return false;
        entries.insert_or_assign(std::move(name),std::make_shared<const RipIcon>(std::move(image)));
        used=total;
        return true;
    }
public:
    static constexpr size_t maxEntries=1024,maxPixels=8*1024*1024;
    size_t size()const{return entries.size();}
    size_t bytes()const{return used;}

    // This is a map key, not a relative filename. Do not repair bad names
    // by stripping path separators, device prefixes, or alternate streams.
    static std::string key(std::string_view name,bool hot=false){
        if(name.empty()||name.size()>68)return {};
        std::string token(name);
        for(char& c:token)if(c>='a'&&c<='z')c=char(c-32);
        auto dot=token.find('.');
        auto stem=std::string_view(token).substr(0,dot);
        if(stem.empty()||stem.size()>64||stem.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-$!#%&'()@^{}~+")!=stem.npos)
            return {};
        if(stem=="CON"||stem=="PRN"||stem=="AUX"||stem=="NUL"||stem=="CONIN$"||
           stem=="CONOUT$"||stem=="CLOCK$"||(stem.size()==4&&(stem.starts_with("COM")||
           stem.starts_with("LPT"))&&stem[3]>='0'&&stem[3]<='9'))return {};
        if(dot!=token.npos&&token.substr(dot)!=".ICN"&&token.substr(dot)!=".HIC")return {};
        if(hot)return std::string(stem)+".HIC";
        if(dot==token.npos)token+=".ICN";
        return token;
    }
    Ptr share(std::string_view name,bool hot=false)const{
        auto it=entries.find(key(name,hot));
        return it==entries.end()?Ptr{}:it->second;
    }
    const RipIcon* find(std::string_view name,bool hot=false)const{
        auto it=entries.find(key(name,hot));
        return it==entries.end()?nullptr:it->second.get();
    }
    bool import(std::string_view name,std::string_view data){
        auto k=key(name);
        if(k.empty())return false;
        auto decoded=RipIcon::decode(data);
        return decoded&&insert(std::move(k),std::move(*decoded));
    }
    // RIP_WRITE_ICON replaces a name for this session only. The caller
    // continues to own its clipboard, and held-button snapshots stay valid.
    bool store(std::string_view name,int width,const std::vector<uint8_t>& pixels){
        if(width<=0||width>RipIcon::W||pixels.empty()||pixels.size()>size_t(width)*RipIcon::H||
           pixels.size()%width)return false;
        auto k=key(name);
        if(k.empty()||std::any_of(pixels.begin(),pixels.end(),[](uint8_t p){return p>15;}))return false;
        return insert(std::move(k),{width,int(pixels.size()/width),pixels});
    }
};

namespace rip_local {
namespace fs=std::filesystem;
struct Importer {
    std::shared_ptr<RipIcons> icons=std::make_shared<RipIcons>();
    size_t remaining=16*1024*1024;
    size_t scanned=0;
    bool next(){
        return scanned++<4096&&remaining>0&&icons->size()<RipIcons::maxEntries&&icons->bytes()<RipIcons::maxPixels;
    }
    bool candidate(std::string_view name)const{
        return name.find('.')!=name.npos&&!RipIcons::key(name).empty()&&!icons->find(name);
    }
    bool allow(size_t n){
        if(n<8||n>RipIcon::maxEncoded||n>remaining)return false;
        remaining-=n;
        return true;
    }
};
#ifdef _WIN32
struct Handle {
    HANDLE value=INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE h):value(h){}
    Handle(const Handle&)=delete;
    Handle(Handle&& h)noexcept:value(std::exchange(h.value,INVALID_HANDLE_VALUE)){}
    ~Handle(){if(value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
};
inline bool offline(DWORD attr){
    constexpr DWORD recallOpen=0x00040000,recallAccess=0x00400000;
    return (attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_OFFLINE|FILE_ATTRIBUTE_DEVICE|
                  recallOpen|recallAccess))!=0;
}
inline bool usable(HANDLE h,BY_HANDLE_FILE_INFORMATION& info){
    return h!=INVALID_HANDLE_VALUE&&GetFileType(h)==FILE_TYPE_DISK&&
           GetFileInformationByHandle(h,&info)&&!offline(info.dwFileAttributes);
}
inline void scan(const fs::path& folder,Importer& loader){
    const auto& raw=folder.native();
    if(raw.size()<4||raw.size()>1023||raw.find(L'\0')!=raw.npos||
       !((raw[0]>=L'A'&&raw[0]<=L'Z')||(raw[0]>=L'a'&&raw[0]<=L'z'))||
       raw[1]!=L':'||(raw[2]!=L'\\'&&raw[2]!=L'/')||raw.find(L':',2)!=raw.npos)return;
    std::wstring root=raw.substr(0,2)+L"\\";
    // Do not follow mapped shares, SUBST mappings or device namespaces.
    wchar_t device[1024]{};
    if(!QueryDosDeviceW(raw.substr(0,2).c_str(),device,1024)||
       !std::wstring_view(device).starts_with(L"\\Device\\HarddiskVolume"))return;
    UINT type=GetDriveTypeW(root.c_str());
    if(type!=DRIVE_FIXED&&type!=DRIVE_REMOVABLE)return;
    // Open every component with reparse processing disabled. Keeping all
    // handles without share-delete pins the parents during enumeration.
    fs::path path=root;
    std::vector<Handle> pins;
    for(const auto& part:folder.relative_path()){
        const auto& name=part.native();
        if(name.empty())continue;
        if(name.back()==L'.'||name.back()==L' '||name.find_first_of(L"*?<>|\"")!=name.npos||pins.size()>=64)return;
        path/=part;
        pins.emplace_back(CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE,
                           nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT|FILE_FLAG_BACKUP_SEMANTICS,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!usable(pins.back().value,info)||!(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))return;
    }
    if(pins.empty())return;
    WIN32_FIND_DATAW data{};
    struct Scan {
        HANDLE h;
        ~Scan(){if(h!=INVALID_HANDLE_VALUE)FindClose(h);}
    } entries{FindFirstFileW((path/L"*").c_str(),&data)};
    if(entries.h==INVALID_HANDLE_VALUE)return;
    do{
        if(!loader.next())break;
        if(offline(data.dwFileAttributes)||(data.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
           data.nFileSizeHigh||data.nFileSizeLow>RipIcon::maxEncoded)continue;
        std::wstring_view w(data.cFileName);
        if(w.size()>68||std::any_of(w.begin(),w.end(),[](wchar_t c){return c>127;}))continue;
        std::string name(w.begin(),w.end());
        if(!loader.candidate(name))continue;
        Handle file(CreateFileW((path/data.cFileName).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
                                OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if(!usable(file.value,info)||(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)||
           info.nNumberOfLinks!=1||info.nFileSizeHigh||!loader.allow(info.nFileSizeLow))continue;
        std::string bytes(info.nFileSizeLow,0);
        DWORD count=0;
        if(ReadFile(file.value,bytes.data(),info.nFileSizeLow,&count,nullptr)&&count==info.nFileSizeLow)
            loader.icons->import(name,bytes);
    }while(FindNextFileW(entries.h,&data));
}
#elif defined(__linux__)
// The portable test build pins the approved directory using openat rather
// than following names through a filesystem iterator.
struct Fd {
    int fd=-1;
    explicit Fd(int f):fd(f){}
    Fd(const Fd&)=delete;
    ~Fd(){if(fd>=0)close(fd);}
};
inline bool local(int fd){
    struct statfs st{};
    if(fstatfs(fd,&st)!=0)return false;
    switch(static_cast<unsigned long>(st.f_type)){
        case EXT4_SUPER_MAGIC:case TMPFS_MAGIC:case XFS_SUPER_MAGIC:
        case BTRFS_SUPER_MAGIC:case OVERLAYFS_SUPER_MAGIC:return true;
        default:return false;
    }
}
inline void scan(const fs::path& folder,Importer& loader){
    auto& raw=folder.native();
    if(!folder.is_absolute()||raw.size()>4096||raw.find('\0')!=raw.npos||raw.starts_with("//"))return;
    constexpr int flags=O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC;
    Fd base(open("/",flags));
    if(base.fd<0)return;
    int depth=0;
    for(const auto& part:folder.relative_path()){
        if(part.empty())continue;
        if(part=="."||part==".."||++depth>64)return;
        Fd next(openat(base.fd,part.c_str(),flags));
        if(next.fd<0||!local(next.fd))return;
        std::swap(next.fd,base.fd);
    }
    if(!depth)return;
    struct Close {void operator()(DIR* d)const{closedir(d);}};
    std::unique_ptr<DIR,Close> entries(fdopendir(base.fd));
    if(!entries)return;
    base.fd=-1; // fdopendir owns the descriptor
    while(loader.next()){
        auto entry=readdir(entries.get());
        if(!entry)break;
        std::string_view name(entry->d_name);
        if(!loader.candidate(name))continue;
        struct stat info{};
        int root=dirfd(entries.get());
        if(fstatat(root,entry->d_name,&info,AT_SYMLINK_NOFOLLOW)!=0||!S_ISREG(info.st_mode))continue;
        Fd file(openat(root,entry->d_name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC));
        if(file.fd<0||fstat(file.fd,&info)!=0||!S_ISREG(info.st_mode)||info.st_nlink!=1||
           !local(file.fd)||info.st_size<0||!loader.allow(size_t(info.st_size)))continue;
        std::string bytes(size_t(info.st_size),0);
        if(read(file.fd,bytes.data(),bytes.size())==info.st_size)loader.icons->import(name,bytes);
    }
}
#else
inline void scan(const fs::path&,Importer&){}
#endif
} // namespace rip_local

// Call once using only an explicit local user's board preference, before
// feeding any peer bytes. No path, directory handle or file handle survives.
inline std::shared_ptr<RipIcons> loadRipIcons(const std::filesystem::path& folder){
    rip_local::Importer loader;
    if(!folder.empty())rip_local::scan(folder,loader);
    return loader.icons;
}
} // namespace relay
