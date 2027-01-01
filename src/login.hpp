#pragma once
#include "model.hpp"
#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <utility>
#ifdef _WIN32
#include <windows.h>

#include <wincrypt.h>

#include <dpapi.h>
#endif

namespace relay::login {

inline constexpr int maxSteps = 12, settleMs = 170;
enum class Action : uint8_t { Handle, Enter, Key, Command, Secret, Wait, Delay };
struct Step {
    std::string prompt;
    Action action = Action::Handle;
    std::string value; // Only public handle, key or command. Never a password.
    int erase = 0;
    std::string alternate{};
    int branch = 0;  // alternate only: 0 same action, -1 finish, otherwise 1-based forward destination
    int delayMs = 0; // pre-send stability delay, or total duration for Action::Delay
    int timeout = 0; // seconds, 0 inherits the program default
    bool optional = false;
    bool operator==(const Step &) const = default;
};
struct Program {
    bool enabled = false;
    int timeout = 30;
    std::vector<Step> steps;
    bool operator==(const Program &) const = default;
};
inline Program guest() { return {false, 30, {{"Login:", Action::Handle, "guest", 0}}}; }

namespace detail {
inline bool printable(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= 32 && c <= 126; });
}
inline std::string normalized(std::string_view s) {
    std::string out;
    bool space = false;
    for (char c : s) {
        if (c == ' ') {
            space = !out.empty();
            continue;
        }
        if (space) {
            out += ' ';
            space = false;
        }
        out += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    return out;
}
inline bool sensitive(std::string_view s) {
    for (auto term :
         {"password", "passphrase", "passcode", "pass word", "pass code", "one-time code", "enter pin"})
        if (s.find(term) != s.npos)
            return true;
    return false;
}
inline const wchar_t *responseProblem(const Step &step, bool ssh) {
    const auto p = normalized(step.prompt);
    if (step.prompt.size() > 64 || !printable(step.prompt) || p.size() < 3 ||
        p.find_first_of("abcdefghijklmnopqrstuvwxyz0123456789") == p.npos)
        return L"Enter 3 to 64 printable ASCII characters from the prompt, including a letter or number.";
    if (step.erase < 0 || step.erase > 16 || (step.erase && step.action != Action::Handle))
        return L"Choose 0 to 16 backspaces for a handle only.";
    if (!printable(step.value) || step.value.size() > 32)
        return L"Public input must contain at most 32 printable ASCII characters.";
    if (step.action == Action::Secret) {
        if (!ssh)
            return L"Saved BBS passwords require SSH and a previously verified host key.";
        if (!step.value.empty())
            return L"A saved password step must have an empty public input.";
        if ((p.back() != ':' && p.back() != '?') ||
            (p.find("password") == p.npos && p.find("passphrase") == p.npos && p.find("passcode") == p.npos))
            return L"Use the complete password prompt, including password, passphrase or passcode and a "
                   L"final "
                   L"colon or question mark.";
        return nullptr;
    }
    if (sensitive(p) && step.action != Action::Enter)
        return L"Use the saved BBS password action for a password prompt. Never type a secret into public "
               L"input.";
    switch (step.action) {
    case Action::Handle:
        if (normalized(step.value).empty())
            return L"Enter the public handle for this board.";
        break;
    case Action::Enter:
    case Action::Wait:
        if (!step.value.empty())
            return L"This action does not take public input.";
        break;
    case Action::Key:
        if (step.value.size() != 1)
            return L"Enter exactly one printable ASCII menu key.";
        break;
    case Action::Command:
        if (normalized(step.value).empty())
            return L"Enter a public menu command.";
        break;
    default:
        return L"Choose an action.";
    }
    return nullptr;
}
inline const wchar_t *problem(const Step &step, bool ssh) {
    if (step.timeout < 0 || step.timeout > 120)
        return L"Use 0 for the default timeout or enter 1 to 120 seconds.";
    if (step.delayMs < 0 || step.delayMs > 10000)
        return L"Choose a delay from 0 to 10000 milliseconds.";
    if (step.action == Action::Delay) {
        if (!step.prompt.empty() || !step.alternate.empty() || step.branch || step.optional || step.timeout ||
            !step.value.empty() || step.erase || !step.delayMs)
            return L"A timed delay takes only a duration of 1 to 10000 milliseconds.";
        return nullptr;
    }
    if (step.action == Action::Secret && (!step.alternate.empty() || step.branch || step.optional))
        return L"A password requires a single, mandatory prompt.";
    if (step.branch < -1 || step.branch > maxSteps || (step.branch && step.alternate.empty()))
        return L"Enter an alternate prompt and select a later destination.";
    if (auto why = responseProblem(step, ssh))
        return why;
    if (!step.alternate.empty()) {
        if (normalized(step.prompt) == normalized(step.alternate))
            return L"Use two distinct prompts or leave the alternative blank.";
        Step other = step;
        other.prompt = step.alternate;
        if (auto why = responseProblem(other, ssh))
            return why;
    }
    return nullptr;
}
inline const wchar_t *problem(const Program &program, bool ssh) {
    if (program.timeout < 5 || program.timeout > 120)
        return L"Choose 5 to 120 seconds per prompt.";
    if (program.steps.size() > maxSteps || (program.enabled && program.steps.empty()))
        return L"An enabled login sequence needs 1 to 12 steps.";
    int secrets = 0, number = 0;
    for (const auto &step : program.steps) {
        ++number;
        if (auto error = problem(step, ssh))
            return error;
        if (step.action == Action::Secret && ++secrets > 1)
            return L"Only one saved password step is allowed per connection.";
        if (step.branch > 0 && (step.branch <= number || step.branch > int(program.steps.size())))
            return L"Each branch must go to a later step or finish the sequence.";
        if (step.action != Action::Delay &&
            step.delayMs + settleMs >= 1000 * (step.timeout ? step.timeout : program.timeout))
            return L"Allow enough time for the delay plus the prompt stability check.";
    }
    return nullptr;
}

// Keep the original representation for simple plans so they can still be
// shared with 0.7. Extended plans are bounded to 12 * 170 + 6 bytes.
inline std::string encode(const Program &p) {
    if (problem(p, true))
        return {};
    bool extended =
        p.steps.size() > 6 || std::any_of(p.steps.begin(), p.steps.end(), [](const Step &s) {
            return s.action > Action::Secret || !s.alternate.empty() || s.timeout || s.delayMs || s.optional;
        });
    std::string data = extended ? "RL2" : "RL1";
    data += char(p.enabled);
    data += char(p.timeout);
    data += char(p.steps.size());
    for (const auto &step : p.steps) {
        data += char(step.action);
        data += char(step.erase);
        data += char(step.prompt.size());
        data += char(step.value.size());
        if (extended) {
            data += char(step.alternate.size());
            data += char(step.branch + 1);
            data += char(step.delayMs & 255);
            data += char(step.delayMs >> 8);
            data += char(step.timeout);
            data += char(step.optional);
        }
        data += step.prompt;
        data += step.value;
        data += step.alternate;
    }
    return data;
}
inline std::optional<Program> decode(std::string_view data, bool ssh) {
    auto byte = [&](int i) { return int(static_cast<unsigned char>(data[i])); };
    const bool extended = data.starts_with("RL2");
    if (data.size() < 6 || data.size() > (extended ? 2046u : 606u) ||
        (!extended && !data.starts_with("RL1")) || byte(3) > 1 || byte(5) > (extended ? maxSteps : 6))
        return {};
    Program p{data[3] != 0, byte(4), {}};
    int count = byte(5);
    data.remove_prefix(6);
    for (int i = 0; i < count; ++i) {
        size_t header = extended ? 10 : 4;
        if (data.size() < header || byte(0) > int(extended ? Action::Delay : Action::Secret))
            return {};
        int q = byte(2), v = byte(3), alt = extended ? byte(4) : 0;
        if (data.size() < header + q + v + alt)
            return {};
        Step step;
        step.action = Action(byte(0));
        step.erase = byte(1);
        if (extended) {
            if (byte(9) > 1)
                return {};
            step.branch = byte(5) - 1;
            step.delayMs = byte(6) + 256 * byte(7);
            step.timeout = byte(8);
            step.optional = byte(9) != 0;
        }
        data.remove_prefix(header);
        step.prompt = data.substr(0, q);
        step.value = data.substr(q, v);
        step.alternate = data.substr(q + v, alt);
        data.remove_prefix(q + v + alt);
        p.steps.push_back(std::move(step));
    }
    if (!data.empty() || problem(p, ssh))
        return {};
    return p;
}

// Keep destinations attached to the intended step when the editor reorders
// the list. Refuse deletion of a target or creation of a backward edge.
inline bool moveStep(Program &p, int from, int to) {
    int size = int(p.steps.size());
    if (from < 0 || to < 0 || from >= size || to >= size)
        return false;
    Program changed = p;
    std::swap(changed.steps[from], changed.steps[to]);
    for (int i = 0; i < size; i++) {
        auto &branch = changed.steps[i].branch;
        if (branch == from + 1)
            branch = to + 1;
        else if (branch == to + 1)
            branch = from + 1;
        if (branch > 0 && branch <= i + 1)
            return false;
    }
    p.steps.swap(changed.steps);
    return true;
}
inline bool removeStep(Program &p, int index) {
    if (index < 0 || index >= int(p.steps.size()))
        return false;
    for (auto &s : p.steps)
        if (s.branch == index + 1)
            return false;
    p.steps.erase(p.steps.begin() + index);
    for (auto &s : p.steps)
        if (s.branch > index + 1)
            --s.branch;
    return true;
}
inline uint64_t millis() {
    return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}
struct Mark {
    int row = -1, column = 0;
    uint64_t revision = 0;
    bool operator==(const Mark &) const = default;
    explicit operator bool() const { return row >= 0; }
};
// An occasional Telnet echo leaves the printable tail of a position
// report after the login prompt. Never erase a caller's typed response.
inline bool reportTail(std::string_view tail, int erase) {
    if (tail.empty())
        return true;
    if (tail.front() == ' ')
        tail.remove_prefix(1);
    if (!erase || tail.empty() || tail.size() > size_t(erase) || tail.back() != 'r')
        return false;
    tail.remove_suffix(1);
    if (tail.starts_with("^["))
        tail.remove_prefix(2);
    if (tail.starts_with("["))
        tail.remove_prefix(1);
    if (tail.starts_with("?"))
        tail.remove_prefix(1);
    const auto sep = tail.find(';');
    if (sep == tail.npos || sep > 4 || tail.size() - sep < 2 || tail.size() - sep > 5)
        return false;
    for (size_t i = 0; i < tail.size(); i++)
        if (i != sep && (tail[i] < '0' || tail[i] > '9'))
            return false;
    return true;
}
// Search the cursor line, never scrollback. A public prompt can also finish
// immediately above an empty input line. No match through a hidden image.
inline Mark match(const Frame &f, const Step &step, bool alternate = false) {
    if (f.cols < 1 || f.cols > 1024 || f.rows < 1 || f.rows > 512 || f.cy < 0 || f.cy >= f.rows || f.cx < 0 ||
        f.cx >= f.cols || f.cells.size() != size_t(f.rows * f.cols) || f.revisions.size() != size_t(f.rows) ||
        !f.images.empty())
        return {};
    auto prompt = normalized(alternate ? step.alternate : step.prompt);
    if (prompt.empty())
        return {};
    const bool secret = step.action == Action::Secret;
    for (int r = f.cy; r >= 0 && r >= f.cy - 1; --r) {
        std::string line;
        int last = -1;
        for (int x = 0; x < f.cols; ++x) {
            const auto &cell = f.cells[r * f.cols + x];
            if (cell.attr & 32)
                continue;
            auto c = cell.ch;
            if (c != U' ')
                last = x;
            // Avoid matching concealed text, decorated lookalikes or controls.
            line += char(c >= 32 && c <= 126 && !cell.mark[0] && (cell.fg != cell.bg || c == U' ') ? c : 127);
        }
        auto actual = normalized(line);
        if (actual.empty() && !secret && r == f.cy && f.cx == 0)
            continue;
        if (secret) {
            if (actual != prompt || last >= f.cx)
                return {};
        } else {
            auto at = actual.rfind(prompt);
            if (at == actual.npos)
                return {};
            if (step.action != Action::Enter && sensitive(actual))
                return {};
            if (step.action == Action::Handle) {
                if (at && ((actual[at - 1] >= 'a' && actual[at - 1] <= 'z') ||
                           (actual[at - 1] >= '0' && actual[at - 1] <= '9')))
                    return {};
                auto suffix = std::string_view(actual).substr(at + prompt.size());
                if (!reportTail(suffix, step.erase))
                    return {};
            }
        }
        return {r, f.cx, f.revisions[r]};
    }
    return {};
}
inline void wipe(char *p, size_t n) {
#ifdef _WIN32
    if (n)
        SecureZeroMemory(p, n);
#else
    volatile char *dst = p;
    while (n--)
        *dst++ = 0;
#endif
}
struct SecretLine {
    std::string source;
    std::array<char, 2049> line{};
    ~SecretLine() {
        wipe(source.data(), source.size());
        wipe(line.data(), line.size());
    }
};
} // namespace detail

enum class State { Off, Waiting, Paused, Done, Aborted, Timeout, Invalid, RequiresPin, NoCredential };
class Runner {
    mutable std::mutex lock;
    State phase = State::Off;
    Program plan;
    size_t pos = 0;
    Frame frame;
    struct Choice {
        size_t step = 0;
        bool alternate = false;
        detail::Mark mark{};
        bool operator==(const Choice &) const = default;
    } candidate;
    uint64_t stepAt = 0, pausedAt = 0, matchedAt = 0;
    // Two bits per future step. A visible prompt at the time of a send is
    // ineligible until it disappears, even across a wait or a branch.
    uint32_t stale = 0;
    bool refresh = false, pinned = false;
    bool running() const { return phase == State::Waiting || phase == State::Paused; }
    void finish(State result) {
        phase = result;
        frame = {};
        candidate = {};
        stale = 0;
        refresh = false;
    }
    void enter(size_t index, uint64_t now) {
        if (index >= plan.steps.size())
            return finish(State::Done);
        pos = index;
        stepAt = now;
        candidate = {};
        refresh = true;
    }
    uint32_t seen(uint32_t mask) const {
        uint32_t result = 0;
        for (size_t i = pos; mask && i < plan.steps.size(); ++i) {
            const Step &s = plan.steps[i];
            if (s.action == Action::Delay)
                continue;
            uint32_t bit = 1u << (i * 2);
            if ((mask & bit) && detail::match(frame, s))
                result |= bit;
            if ((mask & (bit * 2)) && !s.alternate.empty() && detail::match(frame, s, true))
                result |= bit * 2;
            mask &= ~(bit * 3);
        }
        return result;
    }
    Choice choose() const {
        // Only optional steps can be bypassed by a prompt already belonging
        // to the next step. A mandatory step or a delay is a hard boundary.
        for (size_t i = pos; i < plan.steps.size(); ++i) {
            auto &s = plan.steps[i];
            if (s.action == Action::Delay)
                break;
            uint32_t bit = 1u << (i * 2);
            if (!s.alternate.empty() && !(stale & (bit * 2))) {
                auto match = detail::match(frame, s, true);
                if (match)
                    return {i, true, match};
            }
            if (!(stale & bit)) {
                auto match = detail::match(frame, s);
                if (match)
                    return {i, false, match};
            }
            if (!s.optional)
                break;
        }
        return {};
    }

  public:
    // begin and tick are reader-thread operations. Pause/abort/status may be
    // called directly from the UI. User callbacks should not reenter Runner.
    void begin(Program program, bool verifiedPin, uint64_t now = detail::millis()) {
        std::lock_guard guard(lock);
        finish(State::Off);
        plan = std::move(program);
        pos = 0;
        pinned = verifiedPin;
        if (!plan.enabled)
            return;
        if (detail::problem(plan, true))
            return finish(State::Invalid);
        if (!pinned)
            for (auto &step : plan.steps)
                if (step.action == Action::Secret)
                    return finish(State::RequiresPin);
        phase = State::Waiting;
        stepAt = now;
        refresh = true;
    }
    bool active() const {
        std::lock_guard guard(lock);
        return running();
    }
    State state() const {
        std::lock_guard guard(lock);
        return phase;
    }
    bool paused() const { return state() == State::Paused; }
    void abort() {
        std::lock_guard guard(lock);
        if (running())
            finish(State::Aborted);
    }
    void togglePause(uint64_t now = detail::millis()) {
        std::lock_guard guard(lock);
        if (phase == State::Waiting) {
            phase = State::Paused;
            pausedAt = now;
            candidate = {};
        } else if (phase == State::Paused) {
            if (now - pausedAt >= 300000)
                return finish(State::Timeout);
            stepAt += now - pausedAt;
            phase = State::Waiting;
            refresh = true;
        }
    }
    std::wstring status() const {
        std::lock_guard guard(lock);
        switch (phase) {
        case State::Waiting:
            return std::wstring(plan.steps[pos].action == Action::Delay ? L"Login delay " : L"Login ") +
                   std::to_wstring(pos + 1) + L"/" + std::to_wstring(plan.steps.size());
        case State::Paused:
            return L"Login paused";
        case State::Done:
            return L"Login script finished";
        case State::Aborted:
            return L"Login stopped";
        case State::Timeout:
            return L"Login timed out";
        case State::Invalid:
            return L"Check login steps";
        case State::RequiresPin:
            return L"Login needs a saved SSH key";
        case State::NoCredential:
            return L"Check saved BBS password";
        default:
            return {};
        }
    }
    template <class Display, class Send, class Secret>
    void tick(Display &terminal, bool dirty, bool blocked, Send &&send, Secret &&credential,
              uint64_t now = detail::millis()) {
        std::lock_guard guard(lock);
        if (!running())
            return;
        if (blocked)
            return finish(State::Aborted);
        if (phase == State::Paused) {
            if (now - pausedAt >= 300000)
                finish(State::Timeout);
            return;
        }
        const auto &current = plan.steps[pos];
        if (current.action != Action::Delay &&
            now - stepAt >= 1000u * unsigned(current.timeout ? current.timeout : plan.timeout)) {
            if (current.optional)
                return enter(pos + 1, now);
            return finish(State::Timeout);
        }
        if (current.action == Action::Delay && now - stepAt >= uint64_t(current.delayMs))
            return enter(pos + 1, now);
        if (terminal.synchronized()) {
            candidate = {};
            refresh = true;
            return;
        }
        if (dirty || refresh) {
            terminal.snapshot(frame);
            refresh = false;
            if (stale)
                stale = seen(stale);
            auto next = choose();
            if (next != candidate) {
                candidate = next;
                matchedAt = now;
            }
        }
        if (!candidate.mark || now - matchedAt < uint64_t(settleMs + plan.steps[candidate.step].delayMs))
            return;
        // Re-read before taking any path, even if rendering consumed dirty.
        terminal.snapshot(frame);
        if (choose() != candidate) {
            candidate = {};
            refresh = true;
            return;
        }
        if (candidate.step != pos) {
            pos = candidate.step;
            stepAt = now;
        }
        const auto &step = plan.steps[pos];
        if (candidate.alternate && step.branch) {
            const size_t destination = step.branch < 0 ? plan.steps.size() : size_t(step.branch - 1);
            return enter(destination, now);
        }
        if (step.action == Action::Wait)
            return enter(pos + 1, now);
        if (step.action == Action::Secret) {
            if (!pinned)
                return finish(State::RequiresPin);
            detail::SecretLine input{credential()};
            const auto &value = input.source;
            if (value.empty() || value.size() >= input.line.size() ||
                std::any_of(value.begin(), value.end(), [](unsigned char c) { return c < 32 || c == 127; }))
                return finish(State::NoCredential);
            std::copy(value.begin(), value.end(), input.line.begin());
            input.line[value.size()] = '\r';
            send(std::string_view(input.line.data(), value.size() + 1));
        } else {
            std::string line(step.erase, '\b');
            line += step.value;
            if (step.action != Action::Key)
                line += '\r';
            send(std::string_view(line));
        }
        enter(pos + 1, now);
        if (running())
            stale = seen(~0u);
    }
};
} // namespace relay::login

#ifdef _WIN32
namespace relay {
inline const std::wstring &ini();
inline bool writeConfig(const wchar_t *, const std::wstring &, const wchar_t *);
namespace login {
namespace detail {
constexpr wchar_t section[] = L"LoginV1";
inline DATA_BLOB bind(std::wstring &key) {
    for (auto &c : key)
        if (c >= L'A' && c <= L'Z')
            c += 32;
    return {DWORD(key.size() * sizeof(wchar_t)), reinterpret_cast<BYTE *>(key.data())};
}
struct ProtectedBlob {
    DATA_BLOB data{};
    ~ProtectedBlob() {
        if (data.pbData) {
            SecureZeroMemory(data.pbData, data.cbData);
            LocalFree(data.pbData);
        }
    }
};
} // namespace detail
template <class Site> bool forget(const Site &board) {
    return board.valid() && writeConfig(detail::section, board.infoKey(), nullptr);
}
template <class Site> bool save(const Site &board, const Program &p) {
    if (!board.valid() || detail::problem(p, board.ssh))
        return false;
    if (p.steps.empty())
        return forget(board);
    auto packed = detail::encode(p);
    DATA_BLOB in{DWORD(packed.size()), reinterpret_cast<BYTE *>(packed.data())};
    auto key = board.infoKey();
    auto bind = detail::bind(key);
    detail::ProtectedBlob blob;
    BOOL ok = CryptProtectData(&in, L"Relay board prompts", &bind, nullptr, nullptr,
                               CRYPTPROTECT_UI_FORBIDDEN, &blob.data);
    detail::wipe(packed.data(), packed.size());
    if (!ok)
        return false;
    wchar_t buffer[4096]{};
    DWORD n = DWORD(std::size(buffer));
    return CryptBinaryToStringW(blob.data.pbData, blob.data.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
                                buffer, &n) &&
           writeConfig(detail::section, key, buffer);
}
template <class Site> Program load(const Site &board) {
    if (!board.valid() || ini().empty())
        return {};
    auto key = board.infoKey();
    auto bind = detail::bind(key);
    wchar_t buffer[4096]{};
    DWORD n = GetPrivateProfileStringW(detail::section, key.c_str(), L"", buffer, DWORD(std::size(buffer)),
                                       ini().c_str());
    if (!n || n >= std::size(buffer) - 1)
        return {};
    BYTE binary[3072]{};
    DWORD length = sizeof(binary);
    if (!CryptStringToBinaryW(buffer, n, CRYPT_STRING_BASE64, binary, &length, nullptr, nullptr))
        return {};
    DATA_BLOB encrypted{length, binary};
    detail::ProtectedBlob clear;
    if (!CryptUnprotectData(&encrypted, nullptr, &bind, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                            &clear.data))
        return {};
    auto data = std::string_view(reinterpret_cast<const char *>(clear.data.pbData), clear.data.cbData);
    return detail::decode(data, board.ssh).value_or(Program{});
}

namespace detail {
enum Control {
    Dialog = 740,
    Address,
    Enabled,
    Seconds,
    List,
    Add,
    Remove,
    Up,
    Down,
    Guest,
    Match,
    Type,
    Value,
    Erase,
    Note,
    EraseLabel,
    ValueLabel,
    Alternate,
    Destination,
    DelayMs,
    StepTimeout,
    Optional,
    MatchLabel,
    AlternateLabel,
    TimeoutLabel,
    DestinationLabel,
    Duplicate,
    DelayLabel,
    Heading
};
inline constexpr const wchar_t *actions[] = {L"Handle + Enter",
                                             L"Enter only",
                                             L"One menu key",
                                             L"Menu command + Enter",
                                             L"Saved BBS password + Enter",
                                             L"Wait for text without sending",
                                             L"Timed delay without sending"};
inline std::wstring widen(std::string_view s) { return {s.begin(), s.end()}; }
template <class Site> struct Editor {
    const Site &board;
    Program p;
    HWND d{};
    int selected = -1;
    bool updating = false;
    bool error(const wchar_t *message) {
        MessageBoxW(d, message, L"Login steps", MB_OK | MB_ICONWARNING);
        return false;
    }
    void set(int id, const std::wstring &text) { SetDlgItemTextW(d, id, text.c_str()); }
    void enable(int id, bool active) { EnableWindow(GetDlgItem(d, id), active); }
    void addChoice(int id, const std::wstring &label, int code, bool select) {
        auto index = SendDlgItemMessageW(d, id, CB_ADDSTRING, 0, (LPARAM)label.c_str());
        if (index < 0)
            return;
        SendDlgItemMessageW(d, id, CB_SETITEMDATA, index, code);
        if (select)
            SendDlgItemMessageW(d, id, CB_SETCURSEL, index, 0);
    }
    int choice(int id) {
        auto index = SendDlgItemMessageW(d, id, CB_GETCURSEL, 0, 0);
        return index < 0 ? -1 : int(SendDlgItemMessageW(d, id, CB_GETITEMDATA, index, 0));
    }
    void destinations(const Step &step) {
        SendDlgItemMessageW(d, Destination, CB_RESETCONTENT, 0, 0);
        addChoice(Destination, L"Use the same response", 1, !step.branch);
        addChoice(Destination, L"Finish without sending", 0, step.branch == -1);
        for (int target = selected + 2; target <= int(p.steps.size()); ++target) {
            auto &next = p.steps[target - 1];
            std::wstring label = L"Go to step " + std::to_wstring(target) + L"   " +
                                 (next.action == Action::Delay ? L"Delay" : widen(next.prompt.substr(0, 18)));
            addChoice(Destination, label, target + 1, step.branch == target);
        }
    }
    void branchFields() {
        auto a = Action(choice(Type));
        bool active = selected >= 0 && a != Action::Secret && a != Action::Delay &&
                      GetWindowTextLengthW(GetDlgItem(d, Alternate)) != 0;
        enable(Destination, active);
        enable(DestinationLabel, active);
        if (!active)
            SendDlgItemMessageW(d, Destination, CB_SETCURSEL, 0, 0);
    }
    void actionFields(bool changed = false) {
        auto a = Action(choice(Type));
        bool step = selected >= 0;
        bool input = step && (a == Action::Handle || a == Action::Key || a == Action::Command);
        bool clear = step && a == Action::Handle;
        bool prompt = step && a != Action::Delay;
        bool flexible = prompt && a != Action::Secret;
        for (int id : {Value, ValueLabel})
            enable(id, input);
        for (int id : {Erase, EraseLabel})
            enable(id, clear);
        for (int id : {Match, MatchLabel, StepTimeout, TimeoutLabel})
            enable(id, prompt);
        for (int id : {Alternate, AlternateLabel, Optional})
            enable(id, flexible);
        for (int id : {Type, DelayMs, DelayLabel})
            enable(id, step);
        if (!input)
            set(Value, L"");
        if (!clear)
            set(Erase, L"0");
        if (!prompt) {
            set(Match, L"");
            set(StepTimeout, L"0");
            if (step && changed && !GetDlgItemInt(d, DelayMs, nullptr, FALSE))
                set(DelayMs, L"500");
        }
        if (!flexible) {
            set(Alternate, L"");
            CheckDlgButton(d, Optional, BST_UNCHECKED);
        }
        branchFields();
        set(DelayLabel, a == Action::Delay ? L"Duration in ms (1-10000)" : L"Extra delay in ms (0-10000)");
        if (!step)
            set(Note, L"Add a step to start, or choose Guest example. Keep passwords out of public input.");
        else if (a == Action::Secret)
            set(Note, L"Match the entire password prompt. Requires verified SSH and separate permission to "
                      L"send the saved BBS password.");
        else if (a == Action::Handle)
            set(Note, L"Enter a public name such as guest. Use backspaces only when the board echoes a "
                      L"cursor report at the prompt.");
        else if (a == Action::Key)
            set(Note, L"Type a single printable ASCII key. A single space sends Space. The extra delay "
                      L"requires a stable prompt.");
        else if (a == Action::Wait)
            set(Note, L"Wait until the prompt is stable, then continue without sending. A branch goes "
                      L"directly to its target without replying.");
        else if (a == Action::Delay)
            set(Note, L"Pause for the specified duration. The next step reads the current screen. This delay "
                      L"never sends a key.");
        else
            set(Note, L"Only use public commands. Jumping to another step skips this response and waits for "
                      L"that step's own prompt.");
    }
    void redraw(int index) {
        updating = true;
        selected = index;
        SendDlgItemMessageW(d, List, LB_RESETCONTENT, 0, 0);
        int n = 0;
        for (const auto &s : p.steps) {
            std::wstring row = std::to_wstring(++n) + L"   ";
            if (s.optional)
                row += L"?  ";
            if (s.action == Action::Delay)
                row += L"Delay " + std::to_wstring(s.delayMs) + L" ms";
            else {
                if (s.branch)
                    row += s.branch < 0 ? L"[end] " : L"[to " + std::to_wstring(s.branch) + L"] ";
                else if (!s.alternate.empty())
                    row += L"[or] ";
                row += s.prompt.empty() ? L"(new prompt)" : widen(s.prompt);
            }
            SendDlgItemMessageW(d, List, LB_ADDSTRING, 0, (LPARAM)row.c_str());
        }
        SendDlgItemMessageW(d, List, LB_SETCURSEL, selected, 0);
        set(Heading, index < 0 ? L"Step details"
                               : L"Step " + std::to_wstring(index + 1) + L" of " + std::to_wstring(n));
        enable(Remove, index >= 0);
        enable(Up, index > 0);
        enable(Down, index >= 0 && index + 1 < n);
        enable(Add, n < maxSteps);
        const Step step = index >= 0 ? p.steps[index] : Step{};
        enable(Duplicate, index >= 0 && n < maxSteps && step.action != Action::Secret);
        set(Match, widen(step.prompt));
        set(Alternate, widen(step.alternate));
        set(Value, widen(step.value));
        SendDlgItemMessageW(d, Type, CB_RESETCONTENT, 0, 0);
        for (int code = 0; code < int(std::size(actions)); ++code) {
            if (code == int(Action::Secret) && !board.ssh)
                continue;
            addChoice(Type, actions[code], code, code == int(step.action));
        }
        destinations(step);
        SetDlgItemInt(d, Erase, step.erase, FALSE);
        SetDlgItemInt(d, DelayMs, step.delayMs, FALSE);
        SetDlgItemInt(d, StepTimeout, step.timeout, FALSE);
        CheckDlgButton(d, Optional, step.optional ? BST_CHECKED : BST_UNCHECKED);
        actionFields();
        updating = false;
    }
    bool input(int id, std::string &dest) {
        wchar_t text[128]{};
        int n = GetDlgItemTextW(d, id, text, 128);
        for (int i = 0; i < n; ++i)
            if (text[i] < 32 || text[i] > 126)
                return error(L"Use printable ASCII characters in prompts and responses.");
        dest.assign(text, text + n);
        return true;
    }
    int number(int id) {
        BOOL ok = FALSE;
        int value = int(GetDlgItemInt(d, id, &ok, FALSE));
        return ok ? value : -1;
    }
    bool commit() {
        if (selected < 0)
            return true;
        Step next;
        next.action = Action(choice(Type));
        if (!input(Match, next.prompt) || !input(Alternate, next.alternate) || !input(Value, next.value))
            return false;
        next.erase = number(Erase);
        next.timeout = number(StepTimeout);
        next.delayMs = number(DelayMs);
        next.optional = IsDlgButtonChecked(d, Optional) == BST_CHECKED;
        next.branch = choice(Destination) - 1;
        if (auto why = problem(next, board.ssh))
            return error(why);
        p.steps[selected] = std::move(next);
        return true;
    }
    void init() {
        set(Address, board.display());
        CheckDlgButton(d, Enabled, p.enabled ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemInt(d, Seconds, p.timeout, FALSE);
        for (int id : {Match, Alternate})
            SendDlgItemMessageW(d, id, EM_SETLIMITTEXT, 64, 0);
        for (int id : {Seconds, StepTimeout})
            SendDlgItemMessageW(d, id, EM_SETLIMITTEXT, 3, 0);
        SendDlgItemMessageW(d, Value, EM_SETLIMITTEXT, 32, 0);
        SendDlgItemMessageW(d, Erase, EM_SETLIMITTEXT, 2, 0);
        SendDlgItemMessageW(d, DelayMs, EM_SETLIMITTEXT, 5, 0);
        redraw(p.steps.empty() ? -1 : 0);
    }
    void command(int id, int event) {
        if (updating)
            return;
        if (id == IDCANCEL) {
            EndDialog(d, IDCANCEL);
            return;
        }
        if (id == IDOK) {
            if (!commit())
                return;
            p.enabled = IsDlgButtonChecked(d, Enabled) == BST_CHECKED;
            p.timeout = number(Seconds);
            if (auto why = problem(p, board.ssh)) {
                error(why);
                return;
            }
            if (!save(board, p)) {
                error(L"Could not protect and save the login sequence under this Windows account.");
                return;
            }
            EndDialog(d, IDOK);
        } else if (id == List && event == LBN_SELCHANGE) {
            int pos = int(SendDlgItemMessageW(d, List, LB_GETCURSEL, 0, 0));
            if (pos >= 0 && pos < int(p.steps.size()) && pos != selected) {
                if (commit())
                    redraw(pos);
                else
                    SendDlgItemMessageW(d, List, LB_SETCURSEL, selected, 0);
            }
        } else if (id == Type && event == CBN_SELCHANGE) {
            actionFields(true);
            enable(Duplicate,
                   selected >= 0 && p.steps.size() < maxSteps && Action(choice(Type)) != Action::Secret);
        } else if (id == Alternate && event == EN_CHANGE)
            branchFields();
        else if (id == Guest) {
            if (!p.steps.empty() && MessageBoxW(d, L"Replace these steps with a guest login example?",
                                                L"Guest example", MB_YESNO | MB_DEFBUTTON2) != IDYES)
                return;
            p.steps = guest().steps;
            redraw(0);
            SetFocus(GetDlgItem(d, Match));
        } else if ((id == Add || id == Duplicate) && p.steps.size() < maxSteps && commit()) {
            if (id == Duplicate) {
                if (selected < 0 || p.steps[selected].action == Action::Secret)
                    return;
                Step copy = p.steps[selected];
                for (auto &s : p.steps)
                    if (s.branch > selected + 1)
                        ++s.branch;
                if (copy.branch > selected + 1)
                    ++copy.branch;
                p.steps.insert(p.steps.begin() + selected + 1, std::move(copy));
                redraw(selected + 1);
            } else {
                p.steps.emplace_back();
                redraw(int(p.steps.size()) - 1);
            }
            SetFocus(GetDlgItem(d, IsWindowEnabled(GetDlgItem(d, Match)) ? Match : DelayMs));
        } else if (id == Remove && selected >= 0) {
            if (!removeStep(p, selected)) {
                error(L"Another step jumps here. Change its destination before removing this step.");
                return;
            }
            if (p.steps.empty())
                CheckDlgButton(d, Enabled, BST_UNCHECKED);
            redraw(std::min(selected, int(p.steps.size()) - 1));
        } else if ((id == Up || id == Down) && selected >= 0) {
            int to = selected + (id == Up ? -1 : 1);
            if (to >= 0 && to < int(p.steps.size()) && commit()) {
                if (!moveStep(p, selected, to)) {
                    error(L"This move would create a backward jump. Change the branch destination first.");
                    return;
                }
                redraw(to);
            }
        }
    }
    static INT_PTR CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
        if (msg == WM_INITDIALOG) {
            SetWindowLongPtrW(h, DWLP_USER, l);
            auto &self = *reinterpret_cast<Editor *>(l);
            self.d = h;
            self.init();
            return TRUE;
        }
        if (msg != WM_COMMAND)
            return FALSE;
        auto *self = reinterpret_cast<Editor *>(GetWindowLongPtrW(h, DWLP_USER));
        if (self)
            self->command(LOWORD(w), HIWORD(w));
        return TRUE;
    }
};
} // namespace detail
template <class Site> bool edit(HWND parent, const Site &board) {
    if (!board.valid()) {
        MessageBoxW(parent, L"Choose a valid board address first.", L"Login steps", MB_ICONINFORMATION);
        return false;
    }
    detail::Editor<Site> editor{board, load(board)};
    return DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(detail::Dialog), parent,
                           detail::Editor<Site>::proc, (LPARAM)&editor) == IDOK;
}
} // namespace login
} // namespace relay
#endif
