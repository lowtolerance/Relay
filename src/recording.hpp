#pragma once
// RLYREC v1 is an inert display capture. Deliberately independent of the
// terminal parser, network, credentials, link targets, transfers and audio.
#include "model.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <utility>
#include <zlib.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace relay {
namespace recording {
using Bytes = std::vector<uint8_t>;
using Clock = std::chrono::steady_clock;
using Path = std::filesystem::path;
constexpr uint8_t magic[] = {'R', 'L', 'Y', 'R', 'E', 'C', 1, '\n'};
constexpr uint32_t maxFile = 512u << 20, maxTime = 24 * 60 * 60 * 1000, maxCount = 500000;
constexpr uint32_t maxRaw = 6u << 20, maxGroup = 12u << 20, maxFrames = 90;
constexpr size_t maxPixels = 1048576, maxImages = 16, entryBytes = 20, footerBytes = 16;
constexpr uint32_t trailer = 0x31444e45; // END1
constexpr const char *invalid = "Invalid or damaged Relay recording.";
inline void check(bool test, const char *message = invalid) {
    if (!test)
        throw std::runtime_error(message);
}
inline uint32_t sum(const Bytes &data) {
    return uint32_t(crc32(0, data.data(), static_cast<uInt>(data.size())));
}
inline void put16(Bytes &out, uint32_t n) {
    out.push_back(uint8_t(n));
    out.push_back(uint8_t(n >> 8));
}
inline void put32(Bytes &out, uint32_t n) {
    put16(out, n);
    put16(out, n >> 16);
}
inline void putColor(Bytes &out, uint32_t n) {
    put16(out, n);
    out.push_back(uint8_t(n >> 16));
}
struct Reader {
    const Bytes &data;
    size_t offset = 0;
    size_t left() const { return data.size() - offset; }
    uint8_t byte() {
        check(left() != 0);
        return data[offset++];
    }
    uint32_t word() {
        check(left() >= 2);
        const auto p = data.data() + offset;
        offset += 2;
        return p[0] | (uint32_t(p[1]) << 8);
    }
    uint32_t number() {
        uint32_t n = word();
        return n | (word() << 16);
    }
    uint32_t color() {
        uint32_t n = word();
        return n | (uint32_t(byte()) << 16);
    }
};
inline bool scalar(uint32_t c) {
    return c <= 0x10ffff && !(c >= 0xd800 && c <= 0xdfff) && c >= 32 && !(c >= 127 && c < 160);
}
inline bool grid(int cols, int rows) {
    return cols > 0 && rows > 0 && cols <= 512 && rows <= 220;
}
inline bool geometry(const Image &im) {
    return im.x >= 0 && im.y >= 0 && im.x < 16384 && im.y < 16384 && im.cols > 0 && im.cols <= 16384 &&
           im.rows > 0 && im.rows <= 16384 && im.w > 0 && im.h > 0 && im.w <= 8192 && im.h <= 8192;
}
inline size_t weight(const Frame &f, int face) {
    constexpr auto msg = "Display exceeds Relay recording limits.";
    check(grid(f.cols, f.rows) && face >= 0 && face <= 5 && f.cells.size() == size_t(f.cols * f.rows) &&
              f.images.size() <= maxImages,
          msg);
    size_t pixels = 0;
    for (auto &p : f.images) {
        check(p && geometry(*p) && p->pixels.size() == size_t(p->w) * p->h, msg);
        pixels += p->pixels.size();
        check(pixels <= maxPixels, msg);
    }
    return sizeof(Cell) * f.cells.size() + 4 * pixels;
}
struct Snapshot {
    uint32_t ms;
    int face;
    size_t cost;
    Frame frame;
    Snapshot(uint32_t time, int font, const Frame &src) : ms(time), face(font), cost(weight(src, font)) {
        frame.cols = src.cols;
        frame.rows = src.rows;
        frame.cx = src.cx;
        frame.cy = src.cy;
        frame.cursor = src.cursor;
        frame.cells = src.cells;
        frame.images = src.images; // immutable, no pixel copy in the message loop
    }
};

inline Bytes encode(const Snapshot &sample) {
    const Frame &f = sample.frame;
    Bytes out;
    out.reserve(std::min<size_t>(sample.cost, maxRaw - 256) + 256);
    put16(out, f.cols);
    put16(out, f.rows);
    const bool cursor = f.cursor && f.cx >= 0 && f.cy >= 0 && f.cx < f.cols && f.cy < f.rows;
    put16(out, cursor ? f.cx : 0);
    put16(out, cursor ? f.cy : 0);
    out.push_back(cursor);
    out.push_back(uint8_t(sample.face));
    // Opaque layers hide all underlying text, including stale prompts.
    // Track the topmost image at each cell, with zero denoting text.
    Bytes top(f.cells.size());
    for (size_t i = 0; i < f.images.size(); ++i) {
        const auto &im = *f.images[i];
        if (im.x >= f.cols || im.y >= f.rows)
            continue;
        const int right = std::min(f.cols, im.x + im.cols);
        for (int y = im.y; y < std::min(f.rows, im.y + im.rows); ++y)
            std::fill(top.begin() + y * f.cols + im.x, top.begin() + y * f.cols + right, uint8_t(i + 1));
    }
    std::array<bool, maxImages + 1> visible{};
    for (auto layer : top)
        visible[layer] = true;
    out.push_back(uint8_t(std::count(visible.begin() + 1, visible.end(), true)));
    out.push_back(visible[0]); // full-screen graphics omit the text grid
    if (visible[0])
        for (size_t i = 0; i < f.cells.size(); ++i) {
            Cell c = top[i] ? Cell{} : f.cells[i];
            // SGR conceal is represented by equal ink and paper. Continuation
            // cells borrow the preceding glyph and have no text of their own.
            if ((c.attr & 32) || (c.fg & 0xffffff) == (c.bg & 0xffffff)) {
                c.ch = U' ';
                c.mark[0] = c.mark[1] = 0;
            }
            if (!c.mark[0])
                c.mark[1] = 0;
            put32(out, scalar(c.ch) ? uint32_t(c.ch) : uint32_t(U' '));
            putColor(out, c.fg);
            putColor(out, c.bg);
            put16(out, (c.attr & 511) | (c.link ? 2 : 0)); // preserve appearance only
            for (auto mark : c.mark)
                put32(out, scalar(mark) ? uint32_t(mark) : 0);
        }
    for (size_t i = 0; i < f.images.size(); ++i)
        if (visible[i + 1]) {
            const auto &im = *f.images[i];
            for (int v : {im.x, im.y, im.cols, im.rows, im.w, im.h})
                put16(out, v);
            // Store only RGB. A packet's indexed state, palette history,
            // unused alpha channel and server-assigned ID are never serialized.
            if (i + 1 == f.images.size() && im.x + im.cols <= f.cols && im.y + im.rows <= f.rows) {
                for (uint32_t value : im.pixels)
                    putColor(out, value);
            } else {
                // Remove off-page and fully obscured samples without changing
                // source geometry. A low-resolution pixel can span many cells.
                const int right = std::min(im.cols, f.cols - im.x), bottom = std::min(im.rows, f.rows - im.y);
                Bytes shown(im.pixels.size());
                for (int y = 0; y < bottom; ++y)
                    for (int x = 0; x < right; ++x) {
                        if (top[(y + im.y) * f.cols + x + im.x] != i + 1)
                            continue;
                        const int x0 = x * im.w / im.cols, x1 = ((x + 1) * im.w + im.cols - 1) / im.cols;
                        const int y0 = y * im.h / im.rows, y1 = ((y + 1) * im.h + im.rows - 1) / im.rows;
                        for (int j = y0; j < y1; ++j)
                            std::fill(shown.begin() + j * im.w + x0, shown.begin() + j * im.w + x1, 1);
                    }
                for (size_t j = 0; j < im.pixels.size(); ++j)
                    putColor(out, shown[j] ? im.pixels[j] : 0);
            }
        }
    check(out.size() <= maxRaw);
    return out;
}
inline Frame decode(const Bytes &bytes, int &face) {
    Reader in{bytes};
    Frame f;
    f.cols = int(in.word());
    f.rows = int(in.word());
    f.cx = int(in.word());
    f.cy = int(in.word());
    auto cursor = in.byte(), font = in.byte(), images = in.byte(), text = in.byte();
    check(grid(f.cols, f.rows) && f.cx < f.cols && f.cy < f.rows && cursor <= 1 && font <= 5 &&
          images <= maxImages && text <= 1 && (text || images));
    f.cursor = cursor;
    f.cells.resize(size_t(f.cols) * f.rows);
    if (text) {
        check(in.left() >= f.cells.size() * 20);
        for (auto &c : f.cells) {
            c.ch = in.number();
            c.fg = in.color();
            c.bg = in.color();
            c.attr = uint16_t(in.word());
            check(scalar(c.ch) && c.attr <= 511);
            for (auto &mark : c.mark) {
                mark = in.number();
                check(!mark || scalar(mark));
            }
        }
    }
    size_t total = 0;
    for (int i = 0; i < images; ++i) {
        auto im = std::make_shared<Image>();
        im->x = int(in.word());
        im->y = int(in.word());
        im->cols = int(in.word());
        im->rows = int(in.word());
        im->w = int(in.word());
        im->h = int(in.word());
        check(geometry(*im) && im->x < f.cols && im->y < f.rows);
        size_t count = size_t(im->w) * im->h;
        total += count;
        check(total <= maxPixels && in.left() >= count * 3);
        im->pixels.resize(count);
        for (auto &pixel : im->pixels)
            pixel = 0xff000000 | in.color();
        f.images.push_back(std::move(im));
    }
    check(in.left() == 0);
    static std::atomic<uint64_t> serial{uint64_t(1) << 61};
    f.revisions.assign(f.rows, ++serial);
    face = font;
    return f;
}

// Each entry bounds a single zlib stream. The footer points backwards to
// the index, so opening a large capture does not scan every compressed frame.
struct Entry {
    uint32_t offset, ms, raw, key, crc;
};
struct Output {
#ifdef _WIN32
    HANDLE file = INVALID_HANDLE_VALUE;
    bool create(const Path &path) {
        file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        return file != INVALID_HANDLE_VALUE;
    }
    bool close() {
        if (file == INVALID_HANDLE_VALUE)
            return true;
        return CloseHandle(std::exchange(file, INVALID_HANDLE_VALUE)) != 0;
    }
    void write(const uint8_t *data, size_t size) {
        DWORD n = 0;
        check(WriteFile(file, data, DWORD(size), &n, nullptr) && n == size, "Recording write failed.");
    }
#else
    FILE *file = nullptr;
    bool create(const Path &path) {
        int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0)
            return false;
        file = ::fdopen(fd, "wb");
        if (!file)
            ::close(fd);
        return file != nullptr;
    }
    bool close() { return !file || std::fclose(std::exchange(file, nullptr)) == 0; }
    void write(const uint8_t *data, size_t size) {
        check(std::fwrite(data, 1, size, file) == size, "Recording write failed.");
    }
#endif
    ~Output() { close(); }
};
struct Encoder {
    Output &stream;
    Bytes previous, compressed, index;
    uint32_t offset = sizeof(magic), group = 0, frames = 0, lastKey = 0, last = 0;
    explicit Encoder(Output &writer) : stream(writer) { stream.write(magic, sizeof(magic)); }
    bool add(const Snapshot &frame) {
        Bytes data = encode(frame);
        if (data == previous)
            return true;
        const auto size = uint32_t(data.size());
        const bool key = data.size() != previous.size() || frames >= maxFrames || group + size > maxGroup ||
                         frame.ms - lastKey >= 3000;
        if (!key)
            for (size_t i = 0; i < data.size(); ++i)
                previous[i] ^= data[i];
        uLongf n = compressBound(size);
        compressed.resize(n);
        check(compress2(compressed.data(), &n, (key ? data : previous).data(), size, Z_BEST_SPEED) == Z_OK,
              "Recording compression failed.");
        if (index.size() / entryBytes >= maxCount ||
            size_t(offset) + n + index.size() + entryBytes + footerBytes > maxFile)
            return false;
        stream.write(compressed.data(), n);
        put32(index, offset);
        put32(index, frame.ms);
        put32(index, size);
        put32(index, key);
        put32(index, sum(data));
        offset += uint32_t(n);
        last = frame.ms;
        if (key) {
            group = 0;
            frames = 0;
            lastKey = frame.ms;
        }
        group += size;
        ++frames;
        previous = std::move(data);
        return true;
    }
    void finish(uint32_t duration) {
        const auto count = uint32_t(index.size() / entryBytes);
        check(count != 0, "Recording has no frames.");
        put32(index, std::max(last, duration));
        put32(index, count);
        put32(index, sum(index));
        put32(index, trailer);
        stream.write(index.data(), index.size());
        check(stream.close(), "Unable to finish recording.");
    }
};
} // namespace recording

class Recorder {
    using Clock = recording::Clock;
    static constexpr size_t maxQueueBytes = 16u << 20;
    static constexpr size_t maxQueue = 6;
    recording::Output writer;
    std::thread worker;
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::deque<recording::Snapshot> queue;
    size_t pendingBytes = 0;
    std::atomic<bool> accepting{false};
    std::atomic<uint64_t> skipped{0};
    Clock::time_point origin;
    uint32_t end = 0;
    std::string message;
    uint32_t elapsed() const {
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - origin).count();
        return uint32_t(std::min<int64_t>(ms, recording::maxTime));
    }
    // mutex must be held. Only the worker touches the file after start().
    void finish(const char *reason = nullptr) {
        if (accepting) {
            end = elapsed();
            accepting = false;
        }
        if (reason)
            message = reason;
        wake.notify_one();
    }
    void run() {
        try {
            recording::Encoder encoder(writer);
            for (;;) {
                std::unique_lock lock(mutex);
                if (!wake.wait_until(lock, origin + std::chrono::milliseconds(recording::maxTime),
                                     [&] { return !queue.empty() || !accepting; }))
                    finish("Recording stopped at the 24-hour limit.");
                if (queue.empty())
                    break;
                auto item = std::move(queue.front());
                queue.pop_front();
                pendingBytes -= item.cost;
                lock.unlock();
                if (!encoder.add(item)) {
                    std::lock_guard guard(mutex);
                    finish("Recording reached its storage limit. Earlier frames were saved.");
                    queue.clear();
                    pendingBytes = 0;
                    break;
                }
            }
            // The producer set end before disabling further submissions.
            encoder.finish(end);
        } catch (const std::exception &e) {
            writer.close();
            std::lock_guard guard(mutex);
            finish(e.what());
            queue.clear();
            pendingBytes = 0;
        }
    }

  public:
    Recorder() = default;
    Recorder(const Recorder &) = delete;
    Recorder &operator=(const Recorder &) = delete;
    ~Recorder() { stop(); }
    bool active() const { return accepting.load(); }
    bool failed() const {
        std::lock_guard lock(mutex);
        return !message.empty();
    }
    std::string error() const {
        std::lock_guard lock(mutex);
        return message;
    }
    uint64_t dropped() const { return skipped.load(); }
    // Public lifecycle and capture calls have a single owner (the UI).
    bool start(const std::filesystem::path &path, const Frame &initial, int face = 0) {
        if (active())
            return false;
        stop();
        message.clear();
        skipped = 0;
        end = 0;
        pendingBytes = 0;
        queue.clear();
        try {
            queue.emplace_back(0, face, initial);
            pendingBytes = queue.front().cost;
            recording::check(writer.create(path), "Cannot create recording. Choose a new writable filename.");
            origin = Clock::now();
            accepting = true;
            worker = std::thread(&Recorder::run, this);
            return true;
        } catch (const std::exception &e) {
            accepting = false;
            writer.close();
            message = e.what();
            queue.clear();
            pendingBytes = 0;
            return false;
        }
    }
    void capture(const Frame &next, int face = 0) {
        if (!active())
            return;
        try {
            recording::Snapshot frame(elapsed(), face, next);
            std::lock_guard lock(mutex);
            if (!accepting)
                return;
            if (frame.ms >= recording::maxTime) {
                finish("Recording stopped at the 24-hour limit.");
                return;
            }
            // Preserve the first sample even if the writer has not started.
            // Coalesce pending updates, never block on compression or I/O.
            while (queue.size() >= maxQueue || pendingBytes + frame.cost > maxQueueBytes) {
                if (queue.size() <= 1) {
                    ++skipped;
                    return;
                }
                pendingBytes -= queue.back().cost;
                queue.pop_back();
                ++skipped;
            }
            queue.push_back(std::move(frame));
            pendingBytes += queue.back().cost;
            wake.notify_one();
        } catch (const std::exception &e) {
            std::lock_guard lock(mutex);
            finish(e.what());
        }
    }
    bool stop() {
        if (worker.joinable()) {
            {
                std::lock_guard lock(mutex);
                finish();
            }
            worker.join();
        }
        return !failed();
    }
};

class Replay {
    using Clock = recording::Clock;
    using Bytes = recording::Bytes;
    static constexpr size_t none = std::numeric_limits<size_t>::max();
    std::ifstream file;
    std::vector<recording::Entry> index;
    Bytes current, compressed, delta;
    uint32_t limit = 0, length = 0;
    size_t loaded = none, shown = none;
    int font = 0;
    bool frozen = false;
    Clock::time_point base{};
    double origin = 0, rate = 1;
    std::string message;
    void read(uint32_t at, size_t length, Bytes &out) {
        out.resize(length);
        file.seekg(std::streamoff(at));
        file.read(reinterpret_cast<char *>(out.data()), std::streamsize(length));
        recording::check(bool(file), "Unable to read the complete recording.");
    }
    void readIndex(uint32_t bytes) {
        using namespace recording;
        recording::check(bytes >= sizeof(magic) + entryBytes + footerBytes + 1 && bytes <= maxFile);
        Bytes buf;
        read(0, sizeof(magic), buf);
        recording::check(std::equal(buf.begin(), buf.end(), magic), "Not a supported Relay recording.");
        read(uint32_t(bytes - footerBytes), footerBytes, buf);
        Reader footer{buf};
        length = footer.number();
        auto count = footer.number(), checksum = footer.number();
        recording::check(footer.number() == trailer && length <= maxTime && count > 0 && count <= maxCount &&
                         bytes > sizeof(magic) + footerBytes + count * entryBytes);
        limit = uint32_t(bytes - footerBytes - count * entryBytes);
        read(limit, count * entryBytes + 8, buf);
        recording::check(sum(buf) == checksum);
        Reader reader{buf};
        index.reserve(count);
        uint32_t total = 0, groupFrames = 0;
        for (uint32_t i = 0; i < count; ++i) {
            Entry e{reader.number(), reader.number(), reader.number(), reader.number(), reader.number()};
            recording::check(e.offset < limit && e.ms <= length && e.raw >= 12 && e.raw <= maxRaw &&
                             e.key <= 1);
            if (i == 0)
                recording::check(e.key && e.ms == 0 && e.offset == sizeof(magic));
            else {
                auto &prev = index.back();
                recording::check(e.offset > prev.offset && e.ms >= prev.ms && (e.key || prev.raw == e.raw));
                recording::check(e.offset - prev.offset <= compressBound(prev.raw));
            }
            if (e.key) {
                total = 0;
                groupFrames = 0;
            }
            total += e.raw;
            recording::check(total <= maxGroup && ++groupFrames <= maxFrames);
            index.push_back(e);
        }
        recording::check(limit - index.back().offset <= compressBound(index.back().raw));
    }
    void load(size_t target) {
        using namespace recording;
        if (loaded == target)
            return;
        size_t start = target;
        while (!index[start].key)
            --start;
        if (loaded >= start && loaded < target)
            start = loaded + 1;
        for (size_t i = start; i <= target; ++i) {
            const auto &e = index[i];
            uint32_t next = i + 1 < index.size() ? index[i + 1].offset : limit;
            read(e.offset, next - e.offset, compressed);
            uLong input = static_cast<uLong>(compressed.size());
            uLongf output = e.raw;
            delta.resize(e.raw);
            recording::check(uncompress2(delta.data(), &output, compressed.data(), &input) == Z_OK &&
                             input == compressed.size() && output == e.raw);
            if (!e.key) {
                recording::check(current.size() == delta.size());
                for (size_t j = 0; j < delta.size(); ++j)
                    delta[j] ^= current[j];
            }
            recording::check(sum(delta) == e.crc);
            current.swap(delta);
            loaded = i;
        }
    }
    double now() const {
        if (frozen)
            return origin;
        double elapsed = std::chrono::duration<double, std::milli>(Clock::now() - base).count();
        return std::min(double(length), origin + elapsed * rate);
    }
    void anchor(double ms) {
        origin = ms;
        base = Clock::now();
    }
    bool fail(const std::exception &e) {
        close();
        message = e.what();
        return false;
    }

  public:
    bool open(const std::filesystem::path &path) {
        close();
        try {
            recording::check(std::filesystem::is_regular_file(path), "Select a regular recording file.");
            file.open(path, std::ios::binary | std::ios::ate);
            recording::check(bool(file), "Cannot open recording.");
            auto size = std::streamoff(file.tellg());
            recording::check(size > 0 && size <= recording::maxFile);
            readIndex(uint32_t(size));
            load(0);
            (void)recording::decode(current, font); // validate first output before changing UI
            anchor(0);
            return true;
        } catch (const std::exception &e) {
            return fail(e);
        }
    }
    void close() {
        if (file.is_open())
            file.close();
        file.clear();
        decltype(index){}.swap(index);
        Bytes{}.swap(current);
        Bytes{}.swap(delta);
        Bytes{}.swap(compressed);
        limit = length = 0;
        loaded = shown = none;
        font = 0;
        frozen = false;
        origin = 0;
        rate = 1;
        message.clear();
    }
    bool active() const { return file.is_open(); }
    const std::string &error() const { return message; }
    int face() const { return font; }
    uint64_t duration() const { return length; }
    uint64_t position() const { return active() ? uint64_t(now()) : 0; }
    bool paused() const { return frozen; }
    void pause(bool state) {
        if (active() && state != frozen) {
            anchor(now());
            frozen = state;
        }
    }
    double speed() const { return rate; }
    void speed(double value) {
        if (!active() || !std::isfinite(value))
            return;
        anchor(now());
        rate = std::clamp(value, 0.125, 8.0);
    }
    bool seek(uint64_t ms) {
        if (!active())
            return false;
        anchor(double(std::min<uint64_t>(ms, length)));
        shown = none;
        return true;
    }
    // Never feed capture bytes into a Terminal. On error the last good UI
    // frame is untouched, active() becomes false and error() explains why.
    bool tick(Frame &out) {
        if (!active())
            return false;
        try {
            uint64_t ms = position();
            if (ms >= length && !frozen) {
                anchor(length);
                frozen = true;
            }
            auto it = std::upper_bound(index.begin(), index.end(), ms,
                                       [](uint64_t value, const recording::Entry &e) { return value < e.ms; });
            const size_t target = size_t(it - index.begin() - 1);
            if (target == shown)
                return false;
            load(target);
            out = recording::decode(current, font);
            shown = target;
            return true;
        } catch (const std::exception &e) {
            return fail(e);
        }
    }
};
} // namespace relay
