#pragma once
#include "taf_ui.hpp"
#include "calling.hpp"
#include "inbox.hpp"
#include "outbox.hpp"
#include "scene.hpp"
#include "art_browser.hpp"
#include "settings.hpp"
#include "discover.hpp"
#include "script.hpp"
#include <fstream>
#include <commdlg.h>
namespace relay::desk {
// A data-only bridge. JS_ParseJSON never parses message or script text as code.
inline std::string quote(std::wstring_view s) {
    std::string result = "\"";
    for (unsigned char c : bytes(s)) {
        if (c < ' ') {
            result += ' ';
            continue;
        }
        if (c == '\\' || c == '"')
            result += '\\';
        result += char(c);
    }
    return result + '"';
}
struct Workspace {
    std::vector<Board> saved;
    std::vector<discover::Entry> entries, matches;
    int filter = 0, sort = 0, cursor = 0, first = 0, page = 0, height = 1, scriptLine = 0, held = 0;
    bool searching = false, overlay = false, failed = false;
    std::wstring search, filename;
    qwk::Inbox mail;
    Outbox post;
    Scene scene;
    int drawnPage=-1;
    art::Browser arts;
    relay::settings::Center settings;
    std::optional<script::Program> program;
    std::vector<Region> regions;
    Frame review;
    int hit(int x, int y) const {
        for (auto it = regions.rbegin(); it != regions.rend(); ++it)
            if (x >= it->x && x < it->right && y >= it->y && y < it->bottom)
                return it->id;
        return 0;
    }
    std::wstring &query() { return page == 1 ? mail.query : page == 3 ? arts.query : search; }
    void refresh() {
        if(page==3){arts.refresh();return;}
        if (page == 1) {
            mail.refresh();
            return;
        }
        matches = discover::search(entries, search, discover::Filter(filter), discover::Sort(sort));
        cursor = 0;
    }
    void update(const Directory &d) {
        saved = d.boards;
        entries = discover::merge(saved);
        matches = discover::search(entries, search, discover::Filter(filter), discover::Sort(sort));
        cursor = std::clamp(cursor, 0, std::max(0, int(matches.size()) - 1));
    }
    Board target() const {
        if (unsigned(cursor) < matches.size())
            return matches[cursor].board<Board>(saved);
        Board b;
        b.host.clear();
        return b;
    }
    bool star() {
        auto b = target();
        if (!b.valid())
            return false;
        Directory fresh;
        if (matches[cursor].saved >= 0) {
            auto it = std::find_if(fresh.boards.begin(), fresh.boards.end(),
                                   [&](auto &a) { return a.infoKey() == b.infoKey(); });
            if (it == fresh.boards.end()) {
                update(fresh);
                return false;
            }
            b = *it;
        }
        b.favorite = !b.favorite;
        fresh.current = b;
        if (!fresh.remember())
            return false;
        update(fresh);
        for (int i = 0; i < int(matches.size()); ++i)
            if (matches[i].saved == 0) {
                cursor = i;
                break;
            }
        return true;
    }
    void move(int n) {
        if(page==3){arts.move(n);return;}
        if(page==4){settings.move(n);return;}
        if(page==1 && post.mode){if(post.composing())post.navigate(n);else post.move(n);return;}
        if (page == 1) {
            if (mail.reading)
                mail.scroll = std::max(0, mail.scroll + n);
            else
                mail.move(n);
        } else if (page == 2)
            scriptLine = std::max(0, scriptLine + n);
        else
            cursor = std::clamp(cursor + n, 0, std::max(0, int(matches.size()) - 1));
    }
    static std::filesystem::path browse(HWND owner, bool scripts) {
        wchar_t path[4096]{};
        OPENFILENAMEW f{sizeof(f)};
        f.hwndOwner = owner;
        f.lpstrFile = path;
        f.nMaxFile = std::size(path);
        f.lpstrFilter = scripts ? L"Relay menu scripts (*.relay)\0*.relay\0\0"
                                : L"QWK packets (*.qwk, *.zip)\0*.qwk;*.zip\0\0";
        f.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
        return GetOpenFileNameW(&f) ? path : L"";
    }
    bool loadScript(const std::filesystem::path &path, std::wstring &error) {
        error = L"Choose a readable local .relay file of up to 16 KiB.";
        if (!path.is_absolute() || path.native().starts_with(L"\\\\") ||
            path.native().find(L':', 2) != path.native().npos ||
            _wcsicmp(path.extension().c_str(), L".relay") ||
            GetDriveTypeW(path.root_path().c_str()) != DRIVE_FIXED)
            return false;
        auto attr = GetFileAttributesW(path.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES ||
            attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
            return false;
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return false;
        std::string source(script::maxSource + 1, '\0');
        in.read(source.data(), source.size());
        if (in.bad() || !in.eof() || in.gcount() > std::streamsize(script::maxSource))
            return false;
        source.resize(in.gcount());
        auto plan = script::parse(source, error);
        if (!plan)
            return false;
        program = std::move(plan);
        scriptLine = 0;
        filename = path.filename().wstring();
        return true;
    }
    std::string model(int width, int rows, bool live, const Board &board) {
        int top = !page && settings.current(false).skyline && rows >= 20 && width >= 40 ? std::min({8, rows / 4, width / 11}) : 0;
        int inset = width < 67 ? 1 : 2;
        height = std::max(1, rows - (page == 0 ? (top ? top : 1) + 7 : page == 1 && !mail.reading ? 8 : 9));
        const bool preview = page == 1 && !mail.reading && rows >= 24 && width >= 65;
        if (preview)
            height -= 7;
        std::string data = "{\"w\":" + std::to_string(width);
        auto number = [&](std::string key, int v) { data += ",\"" + key + "\":" + std::to_string(v); };
        auto field = [&](std::string key, std::wstring_view v) { data += ",\"" + key + "\":" + quote(v); };
        number("H", rows);
        number("top", top);
        number("page", page);
        data += settings.json(page==4);
        number("live", live);
        number("overlay", overlay);
        number("searching", searching);
        field("query", query());
        auto items = [&](int total, int index, auto row) {
            number("total", total);
            number("index", index);
            first = std::clamp(index - height / 2, 0, std::max(0, total - height));
            number("current", index - first);
            data += ",\"items\":[";
            for (int i = first; i < std::min(total, first + height); i++) {
                if (i > first)
                    data += ",";
                data += row(i);
            }
            data += "]";
        };
        auto lines = [&](std::wstring_view body, int &offset) {
            auto wrapped = qwk::wrap(body, std::max(1, width - 2 * inset - 1));
            offset = std::clamp(offset, 0, std::max(0, int(wrapped.size()) - height));
            data += ",\"lines\":[";
            for (int i = offset; i < std::min(int(wrapped.size()), offset + height); ++i) {
                if (i > offset)
                    data += ",";
                data += quote(wrapped[i]);
            }
            data += "]";
        };
        if(page==3){
            arts.model(data,width,rows,height,quote);
        } else if(page==4){
            // The center provided its model above.
        } else if (page == 0) {
            number("filter", filter);
            number("sort", sort);
            items(int(matches.size()), cursor, [&](int i) {
                auto &e = matches[i];
                return "[" + quote(e.name) + "," + quote(e.group) + "," + quote(e.transport()) + "," +
                       (e.favorite ? "1]" : "0]");
            });
            if (!matches.empty()) {
                auto &e = matches[cursor];
                auto b = target();
                field("address", b.display());
                field("title", e.name);
                field("about", e.description);
                field("profile", wide(b.term()) + (b.grid ? L"   Fixed grid" : L"   Fit window"));
                number("saved", e.saved >= 0);
                number("star", e.favorite);
                auto s = calling::Stats(b);
                field("stats", s.calls ? std::to_wstring(s.calls) + L" calls   " + s.date : L"No calls yet");
            }
        } else if (page == 1) {
            number("loaded", mail.loaded);
            number("reading", mail.reading);
            post.model(data,width-2*inset,rows,quote);
            if(post.mode)return data+"}";
            if (mail.reading && mail.current()) {
                const auto &m = *mail.current();
                field("title", (m.isPrivate ? L"[Private] " : L"") + m.subject);
                field("from", m.from);
                field("to", m.to);
                field("date", m.date + L" " + m.time);
                field("area", mail.packet.area(m.conference));
                lines(m.body, mail.scroll);
            } else {
                field("title", mail.packet.board);
                field("area", mail.area());
                if (preview && mail.current()) {
                    const auto &selected = *mail.current();
                    field("route", selected.from + L"  →  " + selected.to + L"    /    " +
                                       mail.packet.area(selected.conference));
                    field("excerpt", selected.isPrivate ? L"Private message. Open to read." :
                          selected.body.substr(0, size_t(width) * 4));
                }
                items(int(mail.hits.size()), mail.cursor, [&](int i) {
                    auto &m = mail.packet.messages[mail.hits[i]];
                    return "[" + quote((m.isPrivate ? L"* " : L"") + m.subject) + "," + quote(m.from) + "," +
                           quote(m.date) + "]";
                });
            }
        } else {
            number("loaded", !!program);
            if (live)
                field("address", board.display());
            if (program) {
                field("title", filename);
                field("stats", std::to_wstring(program->size()) + L" instructions   /   " +
                                   std::to_wstring(program->sends()) + L" sends   /   " +
                                   std::to_wstring(program->bytes()) + L" bytes max");
                lines(program->preview(), scriptLine);
            } else {
                field("stats", L"Only load scripts you trust.");
                lines(L"Open a .relay menu script to review its steps.\n\nA script can wait for a prompt, "
                      L"follow a branch and type commands on your behalf.\n\nUse public menu commands only. "
                      L"Never put passwords in a script.\n\nF9 runs after confirmation during a call. Esc "
                      L"stops a running script.",
                      scriptLine);
            }
        }
        return data + "}";
    }
    static Engine& engine(){
        static thread_local Engine js{std::string(resource(ID_WORKSPACE))};
        return js;
    }
    bool render(Frame &frame, int cols, int rows, uint64_t generation, bool live, const Board &board) {
        try {
            // Each message loop has one view runtime, shared only by local panels.
            engine().draw(model(cols, rows, live, board), frame, regions, generation);
            if(page==3)arts.attach(frame);
            failed = false;
            return true;
        } catch (const std::exception &e) {
            OutputDebugStringA(e.what());
            regions.clear();
            failed = true;
            return false;
        }
    }
};
} // namespace relay::desk
