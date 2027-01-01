// Loopback-only client for rbi-network.mjs. Frame receipts are sent by this
// harness, never by Relay itself. No display or sound device is required.
#include "network.hpp"
#include "terminal.hpp"
#include "rbi_engine.hpp"
#include <bit>
#include <csignal>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <zlib.h>

using namespace relay;
static_assert(std::endian::native == std::endian::little);

int main(int argc, char **argv) try {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    if (argc != 5) return 2;
    const std::string mode = argv[1];
    if (mode != "ssh" && mode != "telnet" && mode != "ws") return 2;
    Connection link{"127.0.0.1", "fixture", "xterm-kitty", std::stoi(argv[2]), mode == "ssh"};
    if (mode == "ws") link.wsPath = "/rbi";
    const int expected = std::stoi(argv[4]);
    std::ifstream file("rbi/engine.js", std::ios::binary);
    std::string code{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (code.empty()) throw std::runtime_error("Run from the Relay checkout containing rbi/engine.js");

    int received = 0, hz = 0, channels = 0;
    bool ready = false, done = false, verified = false;
    size_t samples = 0;
    uLong audio = 0;
    Frame view;
    std::shared_ptr<const Image> previous;
    Network *worker = nullptr;
    Terminal term({}, [&](std::string_view bytes) { worker->send(bytes); });
    term.setRbi(rbi::decoder(code, [&](const int16_t *p, size_t count, int rate, int sides) {
        if (!count) return;
        if (!p || count > 65536 || (samples && (hz != rate || channels != sides)))
            throw std::runtime_error("Invalid PCM callback");
        hz = rate;
        channels = sides;
        samples += count;
        audio = crc32(audio, reinterpret_cast<const Bytef *>(p), uInt(count * sizeof(*p)));
    }));
    Network net(link, {
        [&](std::string pin) { return verified = pin == argv[3]; },
        {},
        [&](std::string_view bytes) {
            if (!ready) throw std::runtime_error("Data before transport ready");
            // The fixture sends EOT only after checking the final receipt.
            if (received == expected && bytes == "\x04") {
                done = true;
                worker->stop();
                return;
            }
            term.feed(bytes);
            term.snapshot(view);
            if (view.images.empty() || view.images.front() == previous) return;
            previous = view.images.front();
            const auto &im = *previous;
            if (view.images.size() != 1 || im.x || im.y || im.cols != view.cols || im.rows != view.rows ||
                im.w <= 0 || im.h <= 0 || im.pixels.size() != size_t(im.w) * im.h)
                throw std::runtime_error("Expected one full-screen image");
            const auto video = crc32(0, reinterpret_cast<const Bytef *>(im.pixels.data()),
                                     uInt(im.pixels.size() * sizeof(uint32_t)));
            std::ostringstream receipt;
            receipt << "SEEN;" << ++received << ';' << im.w << ';' << im.h << ';' << video << ';'
                    << samples << ';' << hz << ';' << channels << ';' << audio << '!';
            worker->send(receipt.str());
            samples = audio = 0;
            hz = channels = 0;
        },
        [&] { ready = true; },
        {},
    });
    worker = &net;
    const auto status = net.run();
    if (!done || (link.ssh && !verified)) {
        std::cerr << mode << " received " << received << "/" << expected << " frames: " << status << '\n';
        return 1;
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
