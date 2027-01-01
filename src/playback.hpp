#pragma once
#include "sound.hpp"
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace relay {
class AudioPlayer {
    std::mutex lock;
    std::condition_variable wake;
    std::deque<std::string> pending, ready;
    size_t bytes = 0;
    bool quit = false, reset = false;
    std::thread worker;
    void reply(std::string s){
        if(s.empty())return;
        std::lock_guard guard(lock);
        if(!reset && enabled && !quit && ready.size()<64)ready.push_back(std::move(s));
    }
    void run() {
        HWAVEOUT device = nullptr;
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
        if (waveOutOpen(&device, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            failed = true;
            return;
        }
        struct Block {
            int16_t samples[1024]{};
            WAVEHDR h{};
        };
        std::array<Block, 4> blocks{};
        Synth synth;
        int index = 0;
        for (;;) {
            std::deque<std::string> incoming;
            {
                std::unique_lock guard(lock);
                if (!synth.active())
                    wake.wait(guard, [&] { return quit || reset || !pending.empty(); });
                if (quit)
                    break;
                if (reset) {
                    waveOutReset(device);
                    synth = Synth{};
                    reset = false;
                }
                incoming.swap(pending);
                bytes = 0;
            }
            for (auto &s : incoming)
                reply(synth.play(s, fm.load()));
            if (!synth.active())
                continue;
            auto &b = blocks[index];
            if (b.h.dwFlags & WHDR_INQUEUE) {
                Sleep(2);
                continue;
            }
            if (!(b.h.dwFlags & WHDR_PREPARED)) {
                b.h.lpData = reinterpret_cast<LPSTR>(b.samples);
                b.h.dwBufferLength = sizeof b.samples;
                if (waveOutPrepareHeader(device, &b.h, sizeof b.h) != MMSYSERR_NOERROR) {
                    failed = true;
                    break;
                }
            }
            synth.render(b.samples, 512);
            int magnitude=0;
            for(int16_t sample:b.samples)magnitude=std::max(magnitude,std::abs(int(sample)));
            std::unique_lock guard(lock);
            if(reset||quit||!enabled)continue;
            if (waveOutWrite(device, &b.h, sizeof b.h) != MMSYSERR_NOERROR) {
                failed = true;
                break;
            }
            ++submitted;
            if(magnitude)++audible;
            if(magnitude>peak.load())peak=magnitude;
            guard.unlock();
            reply(synth.notifications());
            index = (index + 1) % blocks.size();
        }
        waveOutReset(device);
        for (auto &b : blocks)
            if (b.h.dwFlags & WHDR_PREPARED)
                waveOutUnprepareHeader(device, &b.h, sizeof b.h);
        waveOutClose(device);
    }

  public:
    std::atomic<bool> enabled{false}, fm{false}, failed{false};
    // Successful waveOutWrite calls and their signal levels. Counters
    // persist across silence for diagnostics and never contain samples.
    std::atomic<uint64_t> submitted{0},audible{0};
    std::atomic<int> peak{0};
    std::deque<std::string> replies(){
        std::deque<std::string> batch;
        std::lock_guard guard(lock);
        batch.swap(ready);
        return batch;
    }
    void submit(std::string_view s) {
        if(s.empty() || s.size()>1100000)return;
        std::lock_guard g(lock);
        if(!enabled||failed){
            if(ready.size()>=64)return;
            if(s.starts_with("SyncTERM:C;L;"))ready.push_back(Synth::emptyListing());
            else if(s.starts_with("SyncTERM:Q;")){
                auto r=Synth::query(s.substr(11),false);
                if(!r.empty())ready.push_back(std::move(r));
            }else if(s=="=7")ready.emplace_back("\033[=7n");
            else if(s.starts_with("=7;")){
                unsigned n=0;
                auto r=std::from_chars(s.data()+3,s.data()+s.size(),n);
                if(r.ec==std::errc{} && r.ptr==s.data()+s.size() && (n<17||(n>=100&&n<=103)))
                    ready.push_back(Synth::report(int(n)));
            }
            return;
        }
        if (pending.size() >= 128 || bytes + s.size() > 2097152)
            return;
        if (!worker.joinable())
            worker = std::thread([this] { run(); });
        pending.emplace_back(s);
        bytes += s.size();
        wake.notify_one();
    }
    void silence() {
        std::lock_guard g(lock);
        pending.clear();
        ready.clear();
        bytes = 0;
        reset = true;
        wake.notify_one();
    }
    ~AudioPlayer() {
        {
            std::lock_guard g(lock);
            quit = true;
            wake.notify_one();
        }
        if (worker.joinable())
            worker.join();
    }
};
} // namespace relay
