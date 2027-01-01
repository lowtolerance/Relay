#include "../src/transfers.hpp"
#include <iostream>
#include <iterator>
#include <random>

namespace fs=std::filesystem;
using namespace relay;
using namespace std;
using P=Protocol;
void check(bool b,string why){if(!b)throw runtime_error(why);}
struct Tree {
    fs::path path=fs::temp_directory_path()/("relay-tx-"+to_string(random_device{}()));
    Tree(){check(fs::create_directory(path),"temp");}
    ~Tree(){error_code ec;fs::remove_all(path,ec);}
};
string load(const fs::path& f){
    ifstream in(f,ios::binary);check(in.good(),"missing file");
    return {istreambuf_iterator<char>(in),{}};
}
void put(const fs::path& f,const string& data){ofstream out(f,ios::binary);out<<data;check(out.good(),"write file");}
string sample(int n){
    string s;for(int i=0;i<n;++i)s+=char(i*117);return s;
}

void exchange(P mode,bool resume=false,bool corrupt=false){
    Tree t;auto dst=t.path/"recv";fs::create_directory(dst);
    string content=sample(39713);
    put(t.path/"TEST.BIN",content);put(t.path/"EMPTY.TXT","");
    string a,b;bool sawPosition=false;
    Transfer tx,rx;tx.send=[&](string_view s){a+=s;};rx.send=[&](string_view s){b+=s;if(s==xfer::header(9,5123))sawPosition=true;};
    if(resume)put(dst/"TEST.BIN.part",content.substr(0,5123));
    check(rx.download(mode,dst,resume),"receive "+rx.status());
    vector<fs::path> files={t.path/"TEST.BIN"};
    if(mode!=P::Xmodem)files.push_back(t.path/"EMPTY.TXT");
    check(tx.upload(mode,files),"upload");
    bool flipped=false;
    for(int i=0;i<200000&&(tx.active()||rx.active());++i){
        if(corrupt&&!flipped&&a.size()>=128&&tx.done()>0&&tx.completed()==0){
            a[17]^=1;flipped=true;
        }
        if(b.find(xfer::header(9,5123))!=string::npos)sawPosition=true;
        auto fragment=[&](string& buf,Transfer& target){
            size_t n=min<size_t>(1+i%19,buf.size());
            if(target.active()&&n)buf.erase(0,target.feed(string_view(buf).substr(0,n)));
        };
        fragment(a,rx);fragment(b,tx);tx.tick(a.size()<8192);rx.tick();
        if(a.empty()&&b.empty()&&mode!=P::YmodemG)break;
    }
    check(tx.success()&&rx.success(),"transfer "+to_string(int(mode))+" "+tx.status()+" / "+rx.status()+" "+to_string(tx.done())+" "+to_string(rx.done()));
    check(!resume||sawPosition,"resume position");
    check(tx.completed()==files.size()&&rx.completed()==files.size(),"batch count");
    if(mode==P::Xmodem){
        content.resize((content.size()+127)/128*128,26);
        check(load(dst/"download.bin")==content,"XMODEM length");
    }else{
        check(load(dst/"TEST.BIN")==content,"bytes differ");
        check(load(dst/"EMPTY.TXT").empty(),"empty file");
    }
}
int main()try{
    check(xfer::crc16("123456789")==0x31c3,"CRC16");
    check(~xfer::update32(~0u,"123456789")==0xcbf43926,"CRC32");
    ZDetector detect;
    check(!detect.feed("noise**\030B00000"),"partial detection");
    check(detect.feed("0000000000\r\n"),"full detection");
    check(!detect.feed("**\030B00000000000001"),"wrong CRC");
    const auto rq=xfer::header(0,0x80ff1a11);
    for(size_t split=0;split<18;++split){
        detect.reset();
        check(!detect.feed(string(1000,'*')+rq.substr(0,split)),"premature offer");
        check(detect.feed(rq.substr(split)),"fragmented nonzero offer");
    }
    for(auto s:{"CON.bin","com2","a/b","../x","a:b","foo\\bar","test."," NUL","NUL .exe","x?.zip",".hidden","LPT1",""})
        check(!xfer::plain(s),"unsafe name");
    for(auto p:{P::Xmodem,P::Ymodem,P::YmodemG,P::Zmodem,P::Kermit}){
        exchange(p);
        cout<<"PASS protocol "<<int(p)<<" fragmented binary and wraparound\n";
    }
    exchange(P::Zmodem,true);
    exchange(P::Zmodem,false,true);
    exchange(P::Xmodem,false,true);
    exchange(P::Ymodem,false,true);
    Tree t;Transfer rx;string reply;
    rx.send=[&](string_view s){reply+=s;};
    put(t.path/"download.bin","keep");
    check(!rx.download(P::Xmodem,t.path),"overwrite");
    check(load(t.path/"download.bin")=="keep","existing content");
    check(rx.download(P::Ymodem,t.path),"batch");
    string packet="..\\AUTOEXEC.BAT";packet.resize(128,0);xfer::appendCheck(packet,false);
    rx.feed(string("\001\0\377",3)+packet);check(!rx.active()&&!rx.success(),"traversal");
    check(rx.download(P::Zmodem,t.path),"new receive");
    rx.feed(xfer::header(18));check(!rx.active()&&!rx.success(),"command reject");
    check(rx.download(P::YmodemG,t.path),"G");
    rx.feed(string("\001\0\377",3)+sample(130));check(!rx.active()&&!rx.success(),"G damaged frame");
    check(rx.download(P::Zmodem,t.path),"cancel");
    rx.cancel();check(!rx.active()&&!rx.success(),"cancel");
    check(!xfer::plain("bidi-\xe2\x80\xae.exe"),"bidirectional metacharacters");
    check(!xfer::plain(std::string(201,'a')),"length cap");
    fs::remove(t.path/"download.bin");
    check(rx.download(P::Xmodem,t.path),"X start");
    string pkt=sample(128);xfer::appendCheck(pkt,false);pkt=string("\001\001\376",3)+pkt;
    rx.feed(pkt);rx.feed(pkt);
    check(rx.feed("\004next prompt")==1,"terminal tail");
    check(rx.success()&&load(t.path/"download.bin")==sample(128),"duplicate not written");
    fs::remove(t.path/"download.bin");
    check(rx.download(P::Xmodem,t.path),"X start for concurrent destination");
    put(t.path/"download.bin","keep");rx.feed(pkt);rx.feed("\004");
    check(!rx.success()&&load(t.path/"download.bin")=="keep","no clobber on publish");
    fs::remove(t.path/"download.bin.part");fs::remove(t.path/"download.bin");
    put(t.path/"outside","safe");
    std::error_code ec;
    fs::create_hard_link(t.path/"outside",t.path/"download.bin.part",ec);
    if(!ec){
        check(!rx.download(P::Xmodem,t.path),"hard link");
        check(load(t.path/"outside")=="safe","link untouched");
        fs::remove(t.path/"download.bin.part");
    }
    {
        auto src=t.path/"F.DAT",part=t.path/"F.DAT.part";
        put(src,"abcdef");put(part,"xyz");
        auto up=t.path/"up";
        fs::create_directory(up);fs::rename(src,up/"F.DAT");
        Transfer tx;
        string wireA,wireB;tx.send=[&](string_view s){wireA+=s;};rx.send=[&](string_view s){wireB+=s;};
        check(tx.upload(P::Zmodem,{up/"F.DAT"}),"source");
        check(rx.download(P::Zmodem,t.path,true),"partial");
        for(int n=0;n<8&&rx.active();++n){
            rx.feed(wireA);wireA.clear();tx.feed(wireB);wireB.clear();
        }
        check(!rx.active()&&!rx.success()&&load(part)=="xyz"&&!fs::exists(src),"resume mismatch");
    }
    cout<<"PASS retries, checksums, verified resume, unsafe names, no clobber, cancel, command rejection\n";
}catch(const exception& e){cerr<<e.what()<<'\n';return 1;}
