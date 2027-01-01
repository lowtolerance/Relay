#pragma once
#include "model.hpp"

namespace relay {
// Terminal is owned by the reader thread. Snapshots contain independent
// storage plus immutable shared images and can be moved to the renderer.
// Sender receives a borrowed view, valid only during the call.
class Terminal {
public:
    explicit Terminal(Options opts, Sender send = {});
    ~Terminal();
    Terminal(Terminal&&) noexcept;
    Terminal& operator=(Terminal&&) noexcept;
    Terminal(const Terminal&) = delete;
    Terminal& operator=(const Terminal&) = delete;

    void feed(std::string_view bytes);
    void resize(int cols, int rows, int cellWidth, int cellHeight);
    void snapshot(Frame& out, int historyOffset = 0) const;
    int historySize() const;
    Modes modes() const;
    bool synchronized() const;
    void setAudio(Sender callback); // borrowed CTerm music string or SyncTERM:A; APC
    void resetRip();
    // Reader thread only. The UI copies the region and fills its input values.
    bool activateRip(const RipRegion& action);
    void setBell(std::function<void()> callback);
private:
    struct Impl;
    std::unique_ptr<Impl> state_;
};
}
