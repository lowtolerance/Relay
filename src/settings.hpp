#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>
#ifdef _WIN32
#include "config.hpp"
#endif

namespace relay::settings {
inline constexpr std::array<int, 4> durations{110, 180, 260, 360};
struct Profile {
    int theme = 0, accent = 0, motion = 1, duration = 180;
    bool skyline = true;
    int custom = -1;

    bool operator==(const Profile &) const = default;
    bool valid() const {
        return theme >= 0 && theme < 6 && accent >= 0 && accent <= (custom >= 0 ? 8 : 7) &&
               motion >= 0 && motion <= 2 && custom >= -1 && custom <= 0xffffff &&
               std::find(durations.begin(), durations.end(), duration) != durations.end();
    }
    std::wstring encode() const {
        return L"1 " + std::to_wstring(theme) + L" " + std::to_wstring(accent) + L" " +
               std::to_wstring(motion) + L" " + std::to_wstring(duration) + L" " +
               std::to_wstring(skyline) + L" " + std::to_wstring(custom);
    }
    static Profile decode(const std::wstring &record, Profile fallback) {
        if (record.empty() || record.size() > 64)
            return fallback;
        Profile p;
        int version = 0, show = 0;
        std::wistringstream in(record);
        if (!(in >> version >> p.theme >> p.accent >> p.motion >> p.duration >> show >> p.custom) ||
            version != 1 || (show != 0 && show != 1) || !p.valid())
            return fallback;
        in >> std::ws;
        if (!in.eof())
            return fallback;
        p.skyline = show != 0;
        return p;
    }
};

inline Profile defaults() {
    Profile p;
#ifdef _WIN32
    BOOL animate = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0) && !animate)
        p.motion = 0;
#endif
    return p;
}
inline Profile load() {
#ifdef _WIN32
    return Profile::decode(readConfig(L"Workspace", L"Appearance"), defaults());
#else
    return defaults();
#endif
}
// Only used from Relay's UI thread. Each center can preview its own draft.
inline Profile &shared() {
    static Profile committed = load();
    return committed;
}
inline int parseColor(std::string_view code) {
    if (code.size() != 6)
        return -1;
    int rgb = 0;
    for (char c : code) {
        int d = (c >= '0' && c <= '9') ? c - '0'
                : (c >= 'A' && c <= 'F') ? c - 'A' + 10
                : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
        if (d < 0)
            return -1;
        rgb = (rgb << 4) | d;
    }
    return rgb;
}

enum class SaveResult { ok, conflict, failed };
struct Center {
    Profile seen = shared(), draft = seen;
    int row = 0;
    bool open = false, applied = false, editing = false;
    std::string code;

    bool stale() const { return seen != shared(); }
    bool dirty() const { return draft != seen; }
    void discard() {
        open = editing = applied = false;
        code.clear();
        seen = draft = shared();
        row = 0;
    }
    Profile current(bool preview) const {
        if (!preview || !open)
            return shared();
        auto p = draft;
        if (int rgb = parseColor(code); editing && rgb >= 0) {
            p.custom = rgb;
            p.accent = 8;
        }
        return p;
    }
    void move(int n) { row = std::clamp(row + std::clamp(n, -5, 5), 0, 4); }
    void change(int delta) {
        auto cycle = [delta](int old, int count) { return (old + count + delta % count) % count; };
        applied = false;
        switch (row) {
        case 0:
            draft.theme = cycle(draft.theme, 6);
            break;
        case 1:
            draft.accent = cycle(draft.accent, draft.custom >= 0 ? 9 : 8);
            break;
        case 2:
            draft.motion = cycle(draft.motion, 3);
            break;
        case 3: {
            int pos = int(std::find(durations.begin(), durations.end(), draft.duration) - durations.begin());
            draft.duration = durations[cycle(pos, int(durations.size()))];
            break;
        }
        case 4:
            draft.skyline = !draft.skyline;
            break;
        }
    }
    void choose(int id) {
        if (!open)
            return;
        if (editing) {
            if (id == 560 && parseColor(code) >= 0)
                draft = current(true);
            else if (id != 561)
                return;
            editing = false;
            code.clear();
            return;
        }
        applied = false;
        if (id >= 500 && id <= 504) {
            row = id - 500;
            change(1);
        } else if (id == 511) {
            row = 0;
            draft = defaults();
        } else if (id >= 520 && id < 526) {
            row = 0;
            draft.theme = id - 520;
        } else if (id >= 530 && id < 538) {
            row = 1;
            draft.accent = id - 530;
        } else if (id == 538) {
            row = 1;
            code.clear();
            editing = true;
        } else if (id >= 540 && id < 543) {
            row = 2;
            draft.motion = id - 540;
        } else if (id >= 550 && id < 554) {
            row = 3;
            draft.duration = durations[id - 550];
        }
    }
    void digit(int value) {
        if (editing && code.size() < 6 && value >= 0 && value < 16)
            code += "0123456789ABCDEF"[value];
    }
    SaveResult save() {
        if (!open || editing || !draft.valid())
            return SaveResult::failed;
        if (stale() && dirty())
            return SaveResult::conflict;
        if (!dirty())
            draft = shared();
#ifdef _WIN32
        if (load() != shared())
            return SaveResult::conflict;
        if (!writeConfig(L"Workspace", L"Appearance", draft.encode().c_str()))
            return SaveResult::failed;
#endif
        shared() = seen = draft;
        applied = true;
        return SaveResult::ok;
    }
    std::string json(bool preview) {
        if (!preview) {
            if (open || stale())
                discard();
        } else if (!open) {
#ifdef _WIN32
            shared() = load();
#endif
            discard();
            open = true;
        } else if (!dirty() && !editing && stale()) {
            draft = seen = shared();
            applied = false;
        }
        const auto p = current(preview);
        std::string json;
        auto add = [&](const char *key, int value) {
            json += std::string(",\"") + key + "\":" + std::to_string(value);
        };
        add("theme", p.theme);
        add("accent", p.accent);
        add("custom", p.custom);
        add("motion", p.motion);
        add("duration", p.duration);
        add("skyline", p.skyline);
        if (preview) {
            add("setting", row);
            add("modified", dirty());
            add("applied", applied);
            if (editing)
                json += ",\"hexInput\":\"" + code + "\"";
        }
        return json;
    }
};
} // namespace relay::settings
