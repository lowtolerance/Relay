#pragma once
// Single-owner, incremental file transfer engines. Input is the binary
// payload after SSH or Telnet decoding. No engine opens a network socket.
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

namespace relay {
enum class Protocol { Xmodem, Ymodem, YmodemG, Zmodem, Kermit };

namespace xfer {
namespace fs=std::filesystem;
using Byte=unsigned char;
using View=std::string_view;

inline uint16_t crc16(View bytes) {
    uint16_t r=0;
    for(Byte x:bytes){
        r^=uint16_t(x)<<8;
        for(int n=0;n<8;++n)r=uint16_t((r<<1)^((r&32768)?0x1021:0));
    }
    return r;
}
inline uint32_t update32(uint32_t r,View bytes) {
    for(Byte x:bytes){
        r^=x;
        for(int n=0;n<8;++n)r=(r>>1)^((r&1)?0xedb88320u:0);
    }
    return r;
}
inline void little(std::string& s,uint32_t n){
    for(unsigned i=0;i<4;++i)s+=char(n>>(8*i));
}
inline uint32_t decode(View s){
    uint32_t n=0;
    for(unsigned i=0;i<4;++i)n|=uint32_t(Byte(s[i]))<<(8*i);
    return n;
}
inline void appendCheck(std::string& s,bool wide){
    if(wide){little(s,~update32(~0u,s));return;}
    auto c=crc16(s);s+=char(c>>8);s+=char(c);
}
inline int hexDigit(Byte b){
    if(b>='0'&&b<='9')return b-'0';
    b|=32;
    return b>='a'&&b<='f'?b-'a'+10:-1;
}
inline std::string header(Byte type,uint32_t arg=0){
    std::string s(1,char(type));little(s,arg);appendCheck(s,false);
    constexpr char digits[]="0123456789abcdef";
    std::string out="**\030B";
    for(Byte x:s){out+=digits[x>>4];out+=digits[x&15];}
    out+="\r\212";
    if(type!=3&&type!=8)out+='\021';
    return out;
}
// Reject, rather than strip, a peer-supplied path or ambiguous DOS name.
inline bool plain(View s){
    if(s.empty()||s.size()>200||s.front()=='.'||s.front()==' '||s.back()=='.'||s.back()==' ')return false;
    for(Byte c:s)if(c<32||c>=127||View("/\\:*?\"<>|").find(char(c))!=View::npos)return false;
    std::string stem(s.substr(0,s.find('.')));
    while(!stem.empty()&&stem.back()==' ')stem.pop_back();
    for(char& c:stem)if(c>='a'&&c<='z')c-=32;
    if(stem=="PRN"||stem=="AUX"||stem=="CON"||stem=="NUL"||stem=="CONIN$"||stem=="CONOUT$"||stem=="CLOCK$")return false;
    return !(stem.size()==4&&(stem.starts_with("COM")||stem.starts_with("LPT"))&&stem[3]>='0'&&stem[3]<='9');
}

struct File {
    struct Closer {void operator()(FILE* f)const{std::fclose(f);}};
    using Ptr=std::unique_ptr<FILE,Closer>;
    Ptr stream;
    fs::path partial,final;
    uint64_t start=0;
    void open(const fs::path& dir,const std::string& name,bool resume){
        if(!plain(name))throw std::runtime_error("Unsafe file name");
        final=dir/name;partial=dir/(name+".part");
        if(fs::symlink_status(final).type()!=fs::file_type::not_found)
            throw std::runtime_error("Destination already exists");
        const auto kind=fs::symlink_status(partial).type();
        bool restart=resume&&kind==fs::file_type::regular;
        if(kind!=fs::file_type::not_found&&!restart)throw std::runtime_error("Partial file exists");
        start=0;
#ifdef _WIN32
        HANDLE h=CreateFileW(partial.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,
            restart?OPEN_EXISTING:CREATE_NEW,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        if(h==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot create download");
        if(!GetFileInformationByHandle(h,&info)||info.nNumberOfLinks!=1||
           (info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||GetFileType(h)!=FILE_TYPE_DISK){
            CloseHandle(h);throw std::runtime_error("Unsafe temporary file");
        }
        start=(uint64_t(info.nFileSizeHigh)<<32)|info.nFileSizeLow;
        int fd=_open_osfhandle(reinterpret_cast<intptr_t>(h),_O_BINARY|_O_RDWR);
        if(fd<0){CloseHandle(h);throw std::runtime_error("Cannot open download");}
        stream.reset(_fdopen(fd,"r+b"));
        if(!stream)_close(fd);
#else
        int fd=::open(partial.c_str(),O_RDWR|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC|(restart?0:(O_CREAT|O_EXCL)),0600);
        if(fd<0)throw std::runtime_error("Cannot create download");
        struct stat info{};
        if(fstat(fd,&info)||!S_ISREG(info.st_mode)||info.st_nlink!=1){
            ::close(fd);throw std::runtime_error("Unsafe temporary file");
        }
        start=info.st_size;stream.reset(fdopen(fd,"r+b"));
        if(!stream)::close(fd);
#endif
        if(!stream)throw std::runtime_error("Cannot open download");
    }
    void publish(){
        if(std::fclose(stream.release()))throw std::runtime_error("Cannot flush file");
#ifdef _WIN32
        if(!MoveFileW(partial.c_str(),final.c_str()))throw std::runtime_error("Cannot publish file");
#else
        fs::create_hard_link(partial,final);
        fs::remove(partial);
#endif
    }
};
} // namespace xfer

// Passive, split-safe recognition of the complete hexadecimal ZRQINIT and
// its CRC. No filesystem or terminal side effects and no automatic uploads.
class ZDetector {
    static constexpr std::string_view start="**\030B00";
    std::array<char,7> raw{};
    unsigned matched=0;
public:
    void reset(){matched=0;}
    bool feed(std::string_view in){
        while(!in.empty()){
            if(!matched){
                auto begin=in.find('*');
                if(begin==in.npos)return false;
                in.remove_prefix(begin);
            }
            char c=in.front();in.remove_prefix(1);
            if(matched<start.size()){
                if(c==start[matched])++matched;
                else matched=c=='*'?(matched==2?2:1):0;
                continue;
            }
            int v=xfer::hexDigit(c);
            if(v<0){matched=c=='*';continue;}
            unsigned slot=(matched-4)/2;
            if(matched%2)raw[slot]|=char(v);
            else raw[slot]=char(v<<4);
            if(++matched==18){
                matched=0;
                if(!xfer::crc16({raw.data(),raw.size()}))return true;
            }
        }
        return false;
    }
};

class Transfer {
    using View=std::string_view;
    using Byte=unsigned char;
    using Path=std::filesystem::path;
    using Clock=std::chrono::steady_clock;
    enum class Step { None, Start, Meta, Continue, Blocks, End, Batch, Finish, Prefix };
    static constexpr Byte SOH=1,STX=2,EOT=4,ACK=6,NAK=21,CAN=24;
    // Bounded files, batch and transfer lifetime. No remote control verbs.
    static constexpr uint64_t limit=0xffffffffULL;
    static constexpr size_t maxFiles=256;
    Protocol proto=Protocol::Xmodem;
    Step state=Step::None;
    bool ok=false,sending=false,mayResume=false,hasSize=false;
    std::string message="Idle",filename;
    std::vector<Path> queue;
    std::ifstream source;
    Path directory;
    xfer::File sink;
    uint64_t length=0,position=0,wireBytes=0;
    size_t finished=0;
    int retries=0,cans=0;
    std::string rx,last;
    Clock::time_point deadline{},expires{};
    void resetTimer(){deadline=Clock::now()+std::chrono::seconds(8);}
    void advance(){retries=0;resetTimer();}
    void tx(View data){if(!data.empty())send(data);}
    void transmit(std::string frame){last=std::move(frame);tx(last);resetTimer();}
    void single(Byte c){transmit(std::string(1,char(c)));}
    void stop(std::string why,bool success=false){
        source.close();sink.stream.reset();
        state=Step::None;message=std::move(why);ok=success;
    }
    void abortCall(const char* reason){
        if(!active())return;
        stop(reason);
        if(proto==Protocol::Kermit)tx("\003\003\003");
        else tx("\030\030\030\030\030\030\030\030\b\b\b\b\b\b\b\b");
    }
    void retry(){
        resetTimer();
        if(++retries>10){abortCall("Retry limit");return;}
        tx(last);
    }
    void pass(){stop("Transfer complete",true);}
    void openSource(){
        const auto& path=queue.at(finished);
        auto u=path.filename().u8string();
        filename.assign(reinterpret_cast<const char*>(u.data()),u.size());
        if(!xfer::plain(filename))throw std::runtime_error("Unsupported filename");
        if(!std::filesystem::is_regular_file(path))throw std::runtime_error("Not a file");
        length=std::filesystem::file_size(path);
        if(length>limit)throw std::runtime_error("File exceeds 4 GiB - 1");
        position=0;hasSize=true;
        source.open(path,std::ios::binary);
        if(!source)throw std::runtime_error("Cannot read upload");
    }
    std::string readBytes(size_t count){
        count=size_t(std::min<uint64_t>(count,length-position));
        std::string s(count,'\0');
        if(count&&!source.read(s.data(),count))throw std::runtime_error("Upload read failed");
        position+=count;
        return s;
    }
    std::string metadata(){return filename+'\0'+std::to_string(length)+" 0 0 0"+'\0';}
    void startFile(View s,bool allowResume){
        if(finished>=maxFiles)throw std::runtime_error("Too many files");
        auto z=s.find('\0');
        if(z==View::npos)throw std::runtime_error("Invalid file information");
        filename=s.substr(0,z);position=length=0;hasSize=false;
        auto info=s.substr(z+1);
        if(!info.empty()&&info[0]!=0&&info[0]!=' '){
            auto p=std::from_chars(info.data(),info.data()+info.size(),length);
            if(p.ec!=std::errc()||length>limit||(p.ptr!=info.data()+info.size()&&*p.ptr&&*p.ptr!=' '))
                throw std::runtime_error("Invalid file size");
            hasSize=true;
        }
        sink.open(directory,filename,allowResume&&mayResume&&hasSize);
        if(sink.start>length)throw std::runtime_error("Partial longer than source");
        position=sink.start;
    }
    void writeBytes(View s){
        if(position+s.size()>(hasSize?length:limit)||wireBytes+s.size()>limit)
            throw std::runtime_error("Invalid length or batch limit reached");
        if(!s.empty()&&std::fwrite(s.data(),1,s.size(),sink.stream.get())!=s.size())
            throw std::runtime_error("Download write failed");
        wireBytes+=s.size();position+=s.size();
    }
    void finishFile(){
        if(!sink.stream||(hasSize&&position!=length))throw std::runtime_error("Incomplete file");
        sink.publish();++finished;
    }

    // X/YMODEM: classic 128-byte and 1K blocks, including checksum XMODEM.
    bool batch()const{return proto!=Protocol::Xmodem;}
    bool stream()const{return proto==Protocol::YmodemG;}
    bool sum=false,paused=false;
    Byte block=0;
    Byte handshake()const{return stream()?'G':sum?NAK:'C';}
    void xyBlock(Byte seq,std::string s,size_t size,char padding){
        s.resize(size,padding);
        std::string packet{char(size==128?SOH:STX),char(seq),char(255-seq)};
        if(sum){Byte v=0;for(Byte c:s)v+=c;s+=char(v);}
        else xfer::appendCheck(s,false);
        packet+=s;transmit(std::move(packet));
    }
    void xyData(){
        if(position==length){state=Step::End;single(EOT);return;}
        size_t size=batch()&&length-position>128?1024:128;
        state=Step::Blocks;xyBlock(++block,readBytes(size),size,26);
    }
    void xySend(Byte c){
        if(c==CAN){if(++cans>=2)stop("Peer cancelled");return;}
        cans=0;
        if(stream()&&(c==17||c==19)){paused=c==19;return;}
        if(state==Step::Start||state==Step::Continue){
            if(c!=handshake()&&(batch()||c!=NAK))return;
            advance();sum=c==NAK;
            if(!batch()||state==Step::Continue){xyData();return;}
            if(finished==queue.size()){
                state=Step::Finish;xyBlock(0,{},128,0);return;
            }
            auto s=metadata();state=Step::Meta;
            xyBlock(0,s,s.size()>128?1024:128,0);return;
        }
        if(c==NAK){retry();return;}
        if(state==Step::Meta&&stream()&&c=='G'){advance();xyData();return;}
        if(c!=ACK)return;
        if(state==Step::Blocks&&stream())return;
        advance();
        switch(state){
        case Step::Meta:state=Step::Continue;break;
        case Step::Blocks:xyData();break;
        case Step::End:
            source.close();++finished;
            if(!batch()){pass();break;}
            block=0;state=Step::Start;last.clear();
            if(finished<queue.size())openSource();
            break;
        case Step::Finish:pass();break;
        default:break;
        }
    }
    void xyInvalid(){
        if(stream()||++retries>10)abortCall("Damaged transfer block");
        else single(NAK);
    }
    void xyRecv(Byte c){
        if(rx.empty()){
            if(c==CAN){if(++cans>=2)stop("Peer cancelled");return;}
            cans=0;
            if(c==EOT){
                if(state==Step::Start&&finished){tx("\006");single(handshake());return;}
                if(state!=Step::Blocks)return;
                finishFile();advance();single(ACK);
                if(!batch()){pass();return;}
                state=Step::Start;block=0;single(handshake());return;
            }
            if(c!=SOH&&c!=STX)return;
        }
        rx+=char(c);
        size_t size=rx[0]==SOH?128:1024;
        if(rx.size()<size+3+(sum?1:2))return;
        auto s=std::move(rx);rx.clear();
        Byte seq=s[1];
        View body(s.data()+3,size);
        bool good=Byte(s[2])==255-seq;
        if(sum){Byte v=0;for(Byte b:body)v+=b;good&=v==Byte(s.back());}
        else good&=xfer::crc16(View(s).substr(3))==0;
        if(!good){xyInvalid();return;}
        if(seq==Byte(block-1)&&state==Step::Blocks){
            if(stream()){abortCall("Unexpected duplicate");return;}
            tx("\006");if(!seq&&batch()&&position==0)single(handshake());return;
        }
        if(seq!=block){xyInvalid();return;}
        advance();
        if(state==Step::Start){
            if(!body[0]){single(ACK);pass();return;}
            startFile(body,false);state=Step::Blocks;block=1;
            if(!stream())tx("\006");
            single(handshake());return;
        }
        if(hasSize){
            if(position>=length){abortCall("Excess file data");return;}
            body=body.substr(0,size_t(std::min<uint64_t>(body.size(),length-position)));
        }
        writeBytes(body);++block;
        if(!stream())single(ACK);
    }

    // ZMODEM. Headers from us are hex (CRC16). Accept both CRC widths for
    // incoming binary headers and payloads. Never execute remote commands.
    enum { RQ=0,RI=1,SI=2,ZA=3,ZF=4,ZN=6,ZFIN=8,POS=9,DATA=10,END=11,CRC=13 };
    bool wide=false,esc=false,zData=false,discard=false;
    int pad=0,encoding=0,zType=0,zCount=0,zOO=0,trail=0;
    Byte zEnd=0;
    std::string check;
    uint32_t zWant=0;
    static void quoted(std::string& out,Byte c){
        if((c&0x60)==0){out+=char(CAN);out+=char(c^64);}
        else out+=char(c);
    }
    static std::string subpacket(std::string data,Byte end,bool crc32){
        std::string out;
        for(Byte b:data)quoted(out,b);
        out+=char(CAN);out+=char(end);
        data+=char(end);auto n=data.size();xfer::appendCheck(data,crc32);
        for(Byte b:View(data).substr(n))quoted(out,b);
        return out;
    }
    // Use a binary header for any frame followed by subpackets.
    static std::string binary(Byte t,uint32_t val,bool use32){
        std::string out="*\030";out+=use32?'C':'A';
        std::string h(1,char(t));xfer::little(h,val);xfer::appendCheck(h,use32);
        for(Byte b:h)quoted(out,b);
        return out;
    }
    void offer(){
        if(finished==queue.size()){state=Step::Finish;transmit(xfer::header(ZFIN));return;}
        state=Step::Meta;
        transmit(binary(ZF,1u<<24,z32send)+subpacket(metadata(),'k',z32send));
    }
    bool z32send=false;
    size_t zWindow=8192;
    void zSendData(){
        if(position==length){state=Step::End;transmit(xfer::header(END,uint32_t(position)));return;}
        state=Step::Blocks;
        std::string buf=binary(DATA,uint32_t(position),z32send);
        size_t group=0;
        while(group<zWindow){
            auto bytes=readBytes(std::min<size_t>(1024,zWindow-group));
            group+=bytes.size();
            bool eof=position==length;
            buf+=subpacket(std::move(bytes),eof?'h':group==zWindow?'k':'i',z32send);
            if(eof){
                state=Step::End;buf+=xfer::header(END,uint32_t(position));break;
            }
        }
        transmit(std::move(buf));
    }
    uint32_t prefix(uint32_t n){
        std::array<char,8192> bytes;
        uint32_t r=~0u;
        if(sending){source.clear();source.seekg(0);}
        else std::rewind(sink.stream.get());
        while(n){
            size_t wanted=std::min<size_t>(n,bytes.size());
            if(sending){
                if(!source.read(bytes.data(),wanted))throw std::runtime_error("Cannot verify source");
            }else if(std::fread(bytes.data(),1,wanted,sink.stream.get())!=wanted)
                throw std::runtime_error("Cannot verify partial");
            r=xfer::update32(r,{bytes.data(),wanted});n-=uint32_t(wanted);
        }
        if(!sending&&std::fseek(sink.stream.get(),0,SEEK_END))throw std::runtime_error("Cannot seek");
        if(sending)source.seekg(position);
        return ~r;
    }
    void zReady(){state=Step::Start;transmit(xfer::header(RI,0x23000000u));}
    void zReposition(){
        state=Step::Blocks;
        transmit(xfer::header(POS,uint32_t(position)));
    }
    void zHeader(Byte t,uint32_t value){
        if(t==7||t==12||t==16||t==18){abortCall("Peer abort or unsupported command");return;}
        if(t==ZN){retry();return;}
        if(sending){
            if(t==RI){
                if(state==Step::Start){
                    z32send=(value&(32u<<24))!=0;
                    if(value&65535)zWindow=std::clamp<size_t>(value&65535,128,8192);
                    advance();offer();
                }else if(state==Step::End){
                    source.close();++finished;
                    if(finished<queue.size())openSource();
                    advance();offer();
                }
            }else if(t==CRC&&state==Step::Meta){
                if(value>length){abortCall("Bad prefix request");return;}
                tx(xfer::header(CRC,prefix(value?value:uint32_t(length))));
            }else if(t==POS&&(state==Step::Meta||state==Step::Blocks||state==Step::End)){
                if(value>length){abortCall("Bad resume position");return;}
                if(state!=Step::Meta&&value<=position){
                    if(++retries>10){abortCall("Retry limit");return;}
                }else advance();
                position=value;source.clear();source.seekg(value);zSendData();
            }else if(t==ZA&&state==Step::Blocks&&value==position){
                advance();zSendData();
            }else if(t==ZFIN&&state==Step::Finish){
                tx("OO");pass();
            }else if(t==5){abortCall("Peer skipped file");}
            return;
        }
        if(t==RQ&&state==Step::Start){zReady();return;}
        if(t==SI||t==ZF||t==DATA){
            if(t==DATA&&(!sink.stream||state!=Step::Blocks)){abortCall("Unexpected data");return;}
            discard=t==DATA&&value!=position;
            if(discard)zReposition();
            zData=true;zType=t;zEnd=0;check.clear();resetTimer();return;
        }
        if(t==CRC&&state==Step::Prefix){
            if(value!=zWant){abortCall("Partial file does not match");return;}
            advance();zReposition();return;
        }
        if(t==END&&state==Step::Blocks){
            if(value!=position){zReposition();return;}
            finishFile();advance();zReady();return;
        }
        if(t==ZFIN&&state==Step::Start){
            state=Step::Finish;transmit(xfer::header(ZFIN));return;
        }
    }
    void zReset(){
        rx.clear();pad=encoding=0;esc=false;
        zData=false;zEnd=0;check.clear();trail=0;zCount=0;
    }
    void zDamaged(){
        zReset();
        if(++retries>10){abortCall("Damaged ZMODEM stream");return;}
        if(!sending&&state==Step::Blocks)zReposition();
        else tx(xfer::header(ZN));
    }
    void zPayload(){
        if(!discard){
            rx+=char(zEnd);
            std::string full=rx+check;
            if((wide&&xfer::update32(~0u,full)!=0xdebb20e3u)||(!wide&&xfer::crc16(full))){
                zDamaged();return;
            }
            rx.pop_back();
            if(zType==SI)transmit(xfer::header(ZA,1));
            if(zType==ZF){
                if(state==Step::Start){
                    startFile(rx,true);advance();
                    if(position){
                        state=Step::Prefix;zWant=prefix(uint32_t(position));
                        transmit(xfer::header(CRC,uint32_t(position)));
                    }else zReposition();
                }else if(state==Step::Blocks)zReposition();
                else retry();
            }
            if(zType==DATA){
                writeBytes(rx);advance();
                if(zEnd=='j'||zEnd=='k')transmit(xfer::header(ZA,uint32_t(position)));
            }
        }
        zData=zEnd=='i'||zEnd=='j';
        if(zData&&zType!=DATA){abortCall("Unexpected stream");return;}
        zEnd=0;check.clear();rx.clear();
    }
    void zFeed(Byte c){
        if(c==CAN){
            if(++cans>=5){stop("Peer cancelled");return;}
        }else cans=0;
        if(c==17||c==19||c==145||c==147)return;
        if(!sending&&state==Step::Finish&&c=='O'){
            if(++zOO==2)pass();
            return;
        }
        if(!zData&&!encoding){
            if(c=='*'){pad=1;return;}
            if(pad==1&&c==CAN){pad=2;return;}
            if(pad==2&&(c=='A'||c=='B'||c=='C')){
                encoding=c;wide=c=='C';esc=false;rx.clear();zCount=0;
            }
            pad=0;return;
        }
        if(encoding=='B'){
            if(trail){
                if(c=='\r')return;
                if(c!='\n'&&c!=138){zDamaged();return;}
                trail=0;
            }else{
                int v=xfer::hexDigit(c);
                if(v<0){zDamaged();return;}
                if(!(zCount++%2))rx+=char(v<<4);else rx.back()|=char(v);
                if(zCount==14)trail=1;
                return;
            }
        }else{
            if(!esc&&c==CAN){esc=true;return;}
            if(esc){
                esc=false;
                if(zData&&!zEnd&&c>='h'&&c<='k'){zEnd=c;return;}
                if(c=='l')c=127;
                else if(c=='m')c=255;
                else if((c&0x60)==64)c^=64;
                else {zDamaged();return;}
            }
            if(zData){
                if(zEnd){
                    check+=char(c);
                    if(check.size()==(wide?4u:2u))zPayload();
                }else if(rx.size()>=65536)abortCall("Oversized subpacket");
                else rx+=char(c);
                return;
            }
            rx+=char(c);
            if(rx.size()<(wide?9u:7u))return;
        }
        if((wide&&xfer::update32(~0u,rx)!=0xdebb20e3u)||(!wide&&xfer::crc16(rx))){
            zDamaged();return;
        }
        Byte type=rx[0];auto arg=xfer::decode(View(rx).substr(1));
        rx.clear();encoding=0;zHeader(type,arg);
    }

    // Basic binary Kermit. Short packets, single window, type-1 check.
    Byte kn=0;
    char qctl='#',qbin=0,eol=13;
    size_t kLimit=90;
    static char kCheck(View v){
        unsigned s=0;
        for(Byte c:v)s+=c;
        return char(32+((s+((s&192)>>6))&63));
    }
    void kPacket(char type,View data={}){
        if(data.size()>91)throw std::runtime_error("Oversized Kermit packet");
        std::string s{char(35+data.size()),char(32+kn),type};
        s+=data;s+=kCheck(s);s+=eol;
        transmit(char(1)+s);
    }
    std::string kInit(){
        return std::string{'~','(',' ','@','-','#',qbin?qbin:'Y','1',' ',' '};
    }
    void kConfig(View params){
        if(!params.empty()&&Byte(params[0])>=42&&Byte(params[0])<=126)
            kLimit=std::min<size_t>(90,Byte(params[0])-35);
        if(params.size()>4&&params[4]>' '&&params[4]<64)eol=params[4]-32;
        if(params.size()>5&&params[5]>32&&params[5]<127)qctl=params[5];
        if(params.size()>6){
            char c=params[6];if((c>32&&c<63)||(c>=96&&c<=126))qbin=c;
        }
    }
    std::string kEncode(View v){
        std::string out;
        for(Byte b:v){
            if(qbin&&(b&128)){out+=qbin;b&=127;}
            Byte lo=b&127;
            if(lo<32||lo==127){out+=qctl;b^=64;}
            else if(lo==Byte(qctl)||lo==Byte(qbin))out+=qctl;
            out+=char(b);
        }
        return out;
    }
    std::string kDecode(View v){
        std::string s;
        for(size_t j=0;j<v.size();++j){
            bool high=qbin&&v[j]==qbin;
            if(high&&++j==v.size())throw std::runtime_error("Bad eighth-bit prefix");
            Byte b=v[j];
            if(b=='#'){
                if(++j==v.size())throw std::runtime_error("Bad Kermit quote");
                b=v[j];if((b&127)>=63&&(b&127)<=95)b^=64;
            }
            s+=char(high?b|128:b);
        }
        return s;
    }
    void kOffer(){
        if(finished==queue.size()){state=Step::Batch;kPacket('B');return;}
        auto encoded=kEncode(filename);
        if(encoded.size()>kLimit)throw std::runtime_error("Kermit filename too long");
        state=Step::Meta;kPacket('F',encoded);
    }
    void kData(){
        if(position==length){state=Step::End;kPacket('Z');return;}
        state=Step::Blocks;
        std::string out;
        while(position<length&&out.size()+3<=kLimit)out+=kEncode(readBytes(1));
        kPacket('D',out);
    }
    void kAdvance(){advance();kn=(kn+1)&63;}
    void kHandle(Byte seq,char type,View data){
        if(type=='E'){stop("Peer reported error");return;}
        if(sending){
            if(type=='N'&&seq==kn){retry();return;}
            if(seq!=kn||type!='Y')return;
            kAdvance();
            switch(state){
            case Step::Start:kConfig(data);kOffer();break;
            case Step::Meta:case Step::Blocks:kData();break;
            case Step::End:
                source.close();++finished;if(finished<queue.size())openSource();
                kOffer();break;
            case Step::Batch:pass();break;
            default:break;
            }
            return;
        }
        if(seq==((kn+63)&63)){retry();return;}
        if(seq!=kn){kPacket('N');return;}
        if(type=='S'&&state==Step::Start){
            kConfig(data);kPacket('Y',kInit());state=Step::Meta;kAdvance();return;
        }
        if(type=='B'&&state==Step::Meta){kPacket('Y');pass();return;}
        if(type=='F'&&state==Step::Meta){startFile(kDecode(data)+'\0',false);state=Step::Blocks;}
        else if(type=='D'&&state==Step::Blocks)writeBytes(kDecode(data));
        else if(type=='Z'&&state==Step::Blocks){
            if(data.starts_with('D')){abortCall("Peer discarded file");return;}
            finishFile();state=Step::Meta;
        }else{abortCall("Unsupported Kermit packet");return;}
        kPacket('Y');kAdvance();
    }
    void kFeed(Byte c){
        if(c==1){rx.clear();rx+=char(c);return;}
        if(rx.empty())return;
        rx+=char(c);
        if(rx.size()==2&&(c<35||c>126)){rx.clear();return;}
        if(rx.size()!=size_t(Byte(rx[1])-32+2))return;
        auto s=std::move(rx);rx.clear();
        if(kCheck(View(s).substr(1,s.size()-2))!=s.back()){
            if(sending)retry();else kPacket('N');return;
        }
        kHandle(Byte(s[2]-32),s[3],View(s).substr(4,s.size()-5));
    }
    bool begin(Protocol p,bool uploadFlag){
        if(active()||!send)return false;
        auto callback=std::move(send);
        *this=Transfer();send=std::move(callback);
        proto=p;sending=uploadFlag;state=Step::Start;advance();
        expires=Clock::now()+std::chrono::hours(4);
        message=sending?"Sending":"Receiving";return true;
    }
public:
    std::function<void(std::string_view)> send;
    bool upload(Protocol p,std::vector<std::filesystem::path> files){
        if(!begin(p,true))return false;
        try{
            if(files.empty()||files.size()>maxFiles||(p==Protocol::Xmodem&&files.size()!=1)){
                stop("Invalid upload selection");return false;
            }
            queue=std::move(files);openSource();
            if(proto==Protocol::Zmodem)transmit(xfer::header(RQ));
            if(proto==Protocol::Kermit)kPacket('S',kInit());
            return true;
        }catch(...){stop("Cannot open upload");return false;}
    }
    bool download(Protocol p,std::filesystem::path dir,bool resume=false){
        if(!begin(p,false))return false;
        try{
            if(dir.empty()||!std::filesystem::is_directory(dir)){stop("Choose a download directory");return false;}
            directory=std::filesystem::canonical(dir);mayResume=resume;
            if(proto==Protocol::Zmodem)zReady();
            else if(proto==Protocol::Kermit){} // wait for Send-Init
            else{
                if(!batch()){
                    startFile(View("download.bin\0",13),false);block=1;state=Step::Blocks;
                }
                single(handshake());
            }
            return true;
        }catch(const std::filesystem::filesystem_error&){stop("Download path unavailable");return false;}
        catch(const std::exception& e){stop(e.what());return false;}
    }
    size_t feed(std::string_view data){
        size_t n=0;
        try{
            while(active()&&n<data.size()){
                Byte c=data[n++];
                if(proto==Protocol::Zmodem)zFeed(c);
                else if(proto==Protocol::Kermit)kFeed(c);
                else if(sending)xySend(c);else xyRecv(c);
            }
            if(ok&&proto==Protocol::Kermit&&n<data.size()&&data[n]=='\r')++n;
        }catch(const std::filesystem::filesystem_error&){abortCall("Download path unavailable");}
        catch(const std::exception& e){abortCall(e.what());}
        return n;
    }
    void tick(bool writable=true){
        if(!active())return;
        try{
            auto now=Clock::now();
            if(now>=expires){abortCall("Maximum transfer time");return;}
            if(sending&&stream()&&state==Step::Blocks&&!paused&&writable){xyData();return;}
            if(now<deadline)return;
            if(proto==Protocol::Zmodem){
                zReset();
                if(!sending&&state==Step::Blocks)last=xfer::header(POS,uint32_t(position));
            }else if(proto!=Protocol::Kermit){
                rx.clear();
                if(!sending&&proto==Protocol::Xmodem&&!position&&retries>=2){sum=true;last=char(NAK);}
                if(!sending&&state==Step::Blocks&&position)last=char(NAK);
                if(stream()&&state==Step::Blocks){abortCall("YMODEM-G timeout");return;}
            }
            retry();
        }catch(const std::exception& e){abortCall(e.what());}
    }
    void cancel(){abortCall("Cancelled");}
    bool active() const{return state!=Step::None;}
    bool success() const{return ok;}
    std::string status() const{return message;}
    std::string name() const{return filename;}
    uint64_t done() const{return position;}
    uint64_t total() const{return length;}
    size_t completed() const{return finished;}
};
} // namespace relay
