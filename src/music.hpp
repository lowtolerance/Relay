#pragma once
#include "midi.hpp"
#ifndef LIBXMP_STATIC
#define LIBXMP_STATIC
#endif
#include <xmp.h>
#include <memory>
#include <array>
#include <string_view>
#include <cstdint>

namespace relay {
// One live decoder for the music channel and one for the ambient channel.
// All input is memory-backed. Accept only common self-contained module formats.
class MusicPlayer {
    xmp_context context=nullptr;
    std::unique_ptr<MidiPlayer> midi;
    std::array<int16_t,1024> stereo{};
    const int16_t* next=nullptr;
    size_t left=0;
    bool loaded=false, playing=false;
public:
    MusicPlayer()=default;
    MusicPlayer(const MusicPlayer&)=delete;
    ~MusicPlayer(){
        if(playing)xmp_end_player(context);
        if(loaded)xmp_release_module(context);
        if(context)xmp_free_context(context);
    }
    static bool recognized(std::string_view s, bool isMidi){
        if(s.size()>2*1024*1024)return false;
        if(isMidi)return s.starts_with("MThd") || (s.size()>12&&s.starts_with("RIFF")&&s.substr(8,4)=="RMID");
        if(s.size()<96)return false;
        if(s.starts_with("IMPM")||s.starts_with("Extended Module: ")||s.substr(44,4)=="SCRM")return true;
        if(s.size()<1084)return false;
        auto type=s.substr(1080,4);
        if(type=="M.K."||type=="M!K!"||type=="FLT4"||type=="FLT8"||type=="OCTA")return true;
        auto digit=[](char c){return c>='0'&&c<='9';};
        return digit(type[0]) && (type.substr(1)=="CHN" || (digit(type[1])&&type.substr(2)=="CH"));
    }
    bool open(std::string_view s,bool isMidi){
        if(context||midi||!recognized(s,isMidi))return false;
        if(isMidi){
            midi=std::make_unique<MidiPlayer>();
            return midi->open(s)&&midi->active();
        }
        context=xmp_create_context();
        if(!context||xmp_load_module_from_memory(context,s.data(),long(s.size()))<0)return false;
        loaded=true;
        if(xmp_start_player(context,44100,0)<0)return false;
        playing=true;
        xmp_set_player(context,XMP_PLAYER_INTERP,XMP_INTERP_SPLINE);
        return true;
    }
    bool read(float &l,float &r){
        if(!left){
            if(midi){
                left=midi->render(stereo.data(),stereo.size()/2);
                if(!left)return false;
                next=stereo.data();
            }else{
                if(!playing||xmp_play_frame(context)!=0)return false;
                xmp_frame_info frame{};
                xmp_get_frame_info(context,&frame);
                if(frame.loop_count||!frame.buffer||frame.buffer_size<4||frame.buffer_size%4)return false;
                next=static_cast<const int16_t*>(frame.buffer);
                left=size_t(frame.buffer_size)/4;
            }
        }
        l=*next++/32768.f;r=*next++/32768.f;--left;
        return true;
    }
    bool ended() const {return midi && !left && !midi->active();}
};
}
