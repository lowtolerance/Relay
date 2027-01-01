#include "../src/ripscrip.hpp"
#include <cstdlib>
#include <iostream>
using namespace relay;
#define CHECK(c) do {if(!(c)){std::cerr<<"Failed line "<<__LINE__<<"  "<<#c<<"\n";std::exit(1);}}while(0)
int main(){
    RipCanvas canvas;
    Frame f;
    auto run=[&](std::string_view s){
        canvas.run(s);
        f.regions=canvas.regions();
        f.images={canvas.render(80,43)};
    };
    auto pixel=[&](int x,int y){return f.images[0]->pixels[y*640+x];};
    run("*|1M00000030301000000first^M|1M000A0A0K0K0100000inner^m");
    CHECK(f.regions.size()==2);
    CHECK(ripClick(f,20,20,1280,700)->command=="inner\r");
    CHECK(ripClick(f,41,41,1280,700)->reset);
    CHECK(ripClick(f,42,42,1280,700)->invert);
    CHECK(!ripClick(f,-1,0,640,350)&&!ripClick(f,0,0,0,0));
    CHECK(!ripClick(f,640,350,640,350)&&!ripKey(f,'Z'));
    auto saved=f;
    run("1K|v0A0A0Z0Z|1M0000000Z0Z1000000A\\|B^M|v0000HR9P");
    CHECK(f.regions.size()==1&&ripClick(f,10,10,640,350)->command=="A|B\r");
    CHECK(!ripClick(f,9,10,640,350)&&!ripClick(f,36,35,640,350));
    CHECK(saved.regions.size()==2&&ripClick(saved,11,10,640,350)->reset);
    // Base 36 flags 00ZM = 1282. Plain, interactive, invertible.
    run("*|1B00000200ZM0000080F080700000E07000000|1U0K1C3C282520<>Mail<>M^M");
    CHECK(f.regions.size()==1&&ripKey(f,'m')&&ripKey(f,'M')&&ripKey(f,13));
    CHECK(!ripKey(f,3)&&!ripKey(f,0x14d));
    CHECK(ripKey(f,'m')->command=="M\r"&&pixel(22,50)==0xffaaaaaa);
    CHECK(ripClick(f,20,48,640,350)&&!ripClick(f,20,47,640,350));
    run("1B0A0A0200740000080F080700000E07000000|1U000000002500<>X<>disabled");
    CHECK(f.regions.size()==1);
    run("1K|1M0000000Z0Z0000000bad^Msecond|1M0000000Z0Z0000000bad^C|1U!!|1W0junk|1I0junk|1Rfile");
    CHECK(f.regions.empty());
    run(std::string("1M0000000Z0Z0000000")+std::string(257,'X'));
    CHECK(f.regions.empty());
    std::string many;
    for(int i=0;i<160;i++)many+="|1M0000000Z0Z0000000Y";
    run(many);CHECK(f.regions.size()==128);
    run("*|c0F|R00000A0A|S0104|F01010F");
    CHECK(f.regions.empty()&&pixel(1,1)==0xffaa0000&&pixel(0,0)==0xffffffff&&pixel(11,1)==0xff000000);
    auto frozen=f.images[0];
    run("S0202|B01010909");
    CHECK(pixel(1,1)==0xff00aa00&&pixel(1,2)==0xff000000&&frozen->pixels[641]==0xffaa0000);
    run("*|s737373737373737304|p0301010A01010A");
    CHECK(pixel(2,2)==0xffaa0000&&pixel(8,8)==0xff000000);
    run("*|=01000001|L00000A00");
    CHECK(pixel(0,0)==0xff000000&&pixel(2,0)==0xffffffff);
    run("*|c04|Z010202020302040203|1C010204020|1P0809000");
    CHECK(pixel(1,2)==0xffaa0000&&pixel(11,9)==0xffaa0000);
    run("1P0809010");CHECK(pixel(11,9)==0xff000000);
    run("*|1P0809000");CHECK(pixel(11,9)==0xff000000);
    run("*|cZZ|sZZZZZZZZZZZZZZZZZZ|SZZZZ|FZZZZ01|vZZZZ0000|pZZ|=ZZZZZZZZ|1M0|1B0|1U00");
    CHECK(f.regions.empty());
    // Group 1 is exclusive, 2 is additive. Definitions and toggles never transmit.
    run("*|1B0000020DMO0000080F080701000E07000000"
        "|1U000009091T10<>A<>[1:]A|1U0A000J091U00<>B<>[1:]B"
        "|1B00000200ZK0000080F080702010E07000000"
        "|1U000A090J1V00<>C<>[2:]C|1U0A0A0J0J1W00<>D<>[2:]D"
        "|1D00200Tag,8:?Your tag?Relay|1M00000K0J0Z0000000$?1$:$?2$:$TAG$^M");
    CHECK(f.regions.size()==5&&f.regions[0].checked&&!f.regions[1].checked);
    auto first=f.images[0];std::string output;
    CHECK(canvas.activate(*ripKey(f,'b'),output)&&output.empty());
    f.images={canvas.render(80,43)};
    CHECK(!canvas.regions()[0].checked&&canvas.regions()[1].checked&&f.regions[0].checked);
    CHECK(pixel(0,0)!=first->pixels[0]);
    CHECK(canvas.activate(*ripKey(f,'d'),output)&&canvas.activate(*ripKey(f,'c'),output)&&output.empty());
    auto send=canvas.regions()[4];CHECK(send.inputs.size()==1);
    auto& field=send.inputs[0];CHECK(field.width==8&&field.required&&field.name=="TAG"&&field.question=="Your tag");
    CHECK(canvas.activate(send,output)&&output=="B:CD:Relay\r");
    field.value=" ";
    CHECK(!canvas.activate(send,output)&&output.empty());
    field.value="x\rmore";CHECK(!canvas.activate(send,output));
    field.value="123456789";CHECK(!canvas.activate(send,output));
    field.value="$Z$^M";CHECK(canvas.activate(send,output)&&output=="B:CD:$Z$^M\r");
    CHECK(canvas.activate(*ripKey(f,'c'),output)&&output.empty());
    CHECK(canvas.activate(send,output)&&output=="B:D:$Z$^M\r");
    run("1D00000TAG,5:?Other?New");
    CHECK(!canvas.activate(send,output)&&output.empty());
    run("1K|1M0000000Z0Z0000000$?4$|1M0000000Z0Z0000000$INVALID.$|1M0000000Z0Z0000000$TAG$$TAG$");
    CHECK(f.regions.size()==3&&!canvas.activate(f.regions[0],output)&&!canvas.activate(f.regions[1],output));
    CHECK(f.regions[2].inputs.size()==1&&canvas.activate(f.regions[2],output)&&output=="NewNew");
    auto stale=f.regions.back();run("*");CHECK(!canvas.activate(stale,output));
    // Buttons from a clipboard, a scene-local named icon and its hot image.
    run("*|S0104|B00000202|1C000002020|1W0abc|1I0A0000000ABC.ICN"
        "|S0102|B00000202|1C000002020|1W0abc.hic"
        "|1B000002041S0000080F080700000E07000000|1U0K0000001T00abc<><>A");
    CHECK(pixel(10,0)==0xffaa0000&&pixel(20,0)==0xffaa0000);
    CHECK(f.regions.size()==1&&f.regions[0].hot&&f.regions[0].hotX==20);
    CHECK(f.regions[0].hot->pixels[0]==2);
    run("1B00000200SH0000080F080700000E07000000|1U0U0000001U00<><>B");
    CHECK(pixel(30,0)==0xff00aa00&&ripKey(f,'b'));
    run("1I0A0A00000../bad|1I0A0A00000gone");
    CHECK(pixel(10,10)==0xffffffff);
    std::cout<<"PASS RIP group selection, form input validation, stale actions, ICN/HIC and clipboard buttons\n";
    std::cout<<"PASS RIP mouse, buttons, hotkeys, viewport clipping, patterns, polygons, flood fill and input limits\n";
}
