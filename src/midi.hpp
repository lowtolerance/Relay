#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace relay {
// Parses standard MIDI files into a bounded timeline. No OS sequencer, device,
// external sound bank, or file access. Only open() allocates.
class MidiPlayer {
    static constexpr uint32_t rate = 44100;
    static constexpr uint64_t maxFrames = uint64_t(rate) * 1800;
    static constexpr size_t maxEvents = 65536;
    struct Event {
        uint64_t time; // absolute ticks while parsing, then absolute PCM frames
        uint32_t tempo;
        uint8_t status, key, value;
    };
    std::vector<Event> events;
    size_t next = 0;
    uint64_t now = 0, end = 0;

    static uint32_t integer(std::string_view bytes) {
        uint32_t value = 0;
        for (unsigned char c : bytes) value = (value << 8) | c;
        return value;
    }
    static bool vlq(std::string_view &src, uint32_t &n) {
        n = 0;
        for (int i = 0; i < 4 && !src.empty(); ++i) {
            uint8_t b = uint8_t(src.front());
            src.remove_prefix(1);
            n = (n << 7) | (b & 127);
            if (!(b & 128)) return true;
        }
        return false;
    }
    bool track(std::string_view src) {
        uint64_t tick = 0;
        uint8_t running = 0;
        while (!src.empty()) {
            uint32_t delta;
            if (events.size() >= maxEvents || !vlq(src, delta) || src.empty()) return false;
            tick += delta;
            uint8_t status = uint8_t(src.front());
            if (status & 128) {
                src.remove_prefix(1);
                running = status < 0xf0 ? status : 0;
            } else if (!(status = running)) return false;
            Event e{tick, 0, status, 0, 0};
            if (status < 0xf0) {
                size_t n = (status & 0xe0) == 0xc0 ? 1 : 2;
                if (src.size() < n) return false;
                e.key = uint8_t(src[0]);
                if (n == 2) e.value = uint8_t(src[1]);
                if ((e.key | e.value) & 128) return false;
                src.remove_prefix(n);
            } else {
                if (status != 0xff && status != 0xf0 && status != 0xf7) return false;
                uint8_t type = 0;
                if (status == 0xff) {
                    if (src.empty() || uint8_t(src.front()) > 127) return false;
                    type = uint8_t(src.front());
                    src.remove_prefix(1);
                }
                uint32_t len;
                if (!vlq(src, len) || len > src.size()) return false;
                if (type == 0x2f) {
                    if (len || !src.empty()) return false;
                    events.push_back(e);
                    return true;
                }
                if (type == 0x51) {
                    if (len != 3 || !(e.tempo = integer(src.substr(0, 3)))) return false;
                }
                src.remove_prefix(len);
            }
            events.push_back(e);
        }
        return false; // missing EOT
    }
    bool parse(std::string_view src) {
        if (src.size() < 14 || src.size() > 2 * 1024 * 1024 || !src.starts_with("MThd")) return false;
        auto header = integer(src.substr(4, 4));
        auto format = integer(src.substr(8, 2));
        auto count = integer(src.substr(10, 2));
        auto division = integer(src.substr(12, 2));
        if (header < 6 || header > src.size() - 8 || format > 1 || !count ||
            count > 64 || (!format && count != 1) || !division) return false;
        src.remove_prefix(header + 8);
        for (unsigned i = 0; i < count; ++i) {
            if (src.size() < 8 || !src.starts_with("MTrk")) return false;
            auto length = integer(src.substr(4, 4));
            src.remove_prefix(8);
            if (length > src.size() || !track(src.substr(0, length))) return false;
            src.remove_prefix(length);
        }
        if (!src.empty()) return false;
        std::stable_sort(events.begin(), events.end(), [](const Event &a, const Event &b) {
            return a.time < b.time;
        });
        bool smpte = (division & 0x8000) != 0;
        // 44100 frames / 1,000,000 us reduces to 441 / 10000. Keep the
        // remainder even across tempo changes. Every delta is <= 28 bits,
        // so delta * 24-bit tempo * 441 always fits uint64_t.
        uint64_t numerator = 500000ull * 441, denominator = division * 10000ull;
        if (smpte) {
            unsigned fps = 256 - (division >> 8);
            unsigned ticks = division & 255;
            if (!ticks || (fps != 24 && fps != 25 && fps != 29 && fps != 30)) return false;
            numerator = fps == 29 ? rate * 1001ull : rate;
            denominator = (fps == 29 ? 30000u : fps) * ticks;
        }
        uint64_t previous = 0, frames = 0, fraction = 0;
        size_t kept = 0;
        for (Event e : events) {
            uint64_t units = (e.time - previous) * numerator + fraction;
            previous = e.time;
            frames += units / denominator;
            fraction = units % denominator;
            if (frames > maxFrames) return false;
            if (!smpte && e.tempo) numerator = e.tempo * 441ull;
            if (e.status >= 0xf0) continue;
            // Bound work even on files designed to dispatch all events at once.
            if (kept >= 512 && frames - events[kept - 512].time < 512) return false;
            e.time = frames;
            events[kept++] = e;
        }
        events.resize(kept);
        end = frames;
        return end > 0;
    }

    // One small additive voice model per family. Times in seconds. The
    // oscillator weights correspond to the first five partials.
    struct Tone {
        float attack, decay, sustain, release;
        std::array<float, 5> partials;
    };
    inline static constexpr Tone tones[] = {
        {.003f,.85f,.13f,.19f,{.74f,.22f,.12f,.08f,.04f}}, // keys
        {.001f,.42f,.00f,.23f,{.78f,.02f,.10f,.01f,.29f}}, // chromatic percussion
        {.009f,.32f,.90f,.07f,{.54f,.25f,.29f,.17f,.04f}}, // organ
        {.002f,.46f,.08f,.10f,{.66f,.31f,.18f,.09f,.06f}}, // guitar
        {.004f,.28f,.50f,.09f,{.91f,.19f,.09f,.06f,.03f}}, // bass
        {.038f,.69f,.71f,.28f,{.53f,.28f,.22f,.17f,.10f}}, // strings
        {.070f,.80f,.81f,.36f,{.65f,.19f,.15f,.09f,.04f}}, // ensemble
        {.022f,.13f,.72f,.14f,{.52f,.34f,.23f,.17f,.11f}}, // brass
        {.017f,.13f,.78f,.13f,{.65f,.03f,.32f,.02f,.17f}}, // reeds
        {.026f,.29f,.82f,.16f,{.92f,.09f,.04f,.01f,.00f}}, // pipes
        {.004f,.15f,.74f,.12f,{.62f,.02f,.25f,.01f,.16f}}, // synth lead
        {.15f,1.20f,.74f,.60f,{.68f,.19f,.10f,.03f,.06f}}, // pads
        {.08f,.54f,.38f,.51f,{.56f,.08f,.23f,.18f,.09f}}, // effects
        {.003f,.30f,.06f,.21f,{.59f,.24f,.16f,.12f,.21f}}, // plucked
        {.001f,.18f,.00f,.10f,{.76f,.14f,.11f,.07f,.09f}}, // percussion
        {.015f,.36f,.16f,.33f,{.40f,.18f,.09f,.05f,.04f}}  // effects
    };
    static const std::array<float, 2049> &sine() {
        static const auto table = []{
            std::array<float, 2049> data{};
            for (size_t i = 0; i < 2048; ++i)
                data[i] = float(std::sin(double(i) * (6.283185307179586 / 2048)));
            return data;
        }();
        return table;
    }
    static float wave(uint32_t phase) {
        uint32_t i = phase >> 21;
        float w = float(phase & 0x1fffff) / 2097152.f;
        auto &s = sine();
        return s[i] + (s[i + 1] - s[i]) * w;
    }
    struct Channel {
        int program = 0, volume = 100, pan = 64, expression = 127;
        int wheel = 8192, range = 2, cents = 0, rpnHi = 127, rpnLo = 127;
        float left = 0, right = 0, pitch = 1, mod = 0;
        bool sustain = false;
        void gain() {
            float level = float(volume * expression) / (127.f * 127.f);
            float p = pan <= 64 ? float(pan)/128 : .5f + float(pan-64)/126;
            left = level * std::sqrt(1 - p);
            right = level * std::sqrt(p);
        }
        void bend() {
            pitch = std::exp2((wheel - 8192) * (range + cents * .01f) / (8192.f * 12));
        }
    };
    struct Voice {
        int ch = 0, key = 0;
        uint32_t phase = 0, order = 0, attack = 0;
        float step = 0, velocity = 0, envelope = 0, rise = 0, decay = 0, release = 0;
        float noise = 0, lastNoise = 0, sweep = 0;
        bool down = true, releasing = false, bright = false;
        Tone tone{};
    };
    std::array<Channel,16> channels{};
    std::array<Voice,32> voices{};
    unsigned used = 0;
    uint32_t serial = 0, random = 1, vibrato = 0;
    Voice &allocate() {
        if (used < voices.size()) return voices[used++];
        auto *pick = &voices.front();
        for (auto &v : voices) {
            if (v.releasing != pick->releasing ? v.releasing :
                v.releasing ? v.envelope < pick->envelope : v.order < pick->order) pick = &v;
        }
        return *pick;
    }
    void noteOn(int ch, int key, int velocity) {
        if (ch == 9 && (key == 42 || key == 44)) {
            for (unsigned i = 0; i < used; ++i) {
                auto &v = voices[i];
                if (v.ch == ch && v.key == 46) {v.releasing = true; v.release = .97f;}
            }
        }
        auto &v = allocate();
        v = Voice{};
        v.order = ++serial;
        v.ch = ch;
        v.key = key;
        v.velocity = float(velocity) / 127;
        int patch = channels[ch].program;
        v.tone = tones[patch / 8];
        float hz = 440.f * std::exp2((key-69) / 12.f);
        if (ch == 9) {
            v.tone = tones[14];
            v.tone.partials = {1,0,0,0,0};
            v.tone.attack = .0005f;
            if (key == 35 || key == 36) {
                hz = 55; v.sweep = 2.6f; v.tone.decay = .17f; v.noise = .05f;
            } else if (key == 38 || key == 40 || key == 39) {
                hz = 185; v.sweep = .4f; v.tone.decay = .16f; v.noise = .77f;
            } else if (key == 42 || key == 44 || key == 46 || (key >= 49 && key <= 59 && key != 50)) {
                hz = 0; v.noise = 1; v.bright = true;
                v.tone.decay = (key == 42 || key == 44) ? .055f : key == 46 ? .32f : .68f;
            } else if (key >= 41 && key <= 50) {
                hz = 93 + float(key-41) * 12; v.sweep = .52f; v.noise = .20f;
            } else {
                hz = 380 + float(key) * 6; v.noise = .58f; v.tone.decay = .09f;
            }
        } else {
            float color = float(patch & 7) * .065f;
            for (size_t i = 1; i < v.tone.partials.size(); ++i)
                v.tone.partials[i] *= (.8f + .2f * v.velocity) * (1.f + (i%2 ? color : -color));
            if (patch >= 120) v.noise = .45f;
        }
        v.step = hz * (4294967296.f / rate);
        v.attack = std::max(1u, uint32_t(rate * v.tone.attack));
        v.rise = 1.f / v.attack;
        v.decay = std::exp(-4.60517f / (rate * v.tone.decay));
        v.release = std::exp(-6.90775f / (rate * v.tone.release));
    }
    void noteOff(int ch, int key) {
        if (ch == 9) return;
        Voice *oldest = nullptr;
        for (unsigned i = 0; i < used; ++i) {
            auto &v = voices[i];
            if (v.ch == ch && v.key == key && v.down && (!oldest || v.order < oldest->order)) oldest = &v;
        }
        if (oldest) {
            oldest->down = false;
            oldest->releasing = !channels[ch].sustain;
        }
    }
    void control(int ch, int which, int value) {
        auto &c = channels[ch];
        switch (which) {
        case 1: c.mod = .003f * float(value) / 127; break;
        case 7: c.volume = value; c.gain(); break;
        case 10: c.pan = value; c.gain(); break;
        case 11: c.expression = value; c.gain(); break;
        case 100: c.rpnLo = value; break;
        case 101: c.rpnHi = value; break;
        case 98: case 99: c.rpnHi = c.rpnLo = 127; break;
        case 6: case 38:
            if (c.rpnHi == 0 && c.rpnLo == 0) {
                if (which == 6) c.range = std::min(value, 24);
                else c.cents = std::min(value, 99);
                c.bend();
            }
            break;
        case 120:
            for (unsigned i = used; i; --i)
                if (voices[i-1].ch == ch) {--used; voices[i-1] = voices[used];}
            break;
        case 121:
            c.wheel = 8192; c.mod = 0; c.rpnHi = c.rpnLo = 127;
            c.expression = 127; c.gain(); c.bend(); value = 0;
            [[fallthrough]];
        case 64:
            c.sustain = value >= 64;
            if (!c.sustain) for (unsigned i = 0; i < used; ++i)
                if (voices[i].ch == ch && !voices[i].down) voices[i].releasing = true;
            break;
        case 123: case 124: case 125: case 126: case 127:
            for (unsigned i = 0; i < used; ++i)
                if (voices[i].ch == ch) {voices[i].down = false; voices[i].releasing = !c.sustain;}
            break;
        }
    }
    void dispatch(const Event &e) {
        int ch = e.status & 15;
        auto &c = channels[ch];
        switch (e.status & 0xf0) {
        case 0x90:
            if (e.value) {noteOn(ch, e.key, e.value); break;}
            [[fallthrough]];
        case 0x80: noteOff(ch, e.key); break;
        case 0xb0: control(ch, e.key, e.value); break;
        case 0xc0: c.program = e.key; break;
        case 0xe0: c.wheel = e.key | (e.value << 7); c.bend(); break;
        }
    }
    float sample(Voice &v, float lfo) {
        if (v.releasing) v.envelope *= v.release;
        else if (v.attack) {v.envelope += v.rise; --v.attack;}
        else v.envelope = v.tone.sustain + (v.envelope - v.tone.sustain) * v.decay;
        const auto &c = channels[v.ch];
        auto step = uint32_t(std::min(2080000000.f, v.step * c.pitch * (1 + v.sweep + c.mod * lfo)));
        if (v.sweep > .0001f) v.sweep *= .9975f;
        float s = 0;
        for (unsigned n = 1; n <= 5 && step < 2147483648u/n; ++n)
            if (v.tone.partials[n-1] != 0) s += v.tone.partials[n-1] * wave(v.phase * n);
        v.phase += step;
        if (v.noise > 0) {
            random ^= random << 13; random ^= random >> 17; random ^= random << 5;
            float noise = float(random >> 8) / 8388608.f - 1;
            s = s * (1 - v.noise) + v.noise * (v.bright ? (noise - v.lastNoise)*.62f : noise);
            v.lastNoise = noise;
        }
        return s * v.velocity * v.envelope;
    }

  public:
    bool open(std::string_view data) {
        events.clear();
        end = 0;
        rewind();
        if (!parse(data)) {events.clear(); end = 0; return false;}
        (void)sine();
        return true;
    }
    uint64_t frames() const noexcept {return end;}
    bool active() const noexcept {return now < end;}
    void rewind() noexcept {
        next = now = used = serial = vibrato = 0;
        random = 1;
        for (auto &c : channels) {c = Channel{}; c.gain();}
    }
    // Interleaved stereo, signed 16-bit. Unwritten frames remain untouched.
    size_t render(int16_t *output, size_t stereoFrames) noexcept {
        if (!output) return 0;
        size_t n = std::min(stereoFrames, size_t(end - now));
        for (size_t k = 0; k < n; ++k, ++now) {
            while (next < events.size() && events[next].time <= now) dispatch(events[next++]);
            float left = 0, right = 0, lfo = wave(vibrato);
            vibrato += 506435; // 5.2 Hz
            for (unsigned i = 0; i < used;) {
                auto &v = voices[i];
                float level = sample(v, lfo);
                left += level * channels[v.ch].left;
                right += level * channels[v.ch].right;
                if ((v.releasing || (!v.attack && !v.tone.sustain)) && v.envelope < .0001f) {
                    --used;
                    v = voices[used];
                } else ++i;
            }
            float gain = 5600.f * std::min(1.f, float(end - now - 1) / 88.f);
            *output++ = int16_t(std::clamp(gain * left, -32000.f, 32000.f));
            *output++ = int16_t(std::clamp(gain * right, -32000.f, 32000.f));
        }
        return n;
    }
};
} // namespace relay
