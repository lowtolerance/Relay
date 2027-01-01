#include "renderer.hpp"
#include "retro.hpp"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <utility>

namespace relay {
namespace {
using Microsoft::WRL::ComPtr;
constexpr int Side=2048;

// Each box drawing edge occupies two bits, clockwise from up (low bits).
// 0 absent, 1 light, 2 heavy, 3 double.
constexpr uint8_t edges[]={
    0x44,0x88,0x11,0x22,0x44,0x88,0x11,0x22,0x44,0x88,0x11,0x22,0x14,0x18,0x24,0x28,
    0x50,0x90,0x60,0xa0,0x05,0x09,0x06,0x0a,0x41,0x81,0x42,0x82,0x15,0x19,0x16,0x25,
    0x26,0x1a,0x29,0x2a,0x51,0x91,0x52,0x61,0x62,0x92,0xa1,0xa2,0x54,0x94,0x58,0x98,
    0x64,0xa4,0x68,0xa8,0x45,0x85,0x49,0x89,0x46,0x86,0x4a,0x8a,0x55,0x95,0x59,0x99,
    0x56,0x65,0x66,0x96,0x5a,0xa5,0x69,0x9a,0xa9,0xa6,0x6a,0xaa,0x44,0x88,0x11,0x22,
    0xcc,0x33,0x1c,0x34,0x3c,0xd0,0x70,0xf0,0x0d,0x07,0x0f,0xc1,0x43,0xc3,0x1d,0x37,
    0x3f,0xd1,0x73,0xf3,0xdc,0x74,0xfc,0xcd,0x47,0xcf,0xdd,0x77,0xff,0x14,0x50,0x41,
    0x05,0x44,0x44,0x00,0x40,0x01,0x04,0x10,0x80,0x02,0x08,0x20,0x48,0x21,0x84,0x12
};

bool geometry(char32_t ch,int x,int y,int w,int h){
    int cx=w/2,cy=h/2;
    if(ch>=0x2580 && ch<=0x259f){
        int n=int(ch)-0x2580;
        if(!n)return y<cy;
        if(n<=8)return y>=h-(n*h+4)/8;
        if(n<=15)return x<((16-n)*w+4)/8;
        if(n==16)return x>=(w+1)/2;
        if(n<=19)return false; // screen-space dithering
        if(n==20)return y<std::max(1,(h+4)/8);
        if(n==21)return x>=w-std::max(1,(w+4)/8);
        constexpr int quadrant[]={4,8,1,13,9,7,11,2,6,14};
        return (quadrant[n-22]&(1<<((x>=cx)+2*(y>=cy))))!=0;
    }
    if(ch>=0x2800&&ch<=0x28ff){
        constexpr int bit[]={0,3,1,4,2,5,6,7};
        int col=x*2/w,row=y*4/h;
        return ((ch-0x2800)&(1<<bit[row*2+col])) &&
            std::abs(4*x+2-(col*2+1)*w)<=w*2/3 &&
            std::abs(8*y+4-(row*2+1)*h)<=h*2/3;
    }
    if(ch<0x2500||ch>0x257f)return false;
    int n=int(ch)-0x2500;
    int t=std::max(1,(std::min(w,h)+4)/11),gap=std::max(1,(std::min(w,h)+3)/6);
    if(n>=0x71&&n<=0x73){
        int d=(2*y+1)*w;
        return (n!=0x71&&std::abs((2*x+1)*h-d)<=h*t)||
               (n!=0x72&&std::abs((2*(w-x)-1)*h-d)<=h*t);
    }
    if((n>=4&&n<=11)||(n>=0x4c&&n<=0x4f)){
        int count=n>=0x4c?2:n>=8?4:3;
        int len=n&2?h:w,pos=n&2?y:x;
        if(pos*count/len!=(pos+1)*count/len)return false;
    }
    auto dir=[&](int i){return (edges[n]>>(i*2))&3;};
    for(int i=0;i<4;i++){
        int kind=dir(i);if(!kind)continue;
        bool horiz=i&1;
        int a=(horiz?x-cx:y-cy)*(i==0||i==3?-1:1);
        int b=horiz?y-cy:x-cx;
        int neg=dir(horiz?0:3),pos=dir(horiz?2:1);
        int thickness=kind==2?t*2:t;
        if(kind==3){
            int rail=b<0?-gap:gap;
            b-=rail;
            a+=(rail<0?neg:pos)==3?-gap:(neg==3||pos==3)?gap:0;
        }else if((neg==3||pos==3)&&!dir(i^2))a-=gap;
        if(a>=-thickness/2&&b>=-thickness/2&&b<(thickness+1)/2)return true;
    }
    return false;
}

struct Rasterizer {
    HDC dc=nullptr;
    HGDIOBJ prevBmp=nullptr,prevFont=nullptr;
    HBITMAP bitmap=nullptr;
    HFONT fonts[4]{};
    uint32_t *dib=nullptr;
    int cw=0,ch=0,font=0;
    void release(){
        if(dc){
            if(prevFont)SelectObject(dc,prevFont);
            if(prevBmp)SelectObject(dc,prevBmp);
            DeleteDC(dc);
        }
        if(bitmap)DeleteObject(bitmap);
        for(auto& f:fonts){if(f)DeleteObject(f);f=nullptr;}
        dc=nullptr;bitmap=nullptr;prevBmp=prevFont=nullptr;dib=nullptr;cw=ch=0;
    }
    ~Rasterizer(){release();}
    bool setup(int w,int h){
        release();
        dc=CreateCompatibleDC(nullptr);if(!dc)return false;
        BITMAPINFO info{};
        auto &b=info.bmiHeader;
        b.biSize=sizeof(b);b.biWidth=2*w;b.biHeight=-h;b.biPlanes=1;
        b.biBitCount=32;b.biCompression=BI_RGB;
        void *ptr=nullptr;
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&ptr,nullptr,0);
        if(!bitmap||!ptr)return false;
        dib=static_cast<uint32_t*>(ptr);
        prevBmp=SelectObject(dc,bitmap);
        for(int i=0;i<4;i++){
            fonts[i]=CreateFontW(h,w,0,0,(i&1)?FW_BOLD:FW_NORMAL,i&2,0,0,
                DEFAULT_CHARSET,OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,
                FIXED_PITCH|FF_MODERN,L"Consolas");
            if(!fonts[i])return false;
        }
        prevFont=SelectObject(dc,fonts[0]);
        SetTextAlign(dc,TA_CENTER|TA_TOP|TA_NOUPDATECP);
        SetBkColor(dc,RGB(0,0,0));SetTextColor(dc,RGB(255,255,255));
        cw=w;ch=h;return true;
    }
    // A new text glyph needs GDI only on its first encounter.
    void raster(char32_t c,int style,int width,uint8_t *dst,char32_t m1,char32_t m2){
        wchar_t buf[6]{};
        int len=0;
        auto append=[&](char32_t u){
            if(u>0x10ffff||(u>=0xd800&&u<=0xdfff))u=0xfffd;
            if(u<=0xffff)buf[len++]=wchar_t(u);
            else{
                u-=0x10000;
                buf[len++]=wchar_t(0xd800+(u>>10));
                buf[len++]=wchar_t(0xdc00+(u&1023));
            }
        };
        append(c);
        if(m1){
            append(m1);
            if(m2)append(m2);
            wchar_t composed[6]{};
            const int n=FoldStringW(MAP_PRECOMPOSED,buf,len,composed,6);
            if(n>0){
                std::copy_n(composed,n,buf);len=n;
                if(n==1)c=buf[0];
            }
        }
        auto glyph=font&&len<=2&&(!m1||len==1)?retro::lookup(font,c):retro::Mask{};
        const bool edges=(c>=0x2500&&c<=0x259f)||(c>=0x2800&&c<=0x28ff);
        // Bitmap rails are exact at integer PC zoom. Fractional cells use
        // geometry to avoid dropping thin strokes during downsampling.
        if(edges&&(font>2||!glyph.row||width%8||ch%glyph.height))glyph={};
        if(!m1&&(c==0||c==32||c==160)){
            for(int y=0;y<ch;y++)std::memset(dst+y*Side,0,width);
        }else if(glyph.row){
            for(int y=0;y<ch;y++)for(int x=0;x<width;x++)
                dst[y*Side+x]=glyph.sample(x,y,width,ch)?255:0;
        }else if(edges){
            for(int y=0;y<ch;y++)for(int x=0;x<width;x++)
                dst[y*Side+x]=geometry(c,x,y,width,ch)?255:0;
        }else{
            SelectObject(dc,fonts[style&3]);
            RECT r={0,0,width,ch};
            ExtTextOutW(dc,width/2,0,ETO_OPAQUE|ETO_CLIPPED,&r,buf,len,nullptr);
            GdiFlush();
            for(int y=0;y<ch;y++)for(int x=0;x<width;x++)
                dst[y*Side+x]=uint8_t(dib[y*cw*2+x]>>8);
        }
    }
};
struct Packed { uint32_t uv,fg,bg,flags; };
struct Atlas {
    Rasterizer rasterizer;
    std::vector<uint8_t> pixels=std::vector<uint8_t>(Side*Side);
    struct Key {
        uint32_t code;
        char32_t mark1,mark2;
        bool operator==(const Key&)const=default;
    };
    struct Hash {
        size_t operator()(const Key& k)const{
            return k.code^(size_t(k.mark1)*0x9e3779b1u)^(size_t(k.mark2)*0x85ebca77u);
        }
    };
    std::unordered_map<Key,uint32_t,Hash> lookup;
    std::array<uint32_t,512> fast{};
    int x=0,y=0,first=Side,end=0;
    bool overflow=false;
    void reset(){
        lookup.clear();fast.fill(UINT32_MAX);x=y=end=0;first=Side;overflow=false;
    }
    bool nativeShade()const{
        return rasterizer.cw%8==0&&((rasterizer.font==1&&rasterizer.ch%16==0)||
            (rasterizer.font==2&&rasterizer.ch%14==0));
    }
    uint32_t glyph(char32_t c,uint16_t attr,char32_t m1=0,char32_t m2=0){
        const int style=(attr&1)|((attr&4)>>1);
        const bool wide=(attr&16)!=0;
        if(c>=0x2591&&c<=0x2593&&!nativeShade())c=32;
        unsigned half=(attr>>7)&3;
        const Key key{uint32_t(c)|(style<<21)|(wide<<23)|(half<<24),m1,m2};
        unsigned slot=(c<256)?unsigned(c):(c>=0x2500&&c<=0x259f)?256+unsigned(c)-0x2500:512;
        if(wide||style||half||m1||m2)slot=512;
        if(slot<512&&fast[slot]!=UINT32_MAX)return fast[slot];
        if(auto it=lookup.find(key);it!=lookup.end())return it->second;
        int w=rasterizer.cw*(wide?2:1),h=rasterizer.ch;
        if(x+w>Side){x=0;y+=h;}
        if(y+h>Side){overflow=true;return 0;}
        uint32_t uv=uint32_t(x)|(uint32_t(y)<<16);
        auto out=pixels.data()+y*Side+x;
        // GDI centers a narrow glyph in a wider rectangle. For DEC text,
        // double the source pixels instead, as the hardware would.
        if(!rasterizer.font&&wide&&(half||c<128)){
            rasterizer.raster(c,style,w/2,out,m1,m2);
            for(int j=0;j<h;++j)
                for(int i=w-1;i>0;--i)out[j*Side+i]=out[j*Side+i/2];
        }else rasterizer.raster(c,style,w,out,m1,m2);
        // DECDHL. Expand in place away from the source half. Odd cell
        // heights share their middle source row at the two-row boundary.
        if(half==1)for(int i=h-1;i>0;--i)
            std::copy_n(out+(i/2)*Side,w,out+i*Side);
        if(half==2)for(int i=0;i<h-1;++i)
            std::copy_n(out+((i+h)/2)*Side,w,out+i*Side);
        first=std::min(first,y);end=std::max(end,y+h);x+=w;
        if(slot<512)fast[slot]=uv;
        lookup.emplace(key,uv);
        return uv;
    }
};

// A single fullscreen triangle fetches cells and glyphs via integer texel
// loads. The geometry of the terminal never needs a vertex buffer.
constexpr char Shader[]=R"SHADER(
cbuffer Layout : register(b0) {
    uint2 tile; float2 inverseTile;
    int2 grid; int2 cursor;
    float2 origin; float2 scaleUV;
};
Texture2D<uint4> cells : register(t0);
Texture2D<float> masks : register(t1);
Texture2D<float4> picture : register(t2);
float4 vertex(uint i:SV_VertexID) : SV_Position {
    return float4(i==1?3.0:-1.0,i==2?-3.0:1.0,0.0,1.0);
}
float3 unpackColor(uint value) {
    return float3((value>>16)&255,(value>>8)&255,value&255)*(1.0/255.0);
}
float4 textPS(float4 p:SV_Position) : SV_Target {
    int2 cell=int2(p.xy*inverseTile);
    if(any(cell>=grid))return float4(0,0,0,1);
    uint4 data=cells.Load(int3(cell,0));
    uint2 pixel=uint2(p.xy);
    uint2 local=pixel-uint2(cell)*tile;
    uint2 uv=uint2(data.x&65535,data.x>>16);
    float a=masks.Load(int3(uv+local,0));
    uint shade=data.w>>8;
    if(shade!=0) {
        uint threshold=(((pixel.x^pixel.y)&1)<<1)|(pixel.y&1);
        a=threshold<shade?1.0:0.0;
    }
    if(((data.w&2)!=0&&local.y+2==tile.y)||((data.w&8)!=0&&local.y==tile.y/2))a=1.0;
    float3 rgb=lerp(unpackColor(data.z),unpackColor(data.y),a);
    if(all(cell==cursor))rgb=1.0-rgb;
    return float4(rgb,1.0);
}
float4 imagePS(float4 p:SV_Position) : SV_Target {
    return picture.Load(int3(int2((p.xy-origin)*scaleUV),0));
}
// CRT postprocess. tile.x holds flags and inverseTile.x holds the
// remaining intensity. grid is the viewport in pixels for this pass.
Texture2D<float4> scene : register(t3);
Texture2D<float4> previous : register(t4);
float3 beam(int2 at){
    float3 v=scene.Load(int3(clamp(at,int2(0,0),grid-1),0)).rgb;
    return v*v;
}
float4 crtPS(float4 p:SV_Position) : SV_Target {
    int2 at=int2(p.xy);
    float3 rgb=scene.Load(int3(at,0)).rgb;
    if((tile.x&2u)!=0u){
        float3 light=beam(at+int2(-1,0))+beam(at+int2(1,0))+
                     beam(at+int2(0,-1))+beam(at+int2(0,1));
        rgb+=0.055*light*(1.0-rgb);
    }
    if((tile.x&1u)!=0u&&(at.y&1)!=0)rgb*=0.78;
    if(inverseTile.x>0.0)
        rgb=max(rgb,previous.Load(int3(at,0)).rgb*inverseTile.x);
    return float4(rgb,1.0);
}
)SHADER";
struct Uniforms {
    unsigned tileW,tileH;
    float invW,invH;
    int cols,rows,cx,cy;
    float originX=0,originY=0,scaleX=0,scaleY=0;
};
static_assert(sizeof(Uniforms)==48);
struct Texture {
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11ShaderResourceView> view;
    int width=0,height=0;
    bool create(ID3D11Device* device,int w,int h,DXGI_FORMAT fmt,UINT extra=0) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=1;d.ArraySize=1;d.Format=fmt;
        d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|extra;
        view.Reset();tex.Reset();
        if(FAILED(device->CreateTexture2D(&d,nullptr,&tex)) ||
           FAILED(device->CreateShaderResourceView(tex.Get(),nullptr,&view)))return false;
        width=w;height=h;return true;
    }
};
struct Picture : Texture {std::shared_ptr<const Image> source;};
bool valid(const Image& img){
    return img.w>0&&img.h>0&&img.w<=8192&&img.h<=8192&&
        img.cols>0&&img.rows>0&&img.cols<=16384&&img.rows<=16384&&
        img.x>=0&&img.y>=0&&img.x<16384&&img.y<16384&&
        img.pixels.size()==size_t(img.w)*img.h;
}
// Frame::images are opaque by contract. A game covering all text cells can
// bypass the full text shader even on a window with leftover margin pixels.
bool coversText(const Frame& f){
    for(const auto& p:f.images){
        if(p&&p->x==0&&p->y==0&&p->cols>=f.cols&&p->rows>=f.rows&&valid(*p))return true;
    }
    return false;
}
struct Device {
    bool offscreen=false;
    int width=0,height=0;
    std::wstring label;
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain> swap;
    bool deferred=false, nonblocking=true;
    ComPtr<ID3D11Texture2D> output;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> textPS,imagePS;
    ComPtr<ID3D11Buffer> uniforms;
    Texture grid,atlas;
    // Allocated only when CRT effects are active.
    Texture scene,previous;
    ComPtr<ID3D11PixelShader> crtPS;
    ComPtr<ID3D11RenderTargetView> sceneTarget;
    bool hasPrevious=false;
    void forget(){
        sceneTarget.Reset();scene=Texture{};previous=Texture{};hasPrevious=false;
    }
    bool prepare(unsigned effects){
        if(!effects){
            if(scene.tex)forget();
            return true;
        }
        if(!crtPS){
            ComPtr<ID3DBlob> bytecode,log;
            HRESULT hr=D3DCompile(Shader,sizeof(Shader)-1,nullptr,nullptr,nullptr,
                "crtPS","ps_4_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&bytecode,&log);
            if(FAILED(hr)){
                if(log)OutputDebugStringA(static_cast<const char*>(log->GetBufferPointer()));
                return false;
            }
            if(FAILED(d->CreatePixelShader(bytecode->GetBufferPointer(),
                       bytecode->GetBufferSize(),nullptr,&crtPS)))return false;
        }
        if(width!=scene.width||height!=scene.height){
            forget();
            if(!scene.create(d.Get(),width,height,DXGI_FORMAT_B8G8R8A8_UNORM,
                             D3D11_BIND_RENDER_TARGET)||
               FAILED(d->CreateRenderTargetView(scene.tex.Get(),nullptr,&sceneTarget)))return false;
        }
        if((effects&4)&&!previous.tex&&
           !previous.create(d.Get(),width,height,DXGI_FORMAT_B8G8R8A8_UNORM))return false;
        return true;
    }
    std::vector<Picture> pics;
    bool compile(){
        auto build=[](const char* entry,const char* profile){
            ComPtr<ID3DBlob> bytecode,log;
            HRESULT hr=D3DCompile(Shader,sizeof(Shader)-1,nullptr,nullptr,nullptr,
                entry,profile,D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&bytecode,&log);
            if(FAILED(hr)&&log)OutputDebugStringA(static_cast<const char*>(log->GetBufferPointer()));
            return bytecode;
        };
        auto vs=build("vertex","vs_4_0"),ps=build("textPS","ps_4_0"),im=build("imagePS","ps_4_0");
        return vs && ps && im &&
            SUCCEEDED(d->CreateVertexShader(vs->GetBufferPointer(),vs->GetBufferSize(),nullptr,&vertex)) &&
            SUCCEEDED(d->CreatePixelShader(ps->GetBufferPointer(),ps->GetBufferSize(),nullptr,&textPS)) &&
            SUCCEEDED(d->CreatePixelShader(im->GetBufferPointer(),im->GetBufferSize(),nullptr,&imagePS));
    }
    bool setup(HWND hwnd,bool hidden,bool warp) {
        offscreen=hidden;
        D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
        const auto driver=warp?D3D_DRIVER_TYPE_WARP:D3D_DRIVER_TYPE_HARDWARE;
        if(FAILED(D3D11CreateDevice(nullptr,driver,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT|
            D3D11_CREATE_DEVICE_SINGLETHREADED,levels,3,D3D11_SDK_VERSION,&d,nullptr,&ctx)))return false;
        label=warp?L"D3D11 WARP":L"D3D11";
        if(!hidden){
            ComPtr<IDXGIDevice1> dx;
            ComPtr<IDXGIAdapter> adapter;
            ComPtr<IDXGIFactory> factory;
            if(FAILED(d.As(&dx)) || FAILED(dx->GetAdapter(&adapter)) ||
               FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))))return false;
            dx->SetMaximumFrameLatency(1);
            DXGI_SWAP_CHAIN_DESC sc{};
            sc.BufferCount=2;sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_DISCARD;
            sc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
            sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
            sc.OutputWindow=hwnd;sc.SampleDesc.Count=1;sc.Windowed=TRUE;
            if(FAILED(factory->CreateSwapChain(d.Get(),&sc,&swap))){
                sc.BufferCount=1;sc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
                if(FAILED(factory->CreateSwapChain(d.Get(),&sc,&swap)))return false;
            }
            factory->MakeWindowAssociation(hwnd,DXGI_MWA_NO_ALT_ENTER);
        }else label+=L" offscreen";
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=sizeof(Uniforms);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        bd.Usage=D3D11_USAGE_DYNAMIC;bd.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        if(FAILED(d->CreateBuffer(&bd,nullptr,&uniforms))||
           !atlas.create(d.Get(),Side,Side,DXGI_FORMAT_R8_UNORM)||!compile())return false;
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vertex.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(0,1,uniforms.GetAddressOf());
        return true;
    }
    ~Device(){ if(ctx){ctx->ClearState();ctx->Flush();} }
    bool fit(int w,int h) {
        if(w==width&&h==height&&target)return true;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        target.Reset();output.Reset();
        width=w;height=h;
        if(swap){
            if(FAILED(swap->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0)))return false;
            if(FAILED(swap->GetBuffer(0,IID_PPV_ARGS(&output))))return false;
        }else{
            D3D11_TEXTURE2D_DESC td{};
            td.Width=w;td.Height=h;td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
            td.Format=DXGI_FORMAT_B8G8R8A8_UNORM;td.BindFlags=D3D11_BIND_RENDER_TARGET;
            if(FAILED(d->CreateTexture2D(&td,nullptr,&output)))return false;
        }
        return SUCCEEDED(d->CreateRenderTargetView(output.Get(),nullptr,&target));
    }
    bool pass(const Uniforms& u,int w,int h){
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(uniforms.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&m)))return false;
        std::memcpy(m.pData,&u,sizeof(u));ctx->Unmap(uniforms.Get(),0);
        D3D11_VIEWPORT vp{u.originX,u.originY,float(w),float(h),0.f,1.f};
        ctx->RSSetViewports(1,&vp);
        ctx->Draw(3,0);
        return true;
    }
    bool draw(Uniforms u,const Frame& f,const Atlas& a,const Packed* cells,int first,int end,bool vsync,
              unsigned effects,float held,bool capture){
        if(!prepare(effects))return false;
        if(grid.width!=f.cols||grid.height!=f.rows){
            if(!grid.create(d.Get(),f.cols,f.rows,DXGI_FORMAT_R32G32B32A32_UINT))return false;
            first=0;end=f.rows;
        }
        if(first<end){
            D3D11_BOX box{0,UINT(first),0,UINT(f.cols),UINT(end),1};
            ctx->UpdateSubresource(grid.tex.Get(),0,&box,cells+first*f.cols,f.cols*sizeof(Packed),0);
        }
        if(a.first<a.end){
            D3D11_BOX box{0,UINT(a.first),0,Side,UINT(a.end),1};
            ctx->UpdateSubresource(atlas.tex.Get(),0,&box,a.pixels.data()+a.first*Side,Side,0);
        }
        ID3D11RenderTargetView *destination=effects?sceneTarget.Get():target.Get();
        ctx->OMSetRenderTargets(1,&destination,nullptr);
        if(coversText(f)){
            if(f.cols*u.tileW<unsigned(width)||f.rows*u.tileH<unsigned(height)){
                constexpr float black[4]={0,0,0,1};
                ctx->ClearRenderTargetView(destination,black);
            }
        }else{
            ID3D11ShaderResourceView* views[]={grid.view.Get(),atlas.view.Get()};
            ctx->PSSetShaderResources(0,2,views);
            ctx->PSSetShader(textPS.Get(),nullptr,0);
            if(!pass(u,width,height))return false;
        }
        if(!f.images.empty())ctx->PSSetShader(imagePS.Get(),nullptr,0);
        pics.resize(f.images.size());
        for(size_t i=0;i<pics.size();++i){
            const auto &src=f.images[i];
            if(!src||!valid(*src))continue;
            int x=src->x*u.tileW,y=src->y*u.tileH;
            int w=src->cols*u.tileW,h=src->rows*u.tileH;
            if(x>=width||y>=height)continue;
            Picture& p=pics[i];
            if(p.source!=src){
                if((p.width!=src->w||p.height!=src->h)&&
                    !p.create(d.Get(),src->w,src->h,DXGI_FORMAT_B8G8R8A8_UNORM))return false;
                ctx->UpdateSubresource(p.tex.Get(),0,nullptr,src->pixels.data(),src->w*4,0);
                p.source=src;
            }
            ctx->PSSetShaderResources(2,1,p.view.GetAddressOf());
            u.originX=float(x);u.originY=float(y);u.scaleX=float(src->w)/w;u.scaleY=float(src->h)/h;
            if(!pass(u,std::min(w,width-x),std::min(h,height-y)))return false;
        }
        ID3D11ShaderResourceView* empty[3]{};
        ctx->PSSetShaderResources(0,3,empty);
        if(effects){
            ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
            ID3D11ShaderResourceView* images[]={scene.view.Get(),hasPrevious?previous.view.Get():nullptr};
            ctx->PSSetShaderResources(3,2,images);
            ctx->PSSetShader(crtPS.Get(),nullptr,0);
            Uniforms post{effects,0,hasPrevious?held:0.f,0.f,width,height,-1,-1};
            if(!pass(post,width,height))return false;
            ctx->PSSetShaderResources(3,2,empty);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            if(effects&4){
                ctx->CopyResource(previous.tex.Get(),output.Get());
                hasPrevious=true;
            }
        }
        if(capture)return true;
        deferred=false;
        if(!swap)return true;
        // A busy compositor should not block keyboard dispatch. The UI
        // will retry the newest frame rather than queuing this one.
        const bool async=!vsync && nonblocking;
        HRESULT hr=swap->Present(vsync?1:0,async?DXGI_PRESENT_DO_NOT_WAIT:0);
        if(async && hr==DXGI_ERROR_WAS_STILL_DRAWING){
            deferred=true;
            return true;
        }
        if(async && (hr==DXGI_ERROR_INVALID_CALL || hr==E_INVALIDARG)){
            nonblocking=false;
            hr=swap->Present(0,0);
        }
        return SUCCEEDED(hr);
    }
    bool readback(std::vector<uint32_t>& pixels){
        if(!output || width<=0 || height<=0)return false;
        ComPtr<ID3D11Texture2D> staging;
        D3D11_TEXTURE2D_DESC desc{};
        output->GetDesc(&desc);
        if(desc.Width!=unsigned(width)||desc.Height!=unsigned(height)||
           desc.Format!=DXGI_FORMAT_B8G8R8A8_UNORM||desc.SampleDesc.Count!=1)return false;
        desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        desc.BindFlags=desc.MiscFlags=0;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,&staging)))return false;
        pixels.resize(size_t(width)*height);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->CopyResource(staging.Get(),output.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m))){pixels.clear();return false;}
        auto src=static_cast<const uint8_t*>(m.pData);
        for(int y=0;y<height;++y)
            std::memcpy(pixels.data()+size_t(y)*width,src+size_t(y)*m.RowPitch,size_t(width)*4);
        ctx->Unmap(staging.Get(),0);
        return true;
    }
    uint32_t pixel(int x,int y){
        if(!offscreen||!output||x<0||y<0||x>=width||y>=height)return 0;
        ComPtr<ID3D11Texture2D> staging;
        D3D11_TEXTURE2D_DESC desc{};
        output->GetDesc(&desc);desc.Width=desc.Height=1;
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,&staging)))return 0;
        D3D11_BOX box{UINT(x),UINT(y),0,UINT(x+1),UINT(y+1),1};
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,output.Get(),0,&box);
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)))return 0;
        auto color=*static_cast<uint32_t*>(m.pData);
        ctx->Unmap(staging.Get(),0);return color;
    }
};

// Last resort for disabled Direct3D and graphics-driver loss. Keep the same
// glyph masks and pixel centers even when the window needs an ordinary DIB.
uint32_t blend(uint32_t fg,uint32_t bg,unsigned a){
    if(a==255)return fg;
    if(!a)return bg;
    uint32_t value=0;
    for(auto shift:{0,8,16}){
        auto c=(((fg>>shift)&255)*a+((bg>>shift)&255)*(255-a)+127)/255;
        value|=(c<<shift);
    }
    return value;
}
} // namespace

struct Renderer::Impl {
    HWND hwnd;
    bool offscreen;
    std::unique_ptr<Device> device;
    Atlas atlas;
    std::vector<Packed> cells;
    std::vector<uint64_t> rev;
    int cols=0,rows=0,sw=0,sh=0;
    std::vector<uint32_t> cpu;
    bool invalid=true;
    unsigned crt=0;
    uint64_t painted=0,until=0;
    int cursorX=-1,cursorY=-1;
    std::vector<std::weak_ptr<const Image>> shown;
    std::vector<uint32_t> previous,scratch;
    void clearEffects(){
        painted=until=0;
        shown.clear();
        std::vector<uint32_t>().swap(previous);
        std::vector<uint32_t>().swap(scratch);
        if(device)device->forget();
    }
    explicit Impl(HWND window,bool hidden):hwnd(window),offscreen(hidden){
        for(bool warp:{false,true}){
            auto candidate=std::make_unique<Device>();
            if(candidate->setup(hwnd,hidden,warp)){device=std::move(candidate);break;}
        }
    }
    void packRow(const Cell* src,Packed* row,int w) {
        for(int x=0;x<cols;++x){
            const auto& c=src[x];
            // Wide cells share a single glyph extending over two columns.
            if(x>0 && (c.attr&32) && (src[x-1].attr&16)){
                row[x]=row[x-1];
                if((row[x].uv&65535u)+2*w<=Side)row[x].uv+=w;
                continue;
            }
            unsigned shade=(c.ch>=0x2591&&c.ch<=0x2593&&!atlas.nativeShade())?unsigned(c.ch)-0x2590:0;
            row[x]={atlas.glyph(c.ch,c.attr,c.mark[0],c.mark[1]),c.fg,c.bg,uint32_t((c.attr&255)|(c.link?2:0))|(shade<<8)};
        }
    }
    bool software(const Frame& f,int w,int h,unsigned effects,float held,bool capture){
        cpu.assign(size_t(sw)*sh,0xff000000);
        const int lines=coversText(f)?0:std::min(sh,h*rows);
        for(int y=0;y<lines;y++){
            int row=y/h,dy=y%h;
            for(int col=0;col<cols&&col*w<sw;col++){
                const auto& c=cells[row*cols+col];
                const auto mask=atlas.pixels.data()+((c.uv>>16)+dy)*Side+(c.uv&65535);
                const unsigned shade=c.flags>>8;
                const bool line=((c.flags&2)&&dy==h-2)||((c.flags&8)&&dy==h/2);
                const bool cursor=f.cursor&&row==f.cy&&col==f.cx;
                for(int dx=0;dx<w&&col*w+dx<sw;dx++){
                    int x=col*w+dx;
                    unsigned alpha=shade?255u*(unsigned(((x^y)&1)*2+(y&1))<shade):mask[dx];
                    uint32_t color=blend(c.fg,c.bg,line?255:alpha);
                    cpu[y*sw+x]=0xff000000|(cursor?color^0xffffff:color);
                }
            }
        }
        for(auto &img:f.images){
            if(!img||!valid(*img))continue;
            int x0=img->x*w,y0=img->y*h,dw=img->cols*w,dh=img->rows*h;
            for(int y=0;y<std::min(sh-y0,dh);++y){
                int sy=int((2LL*y+1)*img->h/(2LL*dh));
                for(int x=0;x<std::min(sw-x0,dw);++x){
                    int sx=int((2LL*x+1)*img->w/(2LL*dw));
                    cpu[(y+y0)*sw+x+x0]=img->pixels[sy*img->w+sx];
                }
            }
        }
        retro::phosphor(cpu,previous,scratch,sw,sh,effects,held);
        if(offscreen||capture)return true;
        HDC dc=GetDC(hwnd);
        if(!dc)return false;
        BITMAPINFO info{};auto& b=info.bmiHeader;
        b.biSize=sizeof(b);b.biWidth=sw;b.biHeight=-sh;b.biPlanes=1;
        b.biBitCount=32;b.biCompression=BI_RGB;
        int n=SetDIBitsToDevice(dc,0,0,sw,sh,0,0,0,sh,cpu.data(),&info,DIB_RGB_COLORS);
        ReleaseDC(hwnd,dc);
        return n>0;
    }
    bool draw(const Frame& f,int w,int h,bool vsync,bool capture=false){
        RECT rect{};
        if(!GetClientRect(hwnd,&rect))return false;
        if((sw!=rect.right||sh!=rect.bottom)&&crt)clearEffects();
        sw=rect.right;sh=rect.bottom;
        if(sw<=0||sh<=0)return !capture;
        if(capture&&size_t(sw)*sh>16777216)return false;
        if(w<1||h<1||w>256||h>512||sw>16384||sh>16384||
           f.cols<1||f.rows<1||f.cols>16384||f.rows>16384||
           f.cells.size()<size_t(f.cols)*f.rows)return false;
        if(atlas.rasterizer.cw!=w||atlas.rasterizer.ch!=h){
            if(!atlas.rasterizer.setup(w,h))return false;
            atlas.reset();invalid=true;
        }
        if(cols!=f.cols||rows!=f.rows){
            cols=f.cols;rows=f.rows;
            cells.resize(size_t(cols)*rows);
            rev.resize(rows);invalid=true;
        }
        int first=rows,end=0;
        for(int attempt=0;attempt<2;attempt++){
            if(atlas.overflow){atlas.reset();invalid=true;}
            if(atlas.lookup.empty())atlas.glyph(U' ',0); // blank fallback for atlas saturation
            for(int y=0;y<rows;++y){
                uint64_t stamp=size_t(y)<f.revisions.size()?f.revisions[y]:0;
                if(!invalid&&stamp&&stamp==rev[y])continue;
                packRow(f.cells.data()+y*cols,cells.data()+y*cols,w);
                first=std::min(y,first);end=y+1;rev[y]=stamp;
            }
            invalid=false;
            if(!atlas.overflow)break;
            if(attempt==1)atlas.overflow=false;
        }
        Uniforms u{unsigned(w),unsigned(h),1.f/w,1.f/h,cols,rows,f.cursor?f.cx:-1,f.cy};
        // Keep optional postprocess allocations bounded to two 64 MiB
        // surfaces. A larger output retains clean, unfiltered rendering.
        unsigned effects=size_t(sw)*sh<=16777216?crt:0;
        float held=0;
        if(effects&4){
            auto now=GetTickCount64();
            bool changed=first<end||cursorX!=u.cx||cursorY!=u.cy||shown.size()!=f.images.size();
            for(size_t i=0;!changed&&i<shown.size();++i)
                changed=shown[i].lock()!=f.images[i];
            if(changed){
                cursorX=u.cx;cursorY=u.cy;
                shown.assign(f.images.begin(),f.images.end());
                if(painted)until=now+240;
            }
            if(painted&&now<until)
                held=retro::decay(changed?std::min<uint64_t>(now-painted,34):now-painted);
            painted=now;
        }
        if(device){
            if(device->fit(sw,sh)&&device->draw(u,f,atlas,cells.data(),first,end,vsync,effects,held,capture)){
                atlas.first=Side;atlas.end=0;
                return true;
            }
            device.reset();
        }
        return software(f,w,h,effects,held,capture);
    }
};
Renderer::Renderer(HWND hwnd,bool offscreen):impl(std::make_unique<Impl>(hwnd,offscreen)){}
Renderer::~Renderer()=default;
bool Renderer::draw(const Frame& f,int cellWidth,int cellHeight,bool vsync){
    return impl->draw(f,cellWidth,cellHeight,vsync);
}
bool Renderer::capture(const Frame& f,int cellWidth,int cellHeight,std::vector<uint32_t>& pixels){
    pixels.clear();
    // A flip-discard swapchain does not retain the image after Present.
    // Draw once more into the current target and read it before any flip.
    impl->invalid=true;
    if(!impl->draw(f,cellWidth,cellHeight,false,true))return false;
    if(impl->device)return impl->device->readback(pixels);
    pixels=impl->cpu;
    return !pixels.empty();
}
bool Renderer::deferred() const {return impl->device && impl->device->deferred;}
void Renderer::resize(){impl->invalid=true;impl->clearEffects();}
void Renderer::style(int font,unsigned crt){
    font=font>=0&&font<=5?font:0;
    crt&=7;
    if(font==impl->atlas.rasterizer.font&&crt==impl->crt)return;
    if(font!=impl->atlas.rasterizer.font){
        impl->atlas.rasterizer.font=font;
        impl->atlas.reset();
        impl->invalid=true;
    }
    impl->crt=crt;
    impl->clearEffects();
}
bool Renderer::fading() const {
    return (impl->crt&4)!=0 && GetTickCount64()<impl->until;
}
std::wstring Renderer::name() const {
    if(impl->device)return impl->device->label;
    return impl->offscreen?L"CPU offscreen":L"GDI fallback";
}
uint32_t Renderer::readPixel(int x,int y){
    if(impl->device)return impl->device->pixel(x,y);
    if(x<0||y<0||x>=impl->sw||y>=impl->sh||impl->cpu.empty())return 0;
    return impl->cpu[size_t(y)*impl->sw+x];
}
} // namespace relay

