#pragma once
#include <atomic>
#include <algorithm>
#include <memory>
#include <mutex>
#include <deque>
#include <string>
#include <vector>
#include <cstdint>

namespace relay {
enum class TransferPhase { Queued, Running, Successful, Cancelled, Interrupted, Failed };
struct TransferRow {
    uint64_t id = 0, tab = 0, session = 0, began = 0, ended = 0, bytes = 0, total = 0, wire = 0;
    unsigned files = 0;
    std::wstring board, protocol, file, result;
    TransferPhase phase = TransferPhase::Queued;
    bool upload = false;
    bool active() const { return phase == TransferPhase::Queued || phase == TransferPhase::Running; }
};
// All rows are values. No HWND, tab pointers, local paths or payloads survive here.
class TransferLog {
    mutable std::mutex guard;
    std::deque<TransferRow> rows;
    uint64_t next = 0;
    std::atomic<uint64_t> changes{0};

  public:
    static constexpr size_t historyLimit = 192;
    uint64_t version() const { return changes.load(); }
    uint64_t insert(TransferRow &row) {
        std::lock_guard lock(guard);
        row.id = ++next;
        rows.push_front(row);
        ++changes;
        return row.id;
    }
    void post(const TransferRow &row) {
        std::lock_guard lock(guard);
        size_t finished = 0;
        for (auto it = rows.begin(); it != rows.end();) {
            if (it->id == row.id && it->active())
                *it = row;
            if (!it->active() && ++finished > historyLimit)
                it = rows.erase(it);
            else
                ++it;
        }
        ++changes;
    }
    std::vector<TransferRow> snapshot(bool activeOnly = false) const {
        std::lock_guard lock(guard);
        std::vector<TransferRow> result;
        for (auto &row : rows)
            if (row.active())
                result.push_back(row);
        if (!activeOnly)
            for (auto &row : rows)
                if (!row.active())
                    result.push_back(row);
        return result;
    }
    void clearFinished() {
        std::lock_guard lock(guard);
        std::erase_if(rows, [](const auto &row) { return !row.active(); });
        ++changes;
    }
};
} // namespace relay
