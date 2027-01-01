// Standalone C++20 regression test. Define RELAY_TEST_ICON_VT and link
// terminal.cpp and zlib to include the fragmented session integration test.
#include "../src/ripscrip.hpp"
#ifdef RELAY_TEST_ICON_VT
#include "../src/terminal.hpp"
#endif
#include <fstream>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

using namespace relay;
namespace fs=std::filesystem;
#define CHECK(c) do{if(!(c))throw std::runtime_error("line "+std::to_string(__LINE__)+": "+#c);}while(false)

// Six columns demonstrate every plane and two ignored padding bits per byte.
static const std::string sample("\x05\x00\x01\x00\x0f\x17\x27\x47\x20\x40\x98\xd4",12);
static const std::vector<uint8_t> expected{0,1,2,4,8,15,3,5,8,3,2,1};

static void decode(){
    for(auto bytes:{sample,sample+char(0xba)}){
        auto image=RipIcon::decode(bytes);
        CHECK(image&&image->width==6&&image->height==2&&image->pixels==expected);
    }
    for(size_t n=0;n<sample.size();++n)CHECK(!RipIcon::decode(sample.substr(0,n)));
    CHECK(!RipIcon::decode(sample+"xx"));
    CHECK(!RipIcon::decode(std::string(12,char(255))));
    auto wide=RipIcon::decode(std::string("\x08\0\0\0\x80\xff\0\0\0\0\0\x80",12));
    CHECK(wide&&wide->width==9&&wide->pixels.front()==8&&wide->pixels[7]==0&&wide->pixels[8]==9);
    std::string full(RipIcon::maxEncoded,0);
    full[0]=127;full[1]=2;full[2]=93;full[3]=1;
    CHECK(RipIcon::decode(full)->pixels.size()==640*350);
    full[0]=char(128);CHECK(!RipIcon::decode(full));
    full[0]=127;full[2]=94;CHECK(!RipIcon::decode(full));

    std::vector<uint8_t> page(640*350,5);
    int budget=100;
    for(int mode=0;mode<5;mode++){
        static constexpr int want[]={8,13,13,0,7};
        page[0]=5;
        CHECK(wide->stamp(page,0,0,1,0,mode,budget));
        CHECK(page[0]==want[mode]&&page[2]==5);
    }
    CHECK(!wide->stamp(page,632,0,639,349,0,budget));
    CHECK(!wide->stamp(page,-1,1,639,349,0,budget));
    CHECK(!wide->stamp(page,std::numeric_limits<int>::max(),1,639,349,0,budget));
    CHECK(!wide->stamp(page,0,0,639,349,5,budget));
    budget=8;
    CHECK(!wide->stamp(page,10,0,639,349,0,budget)&&page[10]==5);
    std::cout<<"PASS ICN header, planes, row padding, optional trailer, bounds and raster modes\n";
}
static void cache(){
    RipIcons icons;
    for(auto name:{"","..","../mail","a/b","a\\b","D:MAIL.ICN","//HOST/share","\\\\?\\C:\\X",
                   "a.icn:x","mail.bin","NUL.icn","CoM2","lpt9.hic","A.ICN "," A","..ICN",
                   "test.icn.icn","a*","a?","~.jpg",".icn","CONOUT$","A\x7f""B","b\xc3\xa9"})
        CHECK(!icons.import(name,sample)&&!icons.find(name));
    CHECK(!icons.import(std::string("a\0.icn",6),sample));
    CHECK(!icons.import(std::string(65,'A'),sample));
    CHECK(!icons.store("BAD",0,{1})&&!icons.store("BAD",2,{1})&&!icons.store("BAD",1,{16}));
    CHECK(icons.import("MAIL.iCn",sample)&&icons.size()==1&&icons.bytes()==12);
    auto old=icons.share("mail");
    CHECK(old&&old->pixels==expected&&icons.find("Mail.ICN")==old.get());
    CHECK(icons.store("mail",1,{1})&&icons.bytes()==1&&old->pixels==expected);
    CHECK(icons.store("MAIL.hic",1,{2})&&icons.find("mail.icn",true)->pixels[0]==2);
    for(size_t n=icons.size();n<RipIcons::maxEntries;++n)
        CHECK(icons.store("T"+std::to_string(n),1,{1}));
    CHECK(!icons.store("extra",1,{1})&&icons.store("mail",1,{9}));
    RipIcons large;
    std::vector<uint8_t> page(640*350,4);
    for(size_t n=0;n<RipIcons::maxPixels/page.size();++n)
        CHECK(large.store("P"+std::to_string(n),640,page));
    CHECK(!large.store("full",640,page)&&large.bytes()<=RipIcons::maxPixels);
    std::cout<<"PASS key filtering, immutable held image, session limits and replacement accounting\n";
}
static std::string flags(int bits){
    std::string n="0000";
    for(int i=3;i>=0;--i){n[i]="0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[bits%36];bits/=36;}
    return "1B000002"+n+"0000080F080700000E07000000";
}
static void scene(){
    auto icons=std::make_shared<RipIcons>();
    CHECK(icons->import("mail",sample));
    CHECK(icons->store("mail.HIC",6,std::vector<uint8_t>(12,4)));
    RipCanvas canvas(icons);
    auto px=[&](int x,int y){return canvas.render(80,43)->pixels[y*640+x];};
    canvas.run("*|1I010200110MAIL|1W0copy.icn|1P0A0A000");
    CHECK(px(2,2)==0xff0000aa&&px(11,10)==0xff0000aa);
    CHECK(icons->find("copy")&&icons->find("copy")->pixels==expected);
    canvas.run("*|1I000000010Copy|1W0ignored|1W0../bad|1W0bad.txt");
    CHECK(!icons->find("ignored")&&!icons->find("bad")&&px(3,0)==0xffaa0000);
    canvas.run("*|v0A0A0Z0Z|"+flags(128|1024|4096)+"|1U000000002500Mail<><>M^M");
    CHECK(canvas.regions().size()==1&&px(11,10)==0xff0000aa);
    auto field=canvas.regions().front();
    CHECK(field.left==10&&field.right==15&&field.top==10&&field.bottom==11);
    CHECK(field.hot&&field.hotX==10&&field.hotY==10&&field.command=="M\r");
    auto held=canvas.render(80,43)->pixels;
    field.hot->stampHeld(held,field.hotX,field.hotY,canvas.palette(),11,10);
    CHECK(held[10*640+11]==0xffaa0000&&held[10*640+12]==px(12,10)&&held[11*640+10]==px(10,11));
    field.hot->stampHeld(held,field.hotX,field.hotY,canvas.palette());
    CHECK(held[10*640+11]==0xffaa0000&&px(11,10)==0xff0000aa);
    canvas.run("*|"+flags(128|1024|4096)+"|1U000000002510copy<><>M");
    CHECK(canvas.regions().size()==1&&canvas.regions()[0].invert&&!canvas.regions()[0].hot);
    CHECK(px(0,0)==0xffffffff);
    canvas.run("*|"+flags(128|64)+"|1U000000000000mail|1U050500000000");
    CHECK(px(6,5)==0xff0000aa);
    canvas.run("*|"+flags(128|1024)+"|1U000000002500missing<><>Hidden");
    CHECK(canvas.regions().empty()&&px(0,0)==0xffffffff);
    std::cout<<"PASS 1I, 1W, copy, button extents, HIC, inverse fallback, auto-clip and missing icon\n";
}
struct TestDir {
    fs::path root=fs::temp_directory_path()/("relay-icons-"+std::to_string(std::random_device{}()));
    TestDir(){CHECK(fs::create_directory(root));}
    ~TestDir(){std::error_code ec;fs::remove_all(root,ec);}
};
static void put(const fs::path& p,std::string_view data){
    std::ofstream f(p,std::ios::binary);f.write(data.data(),data.size());CHECK(f.good());
}
static void folders(){
    TestDir tree;
    auto a=tree.root/"Board One",b=tree.root/"Board Two";
    fs::create_directory(a);fs::create_directory(b);
    put(a/"MaIl.IcN",sample);put(a/"mail.hic",sample);
    put(a/"BAD.ICN","oops");put(a/"README",sample);put(a/"run.exe",sample);
    put(a/"large.icn",std::string(RipIcon::maxEncoded+1,0));
    put(b/"mail.icn",std::string(8,0));put(b/"external.icn",sample);
    fs::create_directory(a/"sub");put(a/"sub"/"Nested.icn",sample);
    std::error_code ec;
    fs::create_symlink(b/"external.icn",a/"via.icn",ec);
    fs::create_hard_link(b/"external.icn",a/"hard.icn",ec);
    fs::create_directory_symlink(tree.root,tree.root/"alias",ec);
    CHECK(loadRipIcons(tree.root/"alias"/"Board One")->size()==0);
    CHECK(loadRipIcons({})->size()==0&&loadRipIcons("relative")->size()==0);
    CHECK(loadRipIcons(a/".."/"Board Two")->size()==0);
    auto one=loadRipIcons(a),two=loadRipIcons(b);
    CHECK(one->size()==2&&one->find("mail",true)&&one->find("mail")->width==6);
    CHECK(two->find("mail")&&two->find("mail")->width==1);
    RipCanvas scene(one);
    scene.run("*|c04|X0101|1C010101010|1W0MAIL.ICN|1W0created|1W0../escape");
    CHECK(one->find("mail")->pixels==std::vector<uint8_t>{4});
    CHECK(!two->find("created")&&!fs::exists(a/"created.icn")&&!fs::exists(tree.root/"escape.icn"));
    CHECK(loadRipIcons(a)->find("mail")->pixels==expected);
    fs::remove(a/"MaIl.IcN");
    CHECK(one->find("mail")&&one->find("mail")->width==1);
    std::cout<<"PASS local pack import, directory isolation, links, disk unchanged and cached reads\n";
}
#ifdef RELAY_TEST_ICON_VT
static void session(){
    Options opts;opts.rip=true;opts.ripIcons=std::make_shared<RipIcons>();
    CHECK(opts.ripIcons->import("mail",sample));
    Terminal terminal(opts);Frame f;
    auto feed=[&](std::string_view s){for(char c:s)terminal.feed(std::string_view(&c,1));terminal.snapshot(f);};
    feed("!|*|1I000000110MAIL|1W0TEMP\r\n");
    CHECK(f.images.size()==1&&f.images.front()->pixels[1]==0xff0000aa);
    terminal.resetRip();
    feed("!|1I000000010TEMP\r\n");
    CHECK(f.images.size()==1&&f.images.front()->pixels[1]==0xff0000aa);
    std::cout<<"PASS fragmented RIP icon stream and canvas reset\n";
}
#endif
int main()try{
    decode();cache();scene();folders();
#ifdef RELAY_TEST_ICON_VT
    session();
#endif
}catch(const std::exception& ex){std::cerr<<"FAIL "<<ex.what()<<"\n";return 1;}
