#include "../src/terminal.hpp"
#include "../src/indexed.hpp"
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
// Test bridge. LF separates complete APC streams in the local pipe only.
int main(){
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);
    _setmode(_fileno(stdout),_O_BINARY);
#endif
    relay::Terminal t({},[](std::string_view s){std::cerr<<s<<std::flush;});
    std::string s;
    while(std::getline(std::cin,s)){
        for(size_t i=0;i<s.size();i+=67)t.feed(std::string_view(s).substr(i,67));
        relay::Frame f;
        t.snapshot(f);
        if(f.images.empty())continue;
        auto im=f.images.at(0);
        if(!im->indexed)return 2;
        std::cout.put(im->indexed->seq);
        std::cout.write((char*)im->pixels.data(),im->pixels.size()*4).flush();
    }
}
