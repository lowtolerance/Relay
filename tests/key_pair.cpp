// Only invoked by key_pair.mjs in a fresh fixture directory.
#include "network.hpp"
#include <iostream>
#include <string>
using namespace relay;

int main(int argc, char** argv) {
    if (argc!=4) return 2;
    const std::string mode=argv[1], pin=argv[3];
    const bool allowed=mode=="plain" || mode=="encrypted" || mode=="pem" || mode=="pkcs8" || mode=="crlf";
    const bool unlock=mode=="encrypted" || mode=="cancel" || mode=="wrong" || mode=="pem" || mode=="pkcs8" || mode=="crlf";
    Connection c{"127.0.0.1","relay","ansi-bbs",std::stoi(argv[2]),true};
    c.key={std::filesystem::current_path()/"fixture.key",pin};
    if (mode=="changed") c.key.pinned[7]=pin[7]=='A'?'B':'A';
    if (mode=="missing") c.key.pinned.clear();
    if (mode=="telnet") c.ssh=false;
    int trust=0, passwords=0, unlocks=0, online=0;
    std::string incoming;
    Callbacks cb;
    cb.trust=[&](std::string fp){++trust;return fp==pin && mode!="untrusted";};
    cb.password=[&](std::string){++passwords;return std::string{};};
    cb.keyPassphrase=[&] {
        ++unlocks;
        return std::string(mode=="cancel"?"":mode=="wrong"?"deliberately-wrong":"relay-test-only");
    };
    cb.ready=[&]{++online;};
    Network* active=nullptr;
    cb.data=[&](std::string_view s) {
        incoming+=s;
        if (incoming.size()>=5) active->stop();
    };
    Network net(std::move(c),std::move(cb));
    active=&net;
    auto result=net.run();
    bool verify=mode!="changed" && mode!="missing" && mode!="telnet";
    if (trust!=int(verify) || passwords || unlocks!=int(unlock) || online!=int(allowed) ||
        incoming!=(allowed?"READY":"") || (!allowed && result.find("SSH")==result.npos) ||
        result.find("relay-test-only")!=result.npos || result.find("fixture.key")!=result.npos) {
        std::cerr<<mode<<" trust="<<trust<<" passwords="<<passwords<<" unlocks="<<unlocks
            <<" online="<<online<<" received="<<incoming.size()<<" status="<<result<<"\n";
        return 1;
    }
    return 0;
}
