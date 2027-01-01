#pragma once
// Measure only the current test process. No sample capture or tracking of other audio.
#include <mmdeviceapi.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <wrl/client.h>
// LLVM-MinGW only forward declares IAudioMeterInformation. Use the first
// documented vtable method and explicit IID.
struct RelayMeter : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetPeakValue(float *)=0;
};
inline constexpr GUID meterId={0xc02216f6,0x8c67,0x4b5b,{0x9d,0x00,0xd0,0x08,0xe7,0x3e,0x00,0x64}};
struct SessionMeter {
    Microsoft::WRL::ComPtr<RelayMeter> meter;
    float peak = -1;
    ULONGLONG next = 0;
    void attach(){
        using Microsoft::WRL::ComPtr;
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> speakers;
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> list;
        if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&devices))))return;
        if(FAILED(devices->GetDefaultAudioEndpoint(eRender,eMultimedia,&speakers)))return;
        if(FAILED(speakers->Activate(__uuidof(IAudioSessionManager2),CLSCTX_INPROC_SERVER,nullptr,(void**)manager.GetAddressOf())))return;
        if(FAILED(manager->GetSessionEnumerator(&list)))return;
        int n=0;list->GetCount(&n);
        for(int i=0;i<n;++i){
            ComPtr<IAudioSessionControl> session;
            ComPtr<IAudioSessionControl2> own;
            DWORD pid=0;
            if(SUCCEEDED(list->GetSession(i,&session))&&SUCCEEDED(session.As(&own))&&
               own->GetProcessId(&pid)==S_OK&&pid==GetCurrentProcessId()&&SUCCEEDED(own->QueryInterface(meterId,reinterpret_cast<void**>(meter.GetAddressOf()))))return;
        }
    }
    void tick(ULONGLONG now){
        if(now<next)return;
        if(!meter)attach();
        next=now+(meter?6:50);
        float current=0;
        if(meter&&SUCCEEDED(meter->GetPeakValue(&current)))peak=std::max(peak,current);
    }
};
