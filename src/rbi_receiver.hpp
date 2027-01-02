#pragma once
#include "rbi.hpp"
#include <charconv>
#include <chrono>
#include <stdexcept>
#include <algorithm>
#include <zlib.h>

namespace relay::rbi {
// One receiver per connection. A frame is committed only after assembly,
// integrity checks and the entire instruction list have succeeded.
class Receiver {
    static constexpr size_t maximum = 4u << 20;
    uint32_t session{}, sequence{}, pending{}, number{}, part{};
    char kind{};
    using Clock = std::chrono::steady_clock;
    Clock::time_point firstDeferred{};
    std::shared_ptr<Image> latest;
    std::vector<uint8_t> bytes;
    static uint32_t word(const uint8_t* p) {
        return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
    }
    static bool field(std::string_view& line, uint32_t& value, bool last = false) {
        const auto len = last ? line.size() : line.find(';');
        if (!len || len > 10 || (line.front() == '0' && len > 1)) return false;
        auto p = line.data();
        auto n = std::from_chars(p, p+len, value);
        if (n.ec != std::errc{} || n.ptr != p+len) return false;
        line.remove_prefix(len + !last);
        return true;
    }
    static void reply(const Sender& send, char op, uint32_t sid, uint32_t seq) {
        if (send && sid) send("\033_RBI1;" + std::string(1,op) + ";" + std::to_string(sid) +
                              ";" + std::to_string(seq) + "\033\\");
    }
    void discard() {
        pending = number = part = 0;
        bytes.clear();
    }
public:
    std::unique_ptr<Decoder> decoder;
    std::function<void(const RbiFrame&)> observe;
    bool defer = false;
    // Drain consecutive network reads first. Bound starvation on a busy
    // transport, even when the sender never pauses between complete frames.
    bool present(const Sender& send, std::vector<std::shared_ptr<const Image>>& images, bool busy) {
        if (!latest || (busy && Clock::now()-firstDeferred < std::chrono::milliseconds(4))) return false;
        try {
            decoder->present(*latest);
            images.assign(1,latest);
            latest.reset();
            return true;
        } catch (...) {
            fault(send);
            return false;
        }
    }
    void reset() {
        latest.reset();
        if (decoder && (session || pending)) decoder->reset();
        session = sequence = 0;
        discard();
    }
    bool active() const { return session || pending; }
    void fault(const Sender& send, uint32_t sid = 0) {
        auto id = pending ? pending : session ? session : sid;
        auto last = id == session ? sequence : 0;
        reset();
        reply(send, 'N', id, last);
    }
    template<class Decode>
    void receive(std::string_view packet, const Sender& send, int cols, int rows,
                 std::vector<std::shared_ptr<const Image>>& images, Decode decode) {
        auto line = packet.substr(5); // RBI1;
        if (line.size() < 3 || line[1] != ';') return fault(send);
        const char op = line[0];
        line.remove_prefix(2);
        if (op == 'A' || op == 'N') return; // Never echo a receipt.
        uint32_t id{}, seq{}, index{}, more{};
        if (!field(line,id,op=='E') || !id) return fault(send);
        if (op == 'E') {
            if (id == session || id == pending) {
                reset();
                std::erase_if(images, [](const auto& image) { return image->rbi != nullptr; });
            }
            return;
        }
        if (!field(line,seq)) return fault(send,id);
        auto prefix = packet.substr(0, packet.size()-line.size());
        if (!field(line,index) || !field(line,more) || more > 1 || index >= 1400 ||
            (more && line.size() != 4096)) return fault(send,id);
        if (op == 'S') {
            if (seq) return fault(send,id);
            if (!index) {
                reset();
                std::erase_if(images, [](const auto& image) { return image->rbi != nullptr; });
            }
        } else {
            if (op != 'F' && op != 'K' && op != 'D') return fault(send,id);
            if (!session || session != id) {
                if (!index) reply(send, 'N', id, 0);
                return;
            }
            if (!seq || seq != sequence+1) return fault(send,id);
        }
        if (!part) { pending=id; number=seq; kind=op; }
        if (id != pending || index != part || op != kind || seq != number ||
            !decode(line,!more,bytes,maximum+65536+10)) return fault(send,id);
        ++part;
        if (more) return;
        if (bytes.size() <= 4) return fault(send,id);
        const size_t n = bytes.size()-4;
        auto crc = crc32(0, reinterpret_cast<const Bytef*>(prefix.data()), uInt(prefix.size()));
        if (crc32(crc,bytes.data(),uInt(n)) != word(bytes.data()+n)) return fault(send,id);
        try {
            if (op == 'S') {
                if (n > maximum) return fault(send,id);
                std::vector<uint8_t> json(maximum);
                uLongf actual = uLongf(json.size());
                uLong source = uLong(n);
                if (uncompress2(json.data(),&actual,bytes.data(),&source) != Z_OK || source != n)
                    return fault(send,id);
                decoder->start({json.data(),size_t(actual)});
                session = id;
                discard();
                reply(send,'A',id,0);
                return;
            }
            auto metadata = std::make_shared<RbiFrame>();
            metadata->session = id;
            metadata->sequence = seq;
            Bytes raw(bytes.data(), n);
            if (op != 'F') {
                if (n < 7) return fault(send,id);
                size_t count = word(bytes.data());
                if (!count || count > 65536 || count > n-6) return fault(send,id);
                metadata->snapshot = op == 'K';
                metadata->state.assign(raw.begin()+4,raw.begin()+4+count);
                raw = raw.subspan(4+count);
            }
            if (raw.size() < 2 || raw.size() > maximum) return fault(send,id);
            auto next = std::make_shared<Image>();
            next->cols = cols; next->rows = rows;
            next->rbi = metadata;
            if (defer && decoder->advance(raw)) {
                if (!latest) firstDeferred = Clock::now();
                latest = std::move(next);
            } else {
                decoder->draw(raw,*next);
                images.assign(1, std::move(next));
            }
            sequence = seq;
            discard();
            if (observe) observe(*metadata);
        } catch (...) {
            // The engine can be partially mutated. Only a new setup may resume.
            fault(send,id);
        }
    }
};
}
