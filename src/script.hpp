#pragma once
#include "model.hpp"
#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

// A finite, local post-login menu language. Parsing requires no terminal,
// transport, filesystem or interpreter. Only the caller can supply a sender.
namespace relay::script {
inline constexpr size_t maxSource = 16384, maxSteps = 128, maxSends = 32, maxBytes = 1024;
inline constexpr uint64_t settleMs = 200, maxRunMs = 600000, maxPauseMs = 300000;

namespace detail {
inline uint64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
inline bool alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
}
inline std::string fold(std::string_view s) {
    std::string out;
    bool gap = false;
    for (char c : s) {
        if (c == ' ' || c == '\t') {
            gap = !out.empty();
            continue;
        }
        if (gap)
            out += ' ';
        gap = false;
        out += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return out;
}
inline bool sensitive(std::string_view normalized) {
    std::string compact;
    for (char c : normalized)
        if (alnum(c))
            compact += c;
    for (auto word :
         {"password", "passcode", "passphrase", "onetimecode", "verificationcode", "authenticator",
          "securitycode", "enterpin", "enterotp", "twofactor", "2facode", "mfacode"})
        if (compact.find(word) != compact.npos)
            return true;
    for (auto word : {"pin:", "otp:", "pwd:", "pw:", "pin?", "otp?", "pwd?", "2fa:", "mfa:"})
        if (normalized.find(word) != normalized.npos)
            return true;
    return false;
}
inline bool promptOK(const std::string &s) {
    return s.size() >= 3 && s.size() <= 96 && !sensitive(s) && std::any_of(s.begin(), s.end(), alnum);
}
inline int number(std::string_view word, int max) {
    int n = 0;
    for (char c : word) {
        if (c < '0' || c > '9')
            return 0;
        n = n * 10 + (c - '0');
        if (n > max)
            return 0;
    }
    return n;
}
inline bool idOK(std::string_view id) {
    return !id.empty() && id.size() <= 24 && id.front() >= 'a' && id.front() <= 'z' &&
           std::all_of(id.begin(), id.end(), [](char c) { return alnum(c) || c == '_'; });
}
struct Tokens {
    std::string_view line;
    void trim() {
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t'))
            line.remove_prefix(1);
    }
    bool empty() {
        trim();
        return line.empty();
    }
    std::string_view word() {
        trim();
        auto pos = line.find_first_of(" \t");
        auto token = line.substr(0, pos);
        line.remove_prefix(token.size());
        return token;
    }
    std::string quoted() {
        trim();
        if (line.empty() || line.front() != '"')
            return {};
        line.remove_prefix(1);
        const auto pos = line.find('"');
        if (pos == line.npos)
            return {};
        auto token = line.substr(0, pos);
        line.remove_prefix(pos + 1);
        if ((!line.empty() && line[0] != ' ' && line[0] != '\t') || token.find('\t') != token.npos)
            return {};
        return std::string(token);
    }
};
inline std::string key(std::string_view word) {
    if (word.size() == 1)
        return std::string(word);
    auto k = fold(word);
    if (k == "enter")
        return "\r";
    if (k == "space")
        return " ";
    if (k == "esc")
        return "\x1b";
    if (k == "tab")
        return "\t";
    if (k == "up")
        return "\x1b[A";
    if (k == "down")
        return "\x1b[B";
    if (k == "right")
        return "\x1b[C";
    if (k == "left")
        return "\x1b[D";
    if (k == "home")
        return "\x1b[H";
    if (k == "end")
        return "\x1b[F";
    if (k == "pgup")
        return "\x1b[5~";
    if (k == "pgdn")
        return "\x1b[6~";
    if (k.starts_with('f')) {
        constexpr const char *codes[] = {"",         "\x1bOP",   "\x1bOQ",   "\x1bOR",   "\x1bOS",
                                         "\x1b[15~", "\x1b[17~", "\x1b[18~", "\x1b[19~", "\x1b[20~",
                                         "\x1b[21~", "\x1b[23~", "\x1b[24~"};
        return codes[number(std::string_view(k).substr(1), 12)];
    }
    return {};
}
enum class Op { Wait, Send, Delay, Jump, Stop };
struct Step {
    Op op = Op::Wait;
    size_t line = 0;
    uint64_t duration = 0;
    std::string prompt, alternate, bytes;
    size_t target = 0, expired = 0;
};
struct Pending {
    Step step;
    std::string target, expired;
};
} // namespace detail

class Program {
    std::vector<detail::Step> steps;
    std::wstring instructions;
    size_t sendCount = 0, byteCount = 0;
    friend std::optional<Program> parse(std::string_view, std::wstring &);
    friend class Runner;

  public:
    size_t size() const { return steps.size(); }
    size_t sends() const { return sendCount; }
    size_t bytes() const { return byteCount; }
    const std::wstring &preview() const { return instructions; }
};

inline std::optional<Program> parse(std::string_view source, std::wstring &error) {
    using namespace detail;
    error.clear();
    size_t lineNumber = 0;
    auto reject = [&](const wchar_t *why) -> std::optional<Program> {
        error = (lineNumber ? L"Line " + std::to_wstring(lineNumber) + L". " : L"") + why;
        return {};
    };
    if (source.size() > maxSource)
        return reject(L"Script exceeds 16 KiB.");
    if (source.starts_with("\xef\xbb\xbf"))
        source.remove_prefix(3);
    Program p;
    std::map<std::string, size_t> labels;
    std::vector<Pending> code;
    size_t begin = 0, repeat = 0;
    while (!source.empty()) {
        ++lineNumber;
        auto end = source.find('\n');
        auto line = source.substr(0, end);
        source.remove_prefix(line.size() + (end != source.npos));
        if (line.ends_with('\r'))
            line.remove_suffix(1);
        if (line.size() > 256 || std::any_of(line.begin(), line.end(), [](unsigned char c) {
                return c != '\t' && (c < 32 || c > 126);
            }))
            return reject(L"Use up to 256 printable ASCII characters per line.");
        Tokens tokens{line};
        if (tokens.empty() || tokens.line.front() == '#')
            continue;
        if (!p.instructions.empty())
            p.instructions += L'\n';
        for (auto c : tokens.line)
            p.instructions += c == '\t' ? L' ' : wchar_t(c);
        auto op = tokens.word();
        Pending next;
        auto &s = next.step;
        s.line = lineNumber;
        if (op == "wait") {
            int seconds = number(tokens.word(), 120);
            s.prompt = fold(tokens.quoted());
            if (!seconds || !promptOK(s.prompt))
                return reject(
                    L"Use wait, 1 to 120 seconds and a quoted public prompt of 3 to 96 characters.");
            s.duration = 1000u * seconds;
            if (!tokens.empty()) {
                auto clause = tokens.word();
                if (clause == "or") {
                    s.alternate = fold(tokens.quoted());
                    if (!promptOK(s.alternate) || s.alternate == s.prompt || tokens.word() != "goto")
                        return reject(L"Use a different public prompt and goto with a forward label.");
                    next.target = tokens.word();
                    if (!idOK(next.target))
                        return reject(L"Check the alternate label.");
                    clause = tokens.word();
                }
                if (clause == "timeout") {
                    next.expired = tokens.word();
                    if (!idOK(next.expired))
                        return reject(L"Check the timeout label.");
                } else if (!clause.empty())
                    return reject(L"Expected an alternate prompt or timeout clause.");
            }
        } else if (op == "delay") {
            s.op = Op::Delay;
            s.duration = number(tokens.word(), 10000);
            if (!s.duration)
                return reject(L"Use a delay of 1 to 10000 milliseconds.");
        } else if (op == "text" || op == "line" || op == "key") {
            s.op = Op::Send;
            if (op == "key") {
                s.bytes = key(tokens.word());
                if (s.bytes.empty())
                    return reject(L"Unknown key. Try a letter, space, enter or F1.");
            } else {
                s.bytes = tokens.quoted();
                if (s.bytes.empty() || s.bytes.size() > 128 || sensitive(fold(s.bytes)))
                    return reject(L"Enter 1 to 128 quoted public characters. Do not include credentials.");
                if (op == "line")
                    s.bytes += '\r';
            }
        } else if (op == "stop")
            s.op = Op::Stop;
        else if (op == "goto") {
            s.op = Op::Jump;
            next.target = tokens.word();
            if (!idOK(next.target))
                return reject(L"Choose a later label.");
        } else if (op == "label") {
            auto name = tokens.word();
            if (!idOK(name) || repeat || !tokens.empty() || !labels.emplace(name, code.size()).second)
                return reject(L"Use a unique lowercase label outside repeat blocks.");
            continue;
        } else if (op == "repeat") {
            if (repeat)
                return reject(L"Nested repeats are not supported.");
            repeat = number(tokens.word(), 16);
            begin = code.size();
            if (!repeat || !tokens.empty())
                return reject(L"Repeat takes a count from 1 to 16.");
            continue;
        } else if (op == "end") {
            if (!repeat || begin == code.size() || !tokens.empty())
                return reject(L"End needs a nonempty repeat block.");
            const size_t count = code.size() - begin;
            if (begin + repeat * count > maxSteps)
                return reject(L"Too many instructions after expanding repeats.");
            code.reserve(begin + repeat * count);
            for (size_t k = 1; k < repeat; ++k)
                for (size_t i = begin; i < begin + count; ++i)
                    code.push_back(code[i]);
            repeat = 0;
            continue;
        } else
            return reject(L"Unknown instruction. See SCRIPTING.md for the menu language.");
        if (!tokens.empty())
            return reject(L"Unexpected text after instruction.");
        if (code.size() == maxSteps)
            return reject(L"Use at most 128 expanded instructions.");
        code.push_back(std::move(next));
    }
    if (repeat)
        return reject(L"Missing end after repeat.");
    if (code.empty())
        return reject(L"Enter at least one instruction.");
    for (size_t i = 0; i < code.size(); ++i) {
        auto &entry = code[i];
        auto &s = entry.step;
        lineNumber = s.line;
        auto link = [&](const std::string &label, size_t &to) {
            if (label.empty())
                return true;
            auto it = labels.find(label);
            if (it == labels.end())
                return false;
            to = it->second;
            return to > i && to < code.size() &&
                   (code[to].step.op == Op::Wait || code[to].step.op == Op::Stop);
        };
        if (!link(entry.target, s.target) || !link(entry.expired, s.expired))
            return reject(L"Branch only to a label on a later wait or stop.");
        if (s.op == Op::Send) {
            size_t at = i;
            if (at && code[at - 1].step.op == Op::Delay)
                --at;
            if (!at || code[at - 1].step.op != Op::Wait)
                return reject(L"Each send requires a new wait, with at most one intervening delay.");
            if ((i == at ? 0 : code[at].step.duration) + settleMs >= code[at - 1].step.duration)
                return reject(L"Allow more time for the delay and prompt check.");
            ++p.sendCount;
            p.byteCount += s.bytes.size();
            if (p.sendCount > maxSends || p.byteCount > maxBytes)
                return reject(L"A script can send at most 32 responses and 1024 bytes.");
        }
        p.steps.push_back(s);
    }
    return p;
}

namespace detail {
struct View {
    int row = -1, column = 0;
    uint64_t revision = 0;
    std::string line;
    bool matches(std::string_view prompt) const {
        if (prompt.empty())
            return false;
        size_t offset = 0;
        while ((offset = line.find(prompt, offset)) != line.npos) {
            const size_t end = offset + prompt.size();
            if ((!offset || !alnum(prompt.front()) || !alnum(line[offset - 1])) &&
                (end == line.size() || !alnum(prompt.back()) || !alnum(line[end])))
                return true;
            ++offset;
        }
        return false;
    }
    bool operator==(const View &) const = default;
};
// A public prompt is eligible only at the active input line. A blank
// cursor at column zero also permits a prompt immediately above it.
inline View input(const Frame &f) {
    if (f.cols < 1 || f.cols > 1024 || f.rows < 1 || f.rows > 512 || f.cx < 0 || f.cx >= f.cols || f.cy < 0 ||
        f.cy >= f.rows || f.cells.size() != size_t(f.cols * f.rows) || f.revisions.size() != size_t(f.rows))
        return {};
    for (int y = f.cy; y >= 0 && y >= f.cy - 1; --y) {
        for (const auto &im : f.images)
            if (!im || (im->y <= y && y < int64_t(im->y) + im->rows))
                return {};
        std::string line;
        line.reserve(f.cols);
        for (int x = 0; x < f.cols; ++x) {
            const auto &c = f.cells[y * f.cols + x];
            if (c.attr & 32)
                continue;
            // Non-ASCII decorations can surround a prompt, never form it.
            if (c.ch != U' ' && ((c.fg & 0xffffff) == (c.bg & 0xffffff)))
                return {};
            line += char(c.ch >= 32 && c.ch <= 126 && !c.mark[0] && !c.mark[1] ? c.ch : 127);
        }
        line = fold(line);
        if (y == f.cy && f.cx == 0 && y > 0 && line.empty())
            continue;
        return {y, f.cx, f.revisions[y], std::move(line)};
    }
    return {};
}
} // namespace detail

enum class State { Off, Waiting, Paused, Done, Aborted, Timeout, Sensitive };
class Runner {
    mutable std::mutex mutex;
    State phase = State::Off;
    Program plan;
    size_t pos = 0;
    uint64_t started = 0, stepAt = 0, pausedAt = 0, matchedAt = 0;
    Frame frame;
    detail::View candidate;
    bool refresh = false;
    std::array<unsigned char, maxSteps> stale{};
    bool running() const { return phase == State::Waiting || phase == State::Paused; }
    void finish(State result) {
        phase = result;
        candidate = {};
        frame = {};
        plan = {};
        stale.fill(0);
        refresh = false;
    }
    void enter(size_t next, uint64_t now) {
        if (next >= plan.size() || plan.steps[next].op == detail::Op::Stop)
            return finish(State::Done);
        pos = next;
        stepAt = now;
        refresh = true;
        candidate = {};
    }
    void markVisible(const detail::View &now, bool sent) {
        for (size_t i = pos; i < plan.size(); ++i) {
            if (!sent && !stale[i])
                continue;
            const auto &s = plan.steps[i];
            unsigned mask = now.matches(s.prompt) + 2u * now.matches(s.alternate);
            stale[i] = static_cast<unsigned char>(sent ? mask : (stale[i] & mask));
        }
    }

  public:
    // Sample time under the same lock as the phase transition. A reader tick
    // queued behind a UI resume must never predate the new step timestamp.
    bool begin(Program p, std::optional<uint64_t> clock = {}) {
        std::lock_guard guard(mutex);
        const uint64_t now = clock ? *clock : detail::nowMs();
        if (!p.size() || running())
            return false;
        finish(State::Off);
        plan = std::move(p);
        started = now;
        phase = State::Waiting;
        enter(0, now);
        return true;
    }
    void reset() {
        std::lock_guard guard(mutex);
        finish(State::Off);
    }
    bool active() const {
        std::lock_guard guard(mutex);
        return running();
    }
    State state() const {
        std::lock_guard guard(mutex);
        return phase;
    }
    bool paused() const { return state() == State::Paused; }
    void abort() {
        std::lock_guard guard(mutex);
        if (running())
            finish(State::Aborted);
    }
    void togglePause(std::optional<uint64_t> clock = {}) {
        std::lock_guard guard(mutex);
        const uint64_t now = clock ? *clock : detail::nowMs();
        if (phase == State::Waiting) {
            phase = State::Paused;
            pausedAt = now;
            candidate = {};
        } else if (phase == State::Paused) {
            if (now - pausedAt >= maxPauseMs || now - started >= maxRunMs)
                return finish(State::Timeout);
            stepAt += now - pausedAt;
            phase = State::Waiting;
            refresh = true;
        }
    }
    std::wstring status() const {
        std::lock_guard guard(mutex);
        switch (phase) {
        case State::Off:
            return {};
        case State::Waiting:
            return L"Script " + std::to_wstring(pos + 1) + L"/" + std::to_wstring(plan.size());
        case State::Paused:
            return L"Script paused";
        case State::Done:
            return L"Script finished";
        case State::Aborted:
            return L"Script stopped";
        case State::Timeout:
            return L"Script timed out";
        case State::Sensitive:
            return L"Script stopped at private prompt";
        }
        return {};
    }
    // Only the reader thread invokes tick. Serialize cancellation with the
    // single outgoing write. The sender must not call back into this Runner.
    template <class Display, class Send>
    void tick(Display &terminal, bool dirty, bool blocked, Send &&send, std::optional<uint64_t> clock = {}) {
        std::lock_guard guard(mutex);
        using detail::Op;
        if (!running())
            return;
        const uint64_t now = clock ? *clock : detail::nowMs();
        if (blocked || terminal.modes().kitty)
            return finish(State::Aborted);
        if (now - started >= maxRunMs)
            return finish(State::Timeout);
        if (phase == State::Paused) {
            if (now - pausedAt >= maxPauseMs)
                finish(State::Timeout);
            return;
        }
        const auto &s = plan.steps[pos];
        if (s.op == Op::Jump)
            return enter(s.target, now);
        if (s.op == Op::Delay) {
            if (now - stepAt >= s.duration)
                enter(pos + 1, now);
            return;
        }
        if (s.op != Op::Wait)
            return finish(State::Aborted);
        if (now - stepAt >= s.duration) {
            if (s.expired)
                return enter(s.expired, now);
            return finish(State::Timeout);
        }
        if (terminal.synchronized()) {
            candidate = {};
            refresh = true;
            return;
        }
        size_t response = pos + 1;
        uint64_t stability = settleMs;
        if (response + 1 < plan.size() && plan.steps[response].op == Op::Delay &&
            plan.steps[response + 1].op == Op::Send)
            stability += plan.steps[response++].duration;
        const bool due = candidate.row >= 0 && now - matchedAt >= stability;
        if (!dirty && !refresh && !due)
            return;
        // Never act on a cached display. Re-read even when the caller has
        // already consumed its dirty flag for a redraw.
        terminal.snapshot(frame);
        refresh = false;
        auto view = detail::input(frame);
        if (view.row < 0) {
            candidate = {};
            return;
        }
        if (detail::sensitive(view.line))
            return finish(State::Sensitive);
        markVisible(view, false);
        bool alternate = view.matches(s.alternate);
        bool ready = alternate ? !(stale[pos] & 2) : !(stale[pos] & 1) && view.matches(s.prompt);
        if (!ready) {
            candidate = {};
            return;
        }
        if (view != candidate) {
            candidate = std::move(view);
            matchedAt = now;
            return;
        }
        if (!due)
            return;
        if (alternate)
            return enter(s.target, now);
        if (response >= plan.size() || plan.steps[response].op != Op::Send)
            return enter(pos + 1, now);
        const auto &action = plan.steps[response];
        std::string payload = action.bytes;
        if (terminal.modes().appCursor && payload.size() == 3 && payload.starts_with("\x1b["))
            payload[1] = 'O';
        send(std::string_view(payload));
        markVisible(view, true);
        enter(response + 1, now);
    }
};
} // namespace relay::script
