#include "../src/recording.hpp"
#include <iostream>
#include <iterator>
#include <random>
using namespace relay;
namespace fs = std::filesystem;
namespace rec = relay::recording;
using namespace std::chrono_literals;
#define CHECK(expr)                                                                                            \
    do {                                                                                                       \
        if (!(expr))                                                                                           \
            throw std::runtime_error("Line " + std::to_string(__LINE__) + ": " + #expr);                       \
    } while (false)

struct Folder {
    fs::path path = fs::temp_directory_path() / ("relay-replay-" + std::to_string(std::random_device{}()));
    Folder() { CHECK(fs::create_directory(path)); }
    ~Folder() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};
static rec::Bytes readAll(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    CHECK(file.good());
    return {std::istreambuf_iterator<char>(file), {}};
}
static void write(const fs::path &path, const rec::Bytes &data) {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(data.data()), data.size());
    CHECK(file.good());
}
static Frame screen(int cols = 80, int rows = 25) {
    Frame f;
    f.cols = cols;
    f.rows = rows;
    f.cx = cols - 1;
    f.cy = rows - 1;
    f.cells.resize(cols * rows);
    f.cells[0] = {U'界', 0x123456, 0x696969, 16};
    f.cells[1].attr = 32;
    f.cells[2] = {U'g', 0xabcde0, 0x123, 7, 1, {0x301, 0x327}};
    f.cells[3].ch = U'🙂';
    f.regions.push_back({0, 0, 3, 4, 'X', true, false, true, "never transmit\r"});
    f.links = std::make_shared<const std::vector<std::string>>(
        std::initializer_list<std::string>{"https://example.invalid/secret-link-target"});
    return f;
}
static std::shared_ptr<Image> layer(int x, int y, int w, int h, uint32_t color) {
    auto image = std::make_shared<Image>();
    image->id = 9876;
    image->x = x;
    image->y = y;
    image->w = image->cols = w;
    image->h = image->rows = h;
    image->pixels.assign(w * h, color);
    return image;
}
static void roundTrip(const fs::path &dir) {
    auto path = dir / "Simple.rly";
    Recorder r;
    Frame f = screen();
    f.cells[10].ch = 27;
    f.cells[11] = {U'X', 0x404040, 0x404040, 0, 0, {0x301, 0}};
    CHECK(r.start(path, f, 3) && r.active());
    f.cells[3].ch = U'Z';
    std::this_thread::sleep_for(12ms);
    r.capture(f, 2);
    std::this_thread::sleep_for(5ms);
    r.capture(f, 2); // duplicate should preserve idle time only
    CHECK(r.stop() && !r.failed() && !r.active() && r.dropped() == 0);
    auto original = readAll(path);
    CHECK(!r.start(path, f) && r.failed() && !r.error().empty() && readAll(path) == original);
    Replay p;
    CHECK(p.open(path) && p.active());
    p.pause(true);
    CHECK(p.paused() && p.seek(0));
    Frame out = screen();
    CHECK(p.tick(out) && !p.tick(out) && p.face() == 3 && p.duration() >= 12);
    CHECK(out.cols == 80 && out.rows == 25 && out.cursor && out.cx == 79 && out.cy == 24);
    CHECK(out.cells[0] == f.cells[0] && out.cells[1] == f.cells[1]);
    CHECK(out.cells[2].mark[0] == 0x301 && out.cells[2].mark[1] == 0x327);
    CHECK(out.cells[3].ch == U'🙂' && out.cells[10].ch == U' ');
    CHECK(out.cells[11].ch == U' ' && !out.cells[11].mark[0] && out.cells[11].bg == 0x404040);
    CHECK(!out.links && out.regions.empty() && !out.cells[2].link && (out.cells[2].attr & 2));
    auto initial = out.revisions[0];
    CHECK(p.seek(UINT64_MAX) && p.tick(out) && out.cells[3].ch == U'Z' && out.revisions[0] != initial);
    CHECK(p.face() == 2 && p.paused() && p.position() == p.duration());
    CHECK(p.seek(0) && p.tick(out) && out.cells[3].ch == U'🙂');
    p.speed(2);
    CHECK(p.speed() == 2);
    p.speed(std::numeric_limits<double>::quiet_NaN());
    CHECK(p.speed() == 2);
    p.speed(100);
    CHECK(p.speed() == 8);
    p.speed(0);
    CHECK(p.speed() == 0.125);
    p.seek(p.duration() - 1);
    p.speed(8);
    p.pause(false);
    std::this_thread::sleep_for(4ms);
    CHECK(p.tick(out) && p.paused() && p.position() == p.duration());
    p.close();
    CHECK(!p.active() && !p.seek(0) && !p.tick(out) && p.error().empty());
    CHECK(r.start(dir / "retry.rly", f));
    auto bad = f;
    bad.cols = 50000;
    r.capture(bad);
    CHECK(!r.active() && r.failed() && !r.stop());
    CHECK(p.open(dir / "retry.rly") && p.tick(out) && out.cells[3].ch == U'Z');
    CHECK(!r.start(dir / "invalid.rly", bad) && !fs::exists(dir / "invalid.rly"));
    std::cout
        << "PASS exclusive create, snapshots, inert metadata, timing, replay controls and error finalization\n";
}
static void images() {
    auto f = screen(8, 4);
    f.cells[0].ch = U'S';
    f.cells[1].ch = U'E';
    f.cells[2].ch = U'C';
    auto a = layer(0, 0, 5, 2, 0xff111111), b = layer(1, 0, 2, 2, 0xff222222);
    auto off = layer(10, 10, 1, 1, 0xff333333), edge = layer(7, 3, 3, 1, 0xff444444);
    f.images = {a, b, off, edge};
    int face = 0;
    auto serialized = rec::encode(rec::Snapshot(0, 5, f));
    auto out = rec::decode(serialized, face);
    CHECK(face == 5 && out.images.size() == 3);
    for (int i = 0; i < 5; ++i)
        CHECK(out.cells[i].ch == U' ');
    CHECK(!out.images[0]->indexed && out.images[0]->id == 0);
    CHECK(out.images[0]->pixels[0] == 0xff111111 && out.images[0]->pixels[1] == 0xff000000);
    CHECK(out.images[1]->pixels[0] == 0xff222222);
    CHECK(out.images[2]->pixels[0] == 0xff444444 && out.images[2]->pixels[1] == 0xff000000);
    f.images.push_back(layer(0, 0, 8, 4, 0xff555555));
    out = rec::decode(rec::encode(rec::Snapshot(0, 0, f)), face);
    CHECK(out.images.size() == 1 && out.images.front()->pixels[0] == 0xff555555);
    CHECK(std::all_of(out.cells.begin(), out.cells.end(), [](auto &c) { return c == Cell{}; }));
    std::cout << "PASS overlapping, clipped and hidden pixels, omitted covered text and opaque colors\n";
}
static void delta(const fs::path &dir) {
    const auto path = dir / "frames.rly";
    auto f = screen();
    auto a = layer(0, 0, 320, 200, 0);
    a->cols = 80;
    a->rows = 25;
    std::mt19937 rng(42);
    for (auto &pixel : a->pixels)
        pixel = 0xff000000 | (rng() & 0xffffff);
    {
        rec::Output out;
        CHECK(out.create(path));
        rec::Encoder writer(out);
        for (int n = 0; n < 128; ++n) {
            auto b = std::make_shared<Image>(*a);
            b->pixels[n] = 0xff550000 + n;
            f.images = {b};
            CHECK(writer.add(rec::Snapshot(n * 25, 1, f)));
        }
        CHECK(writer.add(rec::Snapshot(4000, 4, screen(132, 43))));
        writer.finish(5000);
    }
    CHECK(fs::file_size(path) < 1500000);
    Replay p;
    Frame decoded;
    CHECK(p.open(path));
    p.pause(true);
    for (int n : {126, 0, 64, 65, 58, 3, 116, 5, 127, 91, 29}) {
        CHECK(p.seek(n * 25 + 12) && p.tick(decoded));
        CHECK(decoded.images.size() == 1 && decoded.images[0]->pixels[n] == 0xff550000 + unsigned(n));
        CHECK(p.face() == 1 && decoded.cols == 80);
    }
    CHECK(p.seek(4100) && p.tick(decoded) && decoded.cols == 132 && decoded.images.empty() && p.face() == 4);
    CHECK(p.seek(900) && p.tick(decoded) && decoded.cols == 80 && decoded.images.size() == 1);
    std::cout << "PASS bounded seeks and compressed graphics deltas, 128 game frames in " << fs::file_size(path)
              << " bytes\n";
}
static void invalid(const fs::path &dir) {
    const auto path = dir / "bad.rly";
    auto valid = readAll(dir / "Simple.rly");
    Replay replay;
    auto reject = [&](rec::Bytes data) {
        replay.close();
        write(path, data);
        CHECK(!replay.open(path) && !replay.active() && !replay.error().empty());
    };
    reject({});
    reject({valid.begin(), valid.begin() + 15});
    auto data = valid;
    data[0] ^= 1;
    reject(data);
    data = valid;
    data.back() ^= 1;
    reject(data);
    data = valid;
    data[9] ^= 2;
    reject(data);
    data = valid;
    data.pop_back();
    reject(data);
    data = valid;
    data.push_back(0);
    reject(data);
    data = valid;
    data[data.size() - 12] = 255;
    reject(data);
    // Forged index CRC, raw length and delta flags must not bypass structural limits.
    const auto base = valid.size() - rec::footerBytes - rec::entryBytes * 2;
    auto adjust = [&](size_t pos, uint32_t value) {
        data = valid;
        for (int i = 0; i < 4; ++i)
            data[base + pos + i] = uint8_t(value >> (8 * i));
        auto crc = rec::sum({data.begin() + base, data.end() - 8});
        for (int i = 0; i < 4; ++i)
            data[data.size() - 8 + i] = uint8_t(crc >> (8 * i));
        reject(data);
    };
    adjust(8, UINT32_MAX);
    adjust(12, 0);
    adjust(20, 8);
    adjust(24, UINT32_MAX);
    // Even a structurally valid capture can contain a malformed display
    // description. Exercise the semantic checks separately from CRCs.
    auto rejectRaw = [](rec::Bytes raw) {
        int face = 0;
        try {
            (void)rec::decode(raw, face);
        } catch (const std::runtime_error &) {
            return;
        }
        CHECK(false);
    };
    auto good = rec::encode(rec::Snapshot(0, 1, screen()));
    auto bad = good;
    bad[0] = bad[1] = 0;
    rejectRaw(bad);
    bad = good;
    bad[8] = 2;
    rejectRaw(bad); // cursor flag
    bad = good;
    bad[9] = 6;
    rejectRaw(bad); // unknown font
    bad = good;
    bad[10] = 255;
    rejectRaw(bad);
    bad = good;
    bad[13] = 0xd8;
    rejectRaw(bad); // surrogate
    bad = good;
    bad.pop_back();
    rejectRaw(bad);
    bad = good;
    bad.push_back(0);
    rejectRaw(bad);
    auto graphics = screen();
    graphics.images = {layer(0, 0, 80, 25, 0xff123456)};
    bad = rec::encode(rec::Snapshot(0, 0, graphics));
    bad[20] = bad[21] = 255;
    rejectRaw(bad);
    // A later corrupt packet fails on demand, without replacing the caller's good frame.
    rec::Reader reader{valid, base + rec::entryBytes};
    auto second = reader.number();
    data = valid;
    data[second] ^= 128;
    write(path, data);
    CHECK(replay.open(path));
    replay.pause(true);
    Frame preserved;
    CHECK(replay.seek(0) && replay.tick(preserved));
    CHECK(replay.seek(replay.duration()) && !replay.tick(preserved) && !replay.active());
    CHECK(preserved.cells[3].ch == U'🙂' && !replay.error().empty());
    std::cout << "PASS malformed headers, lengths, forged index, trailing data and late corruption\n";
}
static void pressure(const fs::path &dir) {
    Recorder r;
    auto f = screen();
    auto im = layer(0, 0, 640, 350, 0xff00aa00);
    im->cols = 80;
    im->rows = 25;
    f.images = {im};
    CHECK(r.start(dir / "busy.rly", f));
    for (int n = 0; n < 1500; ++n) {
        f.cursor = !f.cursor;
        r.capture(f);
    }
    auto last = screen(40, 25);
    r.capture(last, 3);
    CHECK(r.stop());
    Replay p;
    Frame out;
    CHECK(p.open(dir / "busy.rly") && p.seek(p.duration()) && p.tick(out));
    CHECK(out.cols == 40 && out.images.empty() && p.face() == 3);
    std::cout << "PASS bounded worker queue and final state (" << r.dropped() << " samples coalesced)\n";
}
int main() try {
    Folder d;
    roundTrip(d.path);
    images();
    delta(d.path);
    invalid(d.path);
    pressure(d.path);
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << "\n";
    return 1;
}
