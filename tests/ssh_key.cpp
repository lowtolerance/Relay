// Format classification and filesystem policy. Uses only synthetic armor.
#include "ssh_key.hpp"
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
using namespace relay;
namespace fs=std::filesystem;
using relay::sshkey::Kind;
using relay::sshkey::envelope;

int main() {
    const auto good="SHA256:"+std::string(43,'A');
    assert(sshkey::validPin(good));
    assert(!sshkey::validPin(good+"="));
    assert(!sshkey::validPin(good.substr(1)));
    assert(!sshkey::validPin(good.substr(0,49)+"B"));
    assert(!sshkey::validPin("SHA256: "+std::string(42,'A')));
    assert(!sshkey::validPin("MD5:0f:33"));
    assert(!SshKeyFile{}.configured());
    assert((SshKeyFile{{},good}.configured()));
    assert((SshKeyFile{"test",{}}.configured()));

    // These are just the magic bytes and cipher names, with no actual key.
    auto open=[](const std::string& body) {
        return "-----BEGIN OPENSSH PRIVATE KEY-----\r\n"+body+"\r\n-----END OPENSSH PRIVATE KEY-----\r\n";
    };
    auto plain=open("b3BlbnNzaC1rZXktdjEAAAAABG5vbmU=");
    auto locked=open("b3BlbnNzaC1rZXktdjEAAAAA\r\nCmFlczI1Ni1jdHI=");
    assert(envelope(plain)==Kind::plain);
    assert(envelope(locked)==Kind::locked);
    assert(envelope(open("b3BlbnNzaC1rZXktdjEAAAAAAA=="))==Kind::invalid);
    assert(envelope(open("b3BlbnNzaC1rZXktdjEAAAD/AAAAAA=="))==Kind::invalid);
    assert(envelope(open("b3BlbnNzaC1rZXktdjEAAA?AAA=="))==Kind::invalid);
    assert(envelope(plain+locked)==Kind::invalid);
    assert(envelope(plain+std::string(1,'\0'))==Kind::invalid);
    assert(envelope(open(std::string(sshkey::limit,'A')))==Kind::invalid);
    for (size_t i=0;i<plain.size()-2;++i)
        assert(envelope(std::string_view(plain).substr(0,i))==Kind::invalid);
    assert(envelope("-----BEGIN RSA PRIVATE KEY-----\nProc-Type: 4,ENCRYPTED\nabc\n-----END RSA PRIVATE KEY-----")==Kind::locked);
    assert(envelope("-----BEGIN EC PRIVATE KEY-----\nabc\n-----END EC PRIVATE KEY-----")==Kind::plain);
    assert(envelope("-----BEGIN ENCRYPTED PRIVATE KEY-----\nabc\n-----END ENCRYPTED PRIVATE KEY-----")==Kind::locked);
    assert(envelope("-----BEGIN PRIVATE KEY-----\nabc\n-----END PRIVATE KEY-----")==Kind::plain);
    assert(envelope("-----BEGIN PRIVATE KEY-----\nabc\n-----END PUBLIC KEY-----")==Kind::invalid);
    assert(envelope("PuTTY-User-Key-File-3: ssh-ed25519")==Kind::invalid);

    assert(!sshkey::localPath("fixture.key"));
#ifdef _WIN32
    for (auto bad:{LR"(\\server\share\fixture.key)",LR"(\\?\C:\key)",LR"(C:\key:stream)",
                   LR"(C:\.\key)",LR"(C:\..\key)",LR"(C:\key.)",LR"(C:\key )"})
        assert(!sshkey::localPath(bad));
    assert(sshkey::localPath(LR"(C:\Users\Account Name\.ssh\id_ed25519)"));
    Board b;
    assert(!SshKey::eligible(b));
    b.user=L"fixture";
    assert(SshKey::eligible(b));
    b.ssh=false;
    assert(!SshKey::eligible(b));
#endif
    auto temp=fs::temp_directory_path()/("relay-key-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(temp)) return 1;
    struct Cleanup {fs::path dir; ~Cleanup(){std::error_code ec;fs::remove_all(dir,ec);}} cleanup{temp};
    auto fixture=temp/"fixture.key";
    assert(!sshkey::localPath(temp/".."/"other.key"));
    std::string data;
    assert(!sshkey::read(fixture,data));
    assert(!sshkey::read(temp,data));
    std::ofstream(fixture,std::ios::binary)<<plain;
#ifndef _WIN32
    fs::permissions(fixture,fs::perms::owner_read|fs::perms::owner_write|fs::perms::others_read);
    assert(!sshkey::read(fixture,data));
    fs::permissions(fixture,fs::perms::owner_read|fs::perms::owner_write);
    fs::create_symlink(fixture,temp/"symlink");
    assert(!sshkey::read(temp/"symlink",data));
    fs::create_directory_symlink(temp,temp/"sub");
    assert(!sshkey::read(temp/"sub"/"fixture.key",data));
#endif
    assert(sshkey::read(fixture,data) && data==plain);
    std::error_code ec;
    fs::create_hard_link(fixture,temp/"copy",ec);
    if (!ec) {
        assert(!sshkey::read(fixture,data));
        fs::remove(temp/"copy");
    }
    std::ofstream(fixture,std::ios::binary)<<std::string(sshkey::limit+1,'a');
    assert(!sshkey::read(fixture,data));
    std::ofstream(fixture,std::ios::binary).close();
    assert(!sshkey::read(fixture,data));
    std::cout<<"PASS SSH private key armor, pin and local file policy\n";
}
