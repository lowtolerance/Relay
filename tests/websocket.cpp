#include "websocket.hpp"
#include <cassert>
#include <iostream>
using namespace relay;
int main(){
    WebSocket ws;
    std::string received,pong;
    auto feed=[&](std::string_view s){
        ws.receive(s,[&](auto data){received+=data;},[&](auto p){pong=p;});
    };
    auto rejects=[&](std::string_view s){
        WebSocket bad;
        bad.ready=true;
        try{bad.receive(s,[](auto){},[](auto){});}catch(const std::runtime_error&){return;}
        assert(false);
    };
    auto request=ws.request("::1",8080,"/idx");
    assert(request.starts_with("GET /idx HTTP/1.1\r\nHost: [::1]:8080\r\n"));
    try{feed("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: wrong\r\n\r\n");assert(false);}
    catch(const std::runtime_error&){}
    ws=WebSocket{};ws.ready=true;
    for(char c:std::string("\x02\x01x\x89\x01z\x80\x01y"))feed({&c,1});
    assert(received=="xy"&&pong.size()==7&&(unsigned char)pong[0]==138&&(pong[2]^pong[6])=='z');
    rejects("\x82\x81xxxxa");rejects("\x83\x01x");rejects("\x80\x01x");
    rejects("\x81\x02\xc0\x80");rejects("\x09\x01x");rejects("\x88\x01x");
    rejects(std::string_view("\x82\x7e\x00\x01x",5));
    rejects(std::string_view("\x82\x7f\x00\x00\x00\x00\x00\x40\x00\x01",10));
    for(size_t n:{125,126,65535,65536}){
        auto v=ws.frame(2,std::string(n,'a'));
        assert(v.size()==n+4+(n<=125?2:n<=65535?4:10));
        assert((v[1]&128)!=0);
    }
    feed("\x88\x02\x03\xe8");assert(ws.closing&&(unsigned char)pong[0]==136);
    std::cout<<"PASS upgrade rejection, fragmented binary, ping, masking, bounds, UTF-8, close\n";
}
