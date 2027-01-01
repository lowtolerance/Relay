#pragma once
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <cctype>
#include <cstdint>
namespace relay {
class WebSocket {
    std::string buffer,expected,message;
    int fragmented=0;
    static constexpr size_t limit=4*1024*1024;
    static void require(bool ok){
        if(!ok)throw std::runtime_error("Invalid WebSocket handshake or frame.");
    }
    static std::string b64(const unsigned char* bytes,int count){
        std::string result(4*((count+2)/3)+1,0);
        result.resize(EVP_EncodeBlock((unsigned char*)result.data(),bytes,count));
        return result;
    }
    static std::string trim(std::string s){
        auto a=s.find_first_not_of(" \t");
        return a==s.npos?"":s.substr(a,s.find_last_not_of(" \t")-a+1);
    }
    static std::string lower(std::string s){
        for(char& c:s)c=char(std::tolower((unsigned char)c));
        return s;
    }
    static bool validText(std::string_view s){
        int need=0;unsigned value=0,min=0;
        for(unsigned char c:s){
            if(need){
                if((c&192)!=128)return false;
                value=(value<<6)|(c&63);
                if(!--need&&(value<min||value>0x10ffff||(value>=0xd800&&value<=0xdfff)))return false;
            }else if(c<128)continue;
            else if(c>=194&&c<=223){need=1;value=c&31;min=128;}
            else if(c>=224&&c<=239){need=2;value=c&15;min=2048;}
            else if(c>=240&&c<=244){need=3;value=c&7;min=65536;}
            else return false;
        }
        return !need;
    }
public:
    bool ready=false,closing=false;
    std::string request(std::string host,int port,const std::string& path){
        require(!path.empty()&&path.front()=='/'&&path.size()<=2048&&path.find('#')==path.npos);
        for(unsigned char c:path)require(c>32&&c<127);
        if(host.find(':')!=host.npos)host="["+host+"]";
        unsigned char nonce[16],digest[EVP_MAX_MD_SIZE];unsigned len=0;
        require(RAND_bytes(nonce,16)==1);
        auto key=b64(nonce,16),seed=key+"258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        require(EVP_Digest(seed.data(),seed.size(),digest,&len,EVP_sha1(),nullptr)==1);
        expected=b64(digest,len);
        return "GET "+path+" HTTP/1.1\r\nHost: "+host+":"+std::to_string(port)+
            "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: "+key+"\r\n\r\n";
    }
    static std::string frame(int op,std::string_view data){
        unsigned char mask[4];require(RAND_bytes(mask,4)==1);
        std::string out(1,char(128|op));
        uint64_t n=data.size();
        out+=char(128|(n<126?n:n<=65535?126:127));
        for(int i=n<126?-1:n<=65535?8:56;i>=0;i-=8)out+=char(n>>i);
        out.append((char*)mask,4);
        size_t j=0;
        for(unsigned char c:data)out+=char(c^mask[j++%4]);
        return out;
    }
    template<class Data,class Control>
    void receive(std::string_view bytes,Data data,Control control){
        buffer.append(bytes);
        if(!ready){
            auto end=buffer.find("\r\n\r\n");
            if(end==buffer.npos){require(buffer.size()<16384);return;}
            require(end<16384);
            std::istringstream headers(buffer.substr(0,end+2));
            std::string line;
            std::getline(headers,line);
            require(line.starts_with("HTTP/1.1 101 "));
            bool upgrade=false,connection=false,accept=false;
            while(std::getline(headers,line)){
                require(!line.empty()&&line.back()=='\r');
                line.pop_back();
                auto pos=line.find(':');require(pos!=line.npos);
                auto name=lower(line.substr(0,pos)),v=trim(line.substr(pos+1));
                if(name=="upgrade")upgrade=lower(v)=="websocket";
                if(name=="connection"){
                    std::istringstream values(lower(v));
                    while(std::getline(values,v,','))connection|=trim(v)=="upgrade";
                }
                if(name=="sec-websocket-accept"){require(!accept&&v==expected);accept=true;}
                require(name!="sec-websocket-extensions"&&name!="sec-websocket-protocol");
            }
            require(upgrade&&connection&&accept);
            buffer.erase(0,end+4);ready=true;
        }
        size_t offset=0;
        while(buffer.size()-offset>=2&&!closing){
            auto p=(const unsigned char*)buffer.data()+offset;
            bool fin=p[0]&128;
            int op=p[0]&15;
            require(!(p[0]&112)&&!(p[1]&128));
            uint64_t n=p[1];size_t h=n==126?4:n==127?10:2;
            if(buffer.size()-offset<h)break;
            if(h>2){
                n=0;for(size_t i=2;i<h;i++)n=(n<<8)|p[i];
                require(n>=(h==4?126u:65536u));
            }
            require(n<=limit);
            if(op>=8)require(fin&&n<=125&&op<=10);
            else require(op<=2&&(op==0)==(fragmented!=0)&&message.size()+n<=limit);
            if(buffer.size()-offset<h+n)break;
            std::string_view body((char*)p+h,n);
            if(op==8){
                require(n!=1);
                if(n>=2){
                    int code=p[h]*256+p[h+1];
                    require(((code>=1000&&code<=1014&&code!=1004&&code!=1005&&code!=1006)
                        ||(code>=3000&&code<=4999))&&validText(body.substr(2)));
                }
                closing=true;control(frame(8,body));
            }else if(op==9)control(frame(10,body));
            else if(op<8){
                if(op)fragmented=op;
                message.append(body);
                if(fin){
                    require(fragmented!=1||validText(message));
                    if(!message.empty())data(std::string_view(message));
                    message.clear();fragmented=0;
                }
            }
            offset+=h+n;
        }
        buffer.erase(0,offset);
    }
};
}
