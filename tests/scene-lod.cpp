// Run node tests/scene-profile.mjs first. A depth test can reject all
// four leading pixels in a span, leaving a later group partly visible.
#include "scene3_raster.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace relay;
int main() try {
    constexpr uint32_t expected[] = {
        692582644u,461710528u,862195754u,3739039387u,1269700442u,3684093165u,
        2716967300u,3487777543u,1625819549u,897178972u,1944937265u,4234947179u,
        623117918u,2378139551u,2283862247u,379112240u,2318295415u,41678385u
    };
    std::ifstream in("build/occluded.raw",std::ios::binary);
    mesh3::Scene scene;
    mesh3::Raster direct(0), deferred(3);
    int index = 0;
    auto check = [&](mesh3::Raster& canvas) {
        if (!canvas.draw(scene,std::chrono::steady_clock::now()+std::chrono::seconds(3)))
            throw std::runtime_error("draw deadline");
        Image image;
        canvas.show(image);
        const auto crc = crc32(0,reinterpret_cast<const Bytef*>(image.pixels.data()),
                               uInt(image.pixels.size()*4));
        if (crc != expected[index]) throw std::runtime_error("texture detail at frame "+
            std::to_string(index+1)+" got "+std::to_string(crc));
    };
    for (;index<int(std::size(expected));++index) {
        uint32_t size{};
        if (!in.read(reinterpret_cast<char*>(&size),4) || !size || size > (4u<<20))
            throw std::runtime_error("missing fixture");
        std::vector<uint8_t> bytes(size);
        if (!in.read(reinterpret_cast<char*>(bytes.data()),size)) throw std::runtime_error("truncated fixture");
        scene.next(bytes);
        check(direct);
        if (index%3==0 || index==17) check(deferred);
    }
    std::cout<<"PASS SCENE3 texture detail after occlusion, 18 frames and 7 sparse draws\n";
} catch (const std::exception& e) {std::cerr<<e.what()<<'\n';return 1;}
