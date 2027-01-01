// Portable model and native raster regression, plus a --layout mode for the
// bundled JSX test. Run with native as working directory on Linux.
#include "../src/art_browser.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;
using relay::art::Browser;
static void check(bool v, const char *msg) {
    if (!v)
        throw std::runtime_error(msg);
}
struct Fixture {
    fs::path dir;
    Fixture() {
        dir = fs::temp_directory_path() / ("relay-art-" + std::to_string(
                    std::chrono::steady_clock::now().time_since_epoch().count()));
        check(fs::create_directory(dir), "fixture directory");
    }
    ~Fixture() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
static std::string model(Browser &b, int w, int h) {
    auto quote=[](std::wstring_view value) {
        std::string out = "\"";
        for (auto c : value) {
            if (c == L'\\' || c == L'"')
                out.push_back('\\');
            out += (unsigned(c) >= 32 && unsigned(c) < 127 ? char(c) : ' ');
        }
        return out + "\"";
    };
    std::string data = "{\"page\":3,\"w\":" + std::to_string(w) + ",\"H\":" + std::to_string(h);
    int height{};
    b.model(data, w, h, height, quote);
    check(height > 0 && height == b.visible, "navigation viewport");
    return data + "}";
}

int main(int argc, char **argv) try {
    Browser b;
    check(b.load() && b.files.size() == 4 && b.info.title == "Signal", "starter collection");
    check(b.info.sauce && b.info.ice && b.info.type == 2, "starter credits");
    const bool layout = argc > 1 && std::string_view(argv[1]) == "--layout";
    for (int w : {34, 40, 53, 65, 67, 69, 70, 80, 116, 132, 160})
        for (int h : {10, 12, 13, 14, 16, 17, 20, 24, 25, 33, 34, 44, 60})
            for (auto details : {false, true}) {
                b.details = details;
                auto json = model(b, w, h);
                if (layout)
                    std::cout << json << "\n";
                if (details)
                    check(!b.preview, "credits must hide image");
                else if (b.preview) {
                    auto &p = *b.preview;
                    check(p.x >= 0 && p.y >= b.visible + (w >= 70 && h >= 17 ? -b.visible : 5) &&
                          p.x+p.cols <= w && p.y+p.rows <= h-4, "preview contained");
                }
            }
    if (layout)
        return 0;
    b.details = false;
    for (auto name : {"Signal", "Meridian", "Orchard", "Tidal"}) {
        auto data = model(b,116,34);
        check(data.find("\"artReady\":1") != data.npos && b.info.title == name &&
                  b.info.author == "Relay" && b.page.cols == 80 && b.page.rows == 25 &&
                  b.preview && b.preview->pixels.size() == 640 * 400 && b.swatches.size() >= 5,
              "VGA preview and metadata");
        relay::Frame target;
        target.cols = 116;
        target.rows = 34;
        b.attach(target);
        check(target.images.size() == 1 && target.images.front() == b.preview, "native preview layer");
        auto old = b.preview;
        model(b,116,34);
        check(b.preview == old, "preview cache");
        b.move(1);
    }
    b.query = L"ORCH";
    b.refresh();
    check(b.load() && b.hits.size() == 1 && b.info.title == "Orchard", "case-insensitive filter");
    b.query = L"zero hits";
    b.refresh();
    model(b, 80, 25);
    check(!b.valid() && !b.preview && b.info.title.empty(), "empty search clears preview");
    std::cout << "PASS TAF ANSI preview, responsive bounds, credits, color, filter and cache\n";
    Fixture t;
    fs::create_directory(t.dir / "sub");
    std::ofstream(t.dir / "sub" / "inside.ans") << "not scanned";
    std::ofstream(t.dir / "B.AnS", std::ios::binary) << "\x1b[1;31m\xdb\x1b]0;inert\a";
    std::ofstream(t.dir / "a.ASC", std::ios::binary) << "First";
    std::ofstream(t.dir / "explicit.txt") << "Choose explicitly";
    std::ofstream(t.dir / "blank.diz");
    std::ofstream(t.dir / "unused.exe") << "skip";
    std::ofstream(t.dir / "big.ans", std::ios::binary).seekp(relay::gallery::maxBytes).put('x');
    check(b.loadFolder(t.dir) && b.files.size()==2 && b.path().filename() == "a.ASC",
          "nonrecursive scan and filtering");
    b.sort();
    check(b.path().filename()=="a.ASC" && b.cursor==1, "preserve identity when reversing");
    b.move(-100);
    model(b,116,34);
    check(b.preview && b.page.cells[0].ch == U'█' && b.preview->pixels[0] == 0xffff5555 &&
          b.page.images.empty() && b.page.regions.empty(), "original VGA color and inert sequences");
    check(!b.openFile(t.dir / "unused.exe") && !b.openFile(t.dir / "big.ans") &&
          !b.openFile(t.dir / "blank.diz") && b.path().filename() == "B.AnS", "failed open is atomic");
    check(b.openFile(t.dir / "explicit.txt") && b.load() && b.files.size()==1, "explicit text");
    check(!b.loadFolder(t.dir / "missing") && b.valid(), "missing folder preserves selection");
    std::cout << "PASS local files, folder filtering, sorting, explicit text, resource limits and failed opens\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL art browser " << e.what() << "\n";
    return 1;
}
