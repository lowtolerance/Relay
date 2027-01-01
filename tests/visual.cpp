// On Windows, link renderer.cpp with the same system libraries as Relay.
// On other platforms only the font tables and CRT reference are exercised.
#ifdef _WIN32
#include "../src/renderer.hpp"
#endif
#include "../src/retro.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
using namespace relay;
static void require(bool valid,const char *description){
    if(!valid)throw std::runtime_error(description);
}
template<int H,size_t N> static void table(const retro::Glyph<H>(&t)[N],int face){
    char32_t previous=0;
    for(const auto& item:t){
        require(item.code>previous,"glyph table order");
        previous=item.code;
        auto g=retro::lookup(face,item.code);
        require(g.row==item.row&&g.height==H,"lookup");
        for(int y=0;y<H;++y)for(int x=0;x<8;++x){
            require(g.sample(x,y,8,H)==bool(item.row[y]&(128>>x)),"native glyph mask");
            require(g.sample(x*2+1,y*3+2,16,3*H)==g.sample(x,y,8,H),"integer zoom");
        }
    }
}
static void portable(){
    table(retro::vga,1);table(retro::ega,2);table(retro::commodore,3);
    table(retro::topaz,4);table(retro::atari,5);
    require(!retro::lookup(0,'A').row&&!retro::lookup(5,0x10ffff).row,"fallback");
    for(int face=1;face<=5;face++){
        require(retro::lookup(face,'A').row&&retro::lookup(face,'g').row,"basic Latin");
        if(face<=2)for(char32_t c:std::u32string(
                U"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»"
                U"░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀"
                U"αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■"))
            require(retro::lookup(face,c).row,"missing CP437 glyph");
    }
    std::vector<uint32_t> screen(16,0xff000000),history,scratch;
    screen[5]=screen[9]=0xffffffff;
    retro::phosphor(screen,history,scratch,4,4,7,0);
    require(screen[9]==0xffffffff&&screen[5]==0xffc7c7c7,"scanlines");
    require(screen[10]>0xff000000&&screen[11]==0xff000000,"bloom");
    screen.assign(16,0xff000000);
    retro::phosphor(screen,history,scratch,4,4,4,retro::decay(32));
    require(screen[9]>0xff000000&&screen[9]<0xffffffff,"decay");
    screen.assign(16,0xff000000);
    retro::phosphor(screen,history,scratch,4,4,4,retro::decay(240));
    require(screen[9]==0xff000000,"decay cutoff");
    std::cout<<"PASS font lookup, pixel masks, CP437, CRT reference\n";
}
#ifdef _WIN32
static void graphics(){
    auto target=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,32,16,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(target!=nullptr,"hidden test surface");
    {
        Renderer r(target,true);
        Frame f;f.cols=4;f.rows=1;f.cells.resize(4);f.cursor=false;f.revisions={1};
        for(auto& cell:f.cells)cell.fg=0xffffff;
        f.cells[0].ch=U'A';f.cells[1].ch=U'▐';f.cells[2].ch=U'e';f.cells[2].mark[0]=0x301;f.cells[3].ch=U'é';
        const auto device=r.name();
        std::wcout<<L"Renderer: "<<device<<std::endl;
        for(int face=1;face<=5;++face){
            r.style(face,0);
            auto g=retro::lookup(face,'A');
            require(r.draw(f,8,g.height,false),"font render");
            // Read just a few pixels. Each readback synchronizes the GPU.
            for(int y:{0,3,g.height/2})for(int x:{0,3,5})
                require((r.readPixel(x,y)&0xffffff)==(g.sample(x,y,8,g.height)?0xffffffu:0u),"font change");
            if(face==1){
                for(int y=0;y<5;y++)for(int x=0;x<8;x++)
                    require(r.readPixel(16+x,y)==r.readPixel(24+x,y),"composed accent");
            }
        }
        r.style(1,0);
        Frame dec=f;
        dec.cells[0].attr=16|128;dec.cells[1].attr=32|128;
        dec.cells[2]=dec.cells[0];dec.cells[2].attr=16|256;dec.cells[3].attr=32|256;
        ++dec.revisions[0];
        require(r.draw(dec,8,16,false),"DECDHL font");
        auto a=retro::lookup(1,'A');
        for(int y:{2,7,12})for(int x:{3,7,11}){
            require((r.readPixel(x,y)&0xffffff)==(a.sample(x,y,16,32)?0xffffffu:0u),"DECDHL upper");
            require((r.readPixel(x+16,y)&0xffffff)==(a.sample(x,y+16,16,32)?0xffffffu:0u),"DECDHL lower");
        }
        r.style(1,7);
        require(r.draw(f,8,16,false),"postprocess");
        require(r.name()==device,"CRT should preserve GPU backend");
        require((r.readPixel(13,4)&255)>240&&(r.readPixel(13,5)&255)<220,"scanline output");
        require((r.readPixel(11,4)&255)>0,"edge glow");
        f.cells[1].ch=U' ';++f.revisions[0];
        require(r.draw(f,8,16,false)&&r.fading(),"persistence active");
        require((r.readPixel(13,4)&255)>0,"residual afterimage");
        Sleep(260);
        require(r.draw(f,8,16,false)&&!r.fading()&&(r.readPixel(13,4)&255)==0,"afterimage released");
        r.style(0,0);
        require(r.draw(f,8,16,false)&&!r.fading(),"reset");
        std::cout<<"PASS bitmap changes, combining accent, CRT effects and decay\n";
    }
    DestroyWindow(target);
}
#endif
int main()try{
    portable();
#ifdef _WIN32
    graphics();
#endif
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
