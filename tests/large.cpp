// Stress only the isolated directory profile. No network connections.
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <iostream>
static HRESULT isolated(HWND, int, HANDLE, DWORD, LPWSTR out) {
    DWORD n = GetCurrentDirectoryW(MAX_PATH, out);
    return n && n < MAX_PATH ? S_OK : E_FAIL;
}
#define SHGetFolderPathW isolated
#include "../src/config.hpp"
#undef SHGetFolderPathW
using namespace relay;
int main() try {
    auto require = [](bool value, const char *what) {
        if (!value)
            throw std::runtime_error(what);
    };
    require(std::filesystem::create_directory("TAF Relay Native"), "fresh profile");
    Directory d;
    d.boards.clear();
    for (size_t i = 0; i < Directory::capacity; ++i) {
        Board b;
        b.host = L"node" + std::to_wstring(i) + L".relay-test.example.invalid";
        b.user = L"demonstration";
        d.boards.push_back(b);
    }
    auto keep = d.boards[500];
    require(writeConfig(L"Labels", keep.infoKey(), L"1|Northern Lights|Test Group"), "label");
    require(writeConfig(L"Extra", L"Probe", L"preserved"), "extra");
    require(d.save(), "save 1024 entries");
    auto then = GetTickCount64();
    Directory loaded;
    auto elapsed = GetTickCount64() - then;
    require(loaded.boards.size() == Directory::capacity, "reopen large profile");
    require(loaded.boards.back().host == d.boards.back().host, "last record");
    auto matches = loaded.matching(L"LIGHTS");
    require(matches.size() == 1 && matches.front() == 500, "label and search");
    loaded.current = Board{};
    require(!loaded.remember() && loaded.boards.size() == Directory::capacity, "no eviction");
    loaded.current = loaded.boards.back();
    loaded.current.name = L"Last board";
    require(loaded.remember(), "existing board at capacity");
    Directory check;
    require(check.boards.size() == Directory::capacity && check.boards.front().name == L"Last board",
            "reopen at capacity");
    require(readConfig(L"Extra", L"Probe") == L"preserved", "keep unrelated settings");
    std::cout << "PASS " << check.boards.size() << " boards, full reload " << elapsed
              << " ms, mixed-case search, no silent eviction\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << "\n";
    return 1;
}
