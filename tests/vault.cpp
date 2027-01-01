// Synthetic credentials only. Never read the installed application's settings.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>
namespace fs = std::filesystem;
static fs::path sandbox;
static HRESULT isolated(HWND, int, HANDLE, DWORD, LPWSTR out) {
    if (sandbox.empty() || sandbox.native().size() >= MAX_PATH)
        return E_FAIL;
    lstrcpyW(out, sandbox.c_str());
    return S_OK;
}
#define SHGetFolderPathW isolated
#include "../src/vault.hpp"
#undef SHGetFolderPathW

static void check(bool ok, const char *name) {
    if (!ok)
        throw std::runtime_error(name);
}
struct Lab {
    Lab() {
        auto dir = fs::temp_directory_path() / (L"relay-qa-vault-" + std::to_wstring(std::random_device{}()));
        check(fs::create_directory(dir), "private test directory");
        sandbox = dir;
    }
    ~Lab() {
        std::error_code err;
        fs::remove_all(sandbox, err);
    }
};
static std::string contents(const fs::path &file) {
    std::ifstream in(file, std::ios::binary);
    check(in.good(), "test read");
    return {std::istreambuf_iterator<char>(in), {}};
}
static bool contains(const std::string &data, std::string_view secret) {
    auto utf = relay::wide(secret);
    auto w = std::string_view(reinterpret_cast<const char *>(utf.data()), sizeof(wchar_t) * utf.size());
    return data.find(secret) != data.npos || data.find(w) != data.npos;
}
int main() try {
    Lab lab;
    using namespace relay;
    const std::string key = "SHA256:" + std::string(43, 'A'), other = "SHA256:" + std::string(43, 'E');
    const std::string fake = "Relay!synthetic-pulse-9", bbs = "test-site-\xc3\xa9-13",
                      revised = "synthetic-revision-41";
    Board b;
    b.host = L"relay.invalid";
    b.port = 2222;
    b.user = L"Synthetic";
    check(fs::path(ini()).parent_path().parent_path() == sandbox, "LocalAppData redirected");
    check(Vault::login(b, key).empty() && !Vault::save(b, fake, true), "reject unpinned board");
    check(writeConfig(L"HostKeys", b.key(), L"invalid"), "test invalid pin");
    check(!Vault::save(b, fake, true), "reject invalid pin");
    check(writeConfig(L"HostKeys", b.key(), wide(key).c_str()), "test pin");
    check(!Vault::save(b, "", false) && !Vault::save(b, std::string(513, 'x'), true), "size checks");
    check(!Vault::save(b, "a\rb", true) && !Vault::saveSite(b, "\xff", true),
          "reject controls and invalid UTF8");
    check(Vault::save(b, fake, false), "save current-user DPAPI credential");
    check(Vault::exists(b) && !Vault::automatic(b), "default manual");
    check(Vault::login(b, key).empty() && Vault::login(b, key, true) == fake, "local consent");
    check(Vault::site(b, key).empty(), "no transport password fallback");
    check(Vault::saveSite(b, bbs, false) && Vault::site(b, key).empty(), "script opt-in required");
    check(Vault::saveSite(b, bbs, true) && Vault::site(b, key) == bbs, "script opt-in");
    check(Vault::save(b, revised, true) && Vault::automatic(b), "replace and opt-in");
    auto answer = Vault::login(b, key);
    check(answer == revised && Vault::site(b, key) == bbs, "separate roles");
    Vault::wipe(answer);
    check(answer.empty(), "wipe");
    auto file = Vault::path(b), site = Vault::path(b, true);
    check(file != site && fs::exists(file) && fs::exists(site), "separate protected files");
    for (auto &entry : fs::directory_iterator(fs::path(file).parent_path())) {
        auto data = contents(entry.path());
        check(!contains(data, fake) && !contains(data, bbs) && !contains(data, revised),
              "no cleartext on disk");
    }
    Board a = b;
    a.host = L"RELAY.INVALID";
    check(Vault::path(a) == file && Vault::login(a, key) == revised, "case-independent hostname");
    a = b;
    a.user = L"synthetic";
    check(Vault::path(a) != file && Vault::login(a, key, true).empty(), "username case preserved");
    fs::copy_file(file, Vault::path(a));
    check(Vault::login(a, key, true).empty(), "same pin copied to another user");
    check(Vault::forget(a), "cleanup copied credential");
    a = b;
    a.port++;
    check(Vault::path(a) != file && Vault::login(a, key, true).empty(), "port isolation");
    a = b;
    a.ssh = false;
    check(Vault::path(a).empty() && !Vault::save(a, fake, true) && !Vault::saveSite(a, bbs, true) &&
              Vault::login(a, key, true).empty() && Vault::site(a, key).empty(),
          "no Telnet disclosure");
    check(Vault::login(b, other, true).empty() && Vault::site(b, other).empty(), "actual host mismatch");
    check(writeConfig(L"HostKeys", b.key(), wide(other).c_str()), "test changed host");
    check(Vault::login(b, key, true).empty() && Vault::login(b, other, true).empty() &&
              Vault::site(b, other).empty() && !Vault::exists(b),
          "saved host mismatch");
    check(writeConfig(L"HostKeys", b.key(), wide(key).c_str()), "restore test pin");
    check(Vault::login(b, key) == revised, "original binding");
    fs::copy_file(file, site, fs::copy_options::overwrite_existing);
    check(Vault::site(b, key).empty(), "role substitution rejected");
    fs::resize_file(file, 8);
    check(Vault::login(b, key, true).empty(), "truncated entry");
    check(writeConfig(L"HostKeys", b.key(), nullptr), "clear test pin");
    check(Vault::forget(b) && !fs::exists(file) && !fs::exists(site), "remove stale credentials");
    check(Vault::forget(b), "idempotent forget");
    std::cout << "PASS isolated DPAPI credentials, consent, SSH pin, user, role, replacement, deletion\n";
    return 0;
} catch (const std::exception &err) {
    std::cerr << "FAIL vault: " << err.what() << "\n";
    return 1;
}
