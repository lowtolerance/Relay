#pragma once
#include "qwk.hpp"
#include <iterator>

namespace relay::qwk {

// CP437 glyphs each occupy one cell. Preserve hard breaks, indentation and
// blank lines. Bound the number of allocated rows even for all-newline data.
inline std::vector<std::wstring> wrap(std::wstring_view text, int columns) {
    constexpr size_t maxRows = 65536;
    const size_t width = size_t(std::clamp(columns, 1, 1024));
    bool clipped = text.size() > detail::maxBody;
    text = text.substr(0, detail::maxBody);
    std::vector<std::wstring> rows;
    for (;;) {
        size_t lf = text.find(L'\n');
        auto line = text.substr(0, lf);
        if (line.ends_with(L'\r'))
            line.remove_suffix(1);
        do {
            if (rows.size() == maxRows) {
                clipped = true;
                break;
            }
            if (line.size() <= width) {
                rows.emplace_back(line);
                break;
            }
            size_t at = line.substr(0, width + 1).rfind(L' ');
            // Do not isolate or strip an indentation-only prefix.
            if (at == line.npos || line.substr(0, at).find_first_not_of(L' ') == line.npos) {
                rows.emplace_back(line.substr(0, width));
                line.remove_prefix(width);
            } else {
                rows.emplace_back(line.substr(0, at));
                line.remove_prefix(at + 1);
            }
        } while (!line.empty());
        if (lf == text.npos || rows.size() == maxRows) {
            if (lf != text.npos)
                clipped = true;
            break;
        }
        text.remove_prefix(lf + 1);
    }
    if (clipped) {
        if (rows.size() == maxRows)
            rows.pop_back();
        rows.emplace_back(std::wstring_view(L"[Display limit]").substr(0, width));
    }
    return rows;
}

struct Inbox {
    Packet packet;
    std::wstring query;
    std::vector<int> hits;
    int cursor = 0, scroll = 0;
    bool loaded = false, reading = false;
    int conference = -1;

    bool open(const std::filesystem::path &path, std::wstring &error) {
        Inbox candidate;
        if (!qwk::open(path, candidate.packet, error))
            return false;
        candidate.loaded = true;
        candidate.refresh();
        *this = std::move(candidate);
        return true;
    }
    void close() { *this = Inbox{}; }
    void refresh() {
        hits = packet.search(query, conference);
        cursor = scroll = 0;
        reading = false;
    }
    void cycleArea(int direction) {
        if (!direction)
            return;
        auto &areas = packet.conferences;
        auto it = areas.find(conference);
        // end() represents all conferences and is part of the cycle.
        if (direction > 0)
            it = it == areas.end() ? areas.begin() : std::next(it);
        else
            it = it == areas.begin() ? areas.end() : std::prev(it);
        conference = it == areas.end() ? -1 : it->first;
        refresh();
    }
    std::wstring area() const { return conference < 0 ? L"All areas" : packet.area(conference); }
    void move(int delta) {
        cursor =
            hits.empty() ? 0 : int(std::clamp<int64_t>(int64_t(cursor) + delta, 0, int64_t(hits.size() - 1)));
        scroll = 0;
    }
    const Message *current() const {
        if (size_t(cursor) >= hits.size())
            return nullptr;
        auto i = size_t(hits[cursor]);
        return i < packet.messages.size() ? &packet.messages[i] : nullptr;
    }
    void thread(bool parent) {
        if (!current())
            return;
        int from = hits[cursor];
        int target = parent ? packet.parent(from) : packet.nextInThread(from);
        if (target < 0)
            return;
        auto locate = [&]() { return std::lower_bound(hits.begin(), hits.end(), target); };
        auto it = locate();
        if (it == hits.end() || *it != target) {
            // A reply can be relevant even though it omits the search phrase.
            // Keep the area filter and do not unexpectedly leave reading mode.
            bool wasReading = reading;
            query.clear();
            refresh();
            reading = wasReading && !hits.empty();
            it = locate();
        }
        if (it != hits.end() && *it == target) {
            cursor = int(it - hits.begin());
            scroll = 0;
        }
    }
};
} // namespace relay::qwk
