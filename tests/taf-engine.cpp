#include "../src/taf_ui.hpp"
#include <fstream>
#include <iostream>
using namespace relay;
int main() try {
    std::ifstream f("ui/relay.js", std::ios::binary);
    desk::Engine js(std::string(std::istreambuf_iterator<char>(f), {}));
    Frame frame;
    std::vector<desk::Region> zones;
    const auto model =
        R"({"page":0,"w":115,"H":32,"top":7,"sort":0,"filter":0,"items":[["Nightline","TAF","SSH",1]],"total":1,"title":"Nightline","address":"nightlinebbs.com","about":"TAF applications and multiplayer games.","profile":"TAF Auto","index":0})";
    js.draw(model, frame, zones, 1);
    if (frame.images.size() != 1 || zones.size() < 12)
        return 1;
    for (int col:{34,80,115,160,512}) {
        auto [split,opacity] = js.transition(col,2,0.5);
        if (split!=(col+1)/2 || opacity!=255 || js.transition(col,1,0.5).second!=0 ||
            js.transition(col,1,1).second!=255)throw std::runtime_error("TAF motion curve");
    }
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 40; ++i)
        js.draw(model, frame, zones, i + 2);
    std::cout << "PASS TAF in QuickJS, " << zones.size() << " hit areas. Mean warm frame "
              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() /
                     40
              << " ms\n";
} catch (const std::exception &err) {
    std::cerr << err.what() << "\n";
    return 1;
}
