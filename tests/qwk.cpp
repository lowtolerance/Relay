// Include with RELAY_QWK_FIXTURE_ONLY for a private, in-memory integration packet.
#include "../src/inbox.hpp"
#include <iostream>
#include <stdexcept>

namespace relay_qwk_test {
using std::string;
using std::string_view;
inline void check(bool condition, const char *reason) {
    if (!condition)
        throw std::runtime_error(reason);
}
inline string u16(unsigned n) {
    return {char(n), char(n >> 8)};
}
inline string u32(unsigned n) {
    return u16(n) + u16(n >> 16);
}
inline string deflated(const string &src) {
    z_stream z{};
    check(deflateInit2(&z, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK,
          "deflate initialization");
    string compressed(deflateBound(&z, src.size()), 0);
    z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(src.data()));
    z.avail_in = uInt(src.size());
    z.next_out = reinterpret_cast<Bytef *>(compressed.data());
    z.avail_out = uInt(compressed.size());
    int rc = deflate(&z, Z_FINISH);
    deflateEnd(&z);
    check(rc == Z_STREAM_END, "deflate");
    compressed.resize(z.total_out);
    return compressed;
}
struct Zip {
    string entries, central;
    unsigned count = 0;
    void add(const string &name, const string &src, bool compress = false, int descriptor = 0) {
        auto data = compress ? deflated(src) : src;
        auto sum = crc32(0, reinterpret_cast<const Bytef *>(src.data()), uInt(src.size()));
        auto props = u32(sum) + u32(unsigned(data.size())) + u32(unsigned(src.size()));
        auto header = u16(20) + u16(descriptor ? 8 : 0) + u16(compress ? 8 : 0) + u32(0);
        auto lengths = u16(unsigned(name.size())) + u16(0);
        central += u32(0x02014b50) + u16(20) + header + props + lengths + string(10, 0) +
                   u32(unsigned(entries.size())) + name;
        entries += u32(0x04034b50) + header + (descriptor ? string(12, 0) : props) + lengths + name + data;
        if (descriptor)
            entries += (descriptor == 2 ? u32(0x08074b50) : string{}) + props;
        ++count;
    }
    string finish(const string &comment = {}) const {
        return entries + central + u32(0x06054b50) + u32(0) + u16(count) + u16(count) +
               u32(unsigned(central.size())) + u32(unsigned(entries.size())) + u16(unsigned(comment.size())) +
               comment;
    }
};
inline string control() {
    return "Northstar BBS\r\nHarbor "
           "City\r\n\r\nSTAFF\r\n0,NORTH\r\n12-30-2026,19:45:00\r\nGUEST\r\n\r\n0\r\n6\r\n2\r\n"
           "0\r\nMail\r\n12\r\nThe Commons\r\n301\r\nANSI Studio\r\nHELLO\r\nNEWS\r\nBYE\r\n";
}
inline string base() {
    string first = "Produced with Relay QWK test tools";
    first.resize(128, ' ');
    return first;
}
inline string post(int id, int conference, int reply, string from, string to, string subject, string body,
                   char flags = ' ') {
    auto field = [](string input, int n) {
        input.resize(n, ' ');
        return input;
    };
    for (auto &c : body)
        if (c == '\n')
            c = char(227);
    body.resize(128 * ((body.size() + 127) / 128), ' ');
    string head = string(1, flags) + field(std::to_string(id), 7) + "12-30-26" + "19:45" + field(to, 25) +
                  field(from, 25) + field(subject, 25) + string(12, ' ') + field(std::to_string(reply), 8) +
                  field(std::to_string(body.size() / 128 + 1), 6) + char(225) + u16(conference) + u16(id) +
                  " ";
    check(head.size() == 128, "test record size");
    return head + body;
}
inline string messages() {
    return base() +
           post(407, 12, 0, "MARA", "ALL", "After the last call",
                "Who else keeps an offline packet for the train ride home?\n\n"
                "The last ferry leaves at midnight. I save up a week of messages and "
                "read them on the upper deck while the radio towers disappear behind the fog.\n\n"
                "See you on the next tide.\nMara") +
           post(81, 301, 0, "ORBIT", "ALL", "Sixteen colors at dusk",
                "Here is my whole palette for the pier.\n\n    "
                "\xb0\xb0\xb1\xb1\xb2\xb2\xdb\xdb\xb2\xb2\xb1\xb1\xb0\xb0\n"
                "I left the last row dark for the reflections.") +
           post(411, 12, 407, "REED", "MARA", "Re: After the last call",
                "I take the early train. I always start with the art conference.\n"
                "This week's skyline was worth the wait.") +
           post(8, 0, 0, "STAFF", "GUEST", "Welcome aboard",
                "This is a sample private message. Open another packet whenever you like.", '+') +
           post(84, 301, 81, "CAF\x90", "ORBIT", "Re: Sixteen colors",
                "The blocks read like light on water. Can you post a night version too?") +
           post(418, 12, 411, "MARA", "REED", "Re: After the last call",
                "I saw that skyline! The antenna in the corner is our local station.");
}
inline string bundle(const string &mail, const string &meta = control()) {
    Zip z;
    z.add("control.dat", meta);
    z.add("MESSAGES.DAT", mail, true, 2);
    return z.finish();
}
} // namespace relay_qwk_test
inline std::string qwkFixture() {
    return relay_qwk_test::bundle(relay_qwk_test::messages());
}

#ifndef RELAY_QWK_FIXTURE_ONLY
static void inboxChecks() {
    using namespace relay::qwk;
    using relay_qwk_test::check;
    Inbox reader;
    reader.cycleArea(-1);
    reader.move(10);
    reader.thread(true);
    check(!reader.current() && reader.hits.empty() && reader.area() == L"All areas", "empty inbox");
    std::wstring error;
    check(parse(qwkFixture(), reader.packet, error), "inbox sample");
    reader.loaded = true;
    reader.refresh();
    check(reader.hits.size() == 6 && reader.current() && reader.current()->number == 407, "all areas");
    reader.move(4);
    reader.move(INT32_MAX);
    check(reader.cursor == 5, "clamp end");
    reader.move(INT32_MIN);
    check(reader.cursor == 0, "clamp start");
    reader.cycleArea(-1);
    check(reader.area() == L"ANSI Studio" && reader.hits.size() == 2, "reverse area wrap");
    reader.cycleArea(1);
    check(reader.area() == L"All areas", "forward area wrap");
    reader.cycleArea(1);
    check(reader.area() == L"Mail" && reader.current()->isPrivate, "private area");
    reader.cycleArea(1);
    check(reader.area() == L"The Commons" && reader.hits.size() == 3, "public area");
    reader.query = L"ferry";
    reader.refresh();
    check(reader.current() && reader.current()->number == 407 && reader.hits.size() == 1, "query filter");
    reader.reading = true;
    reader.scroll = 8;
    reader.thread(false);
    check(reader.query.empty() && reader.hits.size() == 3 && reader.reading && reader.scroll == 0 &&
              reader.current()->number == 411,
          "thread across search results");
    reader.move(1);
    reader.thread(true);
    check(reader.current()->number == 411 && reader.reading, "parent");
    reader.query = L"missing post";
    reader.refresh();
    reader.thread(false);
    reader.move(-10);
    check(!reader.current() && !reader.reading && reader.cursor == 0, "empty filter");
    reader.close();
    check(!reader.loaded && !reader.reading && reader.packet.messages.empty() && reader.query.empty() &&
              reader.hits.empty(),
          "close");
    using Rows = std::vector<std::wstring>;
    check(wrap(L"one two three", 7) == Rows{L"one two", L"three"}, "wrap words");
    check(wrap(L"  A\r\n\nB\n", 4) == Rows{L"  A", L"", L"B", L""}, "hard breaks");
    check(wrap(L"──█░", 2) == Rows{L"──", L"█░"} && wrap(L"ABC", 0) == Rows{L"A", L"B", L"C"}, "hard wrap");
    auto capped = wrap(std::wstring(100000, L'\n'), 20);
    check(capped.size() == 65536 && capped.back() == L"[Display limit]", "wrap cap");
    std::cout << "PASS QWK inbox filtering, movement, thread navigation and bounded wrapping\n";
}
static void runChecks() {
    using namespace relay_qwk_test;
    using namespace relay::qwk;
    Packet p;
    std::wstring error;
    auto read = [&](const string &data) {
        bool ok = parse(data, p, error);
        check(ok == error.empty(), "diagnostic");
        return ok;
    };
    auto fixture = qwkFixture();
    check(read(fixture), "valid packet");
    check(p.board == L"Northstar BBS" && p.user == L"GUEST" && p.messages.size() == 6 &&
              p.conferences.size() == 3,
          "control");
    auto &first = p.messages[0];
    check(first.number == 407 && first.conference == 12 && first.replyTo == 0 && first.date == L"12-30-26" &&
              first.time == L"19:45" && first.from == L"MARA" && first.to == L"ALL" &&
              first.subject == L"After the last call" && !first.isPrivate,
          "fields");
    check(first.body.find(L"home?\n\nThe last") != first.body.npos && first.body.ends_with(L"\nMara"),
          "body padding");
    check(p.messages[1].conference == 301 && p.area(301) == L"ANSI Studio" &&
              p.messages[1].body.find(L"░░▒▒▓▓██") != first.body.npos,
          "CP437");
    check(p.messages[3].isPrivate && p.messages[4].from == L"CAFÉ", "private and accents");
    check(p.search(L"FOG") == std::vector<int>{0} && p.search(L"café", 301) == std::vector<int>{4} &&
              p.search(L"", 12) == std::vector<int>{0, 2, 5} && p.search(L"mArA", 301).empty() &&
              p.search(L"guest").size() == 1,
          "search");
    check(p.parent(5) == 2 && p.parent(2) == 0 && p.parent(0) == -1 && p.parent(-1) == -1 &&
              p.nextInThread(0) == 2 && p.nextInThread(2) == 5 && p.nextInThread(5) == 0 &&
              p.nextInThread(3) == -1 && p.nextInThread(9999) == -1,
          "threads");
    std::cout
        << "PASS QWK six-message packet, conference filters, CP437, full-text search and reply navigation\n";
    for (size_t n = 0; n < fixture.size(); ++n)
        check(!read(fixture.substr(0, n)), "truncation");
    auto bad = fixture;
    bad[bad.find("Northstar")] = 'T';
    check(!read(bad) && error.find(L"checksum") != error.npos, "stored CRC");
    bad = fixture;
    bad[bad.find("MESSAGES.DAT") + 13] ^= char(0x44);
    check(!read(bad), "compressed CRC");
    auto cd = fixture.find(u32(0x02014b50));
    bad = fixture;
    bad.replace(cd + 24, 4, u32(0xffffffff));
    check(!read(bad), "expansion limit");
    bad = fixture;
    bad.replace(cd + 42, 4, u32(0xffffffff));
    check(!read(bad), "local seek");
    bad = fixture;
    bad.replace(cd + 8, 2, u16(1));
    check(!read(bad), "encrypted");
    bad = fixture;
    bad[30] = 'z';
    check(!read(bad), "header mismatch");
    bad = fixture;
    bad.replace(bad.find(u32(0x08074b50)) + 4, 4, u32(0));
    check(!read(bad), "descriptor");
    bad = fixture;
    bad.replace(bad.size() - 18, 2, u16(3));
    check(!read(bad), "multiple disks");
    Zip z;
    z.add("control.dat", control(), true, 1);
    z.add("messages.dat", messages());
    z.add("../untrusted/screen", "Ignored metadata");
    check(read(z.finish("zip comment")), "stored, unsigned descriptor and comment");
    z.add("Control.Dat", control());
    check(!read(z.finish()), "duplicate");
    Zip root;
    root.add("../CONTROL.DAT", control());
    root.add("MESSAGES.DAT", messages());
    check(!read(root.finish()), "member must be at root");
    check(!read(bundle(messages(), "incomplete\n")) && !read(bundle(messages().substr(1))),
          "truncated metadata and records");
    for (auto value : {"0     ", "-2    ", "1x    ", "999999", "      "}) {
        string mail = messages();
        mail.replace(128 + 116, 6, value);
        check(!read(bundle(mail)), "block count");
    }
    check(p.messages.size() == 6 && p.messages[0].number == 407, "failed open preserved old packet");
    std::cout
        << "PASS QWK stored and DEFLATE, descriptors, CRC, truncation, member names, size and block limits\n";
    auto hidden = post(3, 0, 0, "A", "B", "Removed", "discard");
    hidden[122] = char(226);
    auto protectedMail = post(4, 0, 3, "A", "B", "Protected", "discard");
    protectedMail[96] = '*';
    auto old = post(8, 12, 0, "\033[31mANSI\033[0m", "B", "ESC",
                    "\033]52;c;private\aHi\033[31m!\033[0m\n\n  OK\t.", '*');
    old[124] = ' ';
    check(read(bundle(base() + hidden + protectedMail + old)) && p.skipped == 2 && p.messages.size() == 1 &&
              p.messages[0].conference == 12 && p.messages[0].from == L"ANSI" &&
              p.messages[0].body == L"Hi!\n\n  OK ." && p.messages[0].isPrivate,
          "inert text");
    auto record = [](int id, int c, int ref) { return post(id, c, ref, "A", "B", "C", "D"); };
    check(read(bundle(base() + record(1, 12, 2) + record(2, 12, 1) + record(3, 42, 1) + record(4, 42, 4) +
                      record(9, 12, 0) + record(9, 12, 0) + record(10, 12, 9) + record(5, 42, 0) +
                      record(6, 42, 5))),
          "unusual references");
    check(p.parent(p.parent(0)) == -1 && p.parent(p.parent(1)) == -1 && p.parent(2) == -1 &&
              p.parent(3) == -1 && p.parent(6) == -1 && p.parent(8) == 7 && p.area(42) == L"Area 42",
          "loops, duplicates, fallback");
    check(read(bundle(base())) && p.search().empty(), "empty packet");
    std::cout << "PASS QWK concealed and deleted entries, inert controls, old doors and cyclic reply data\n";
}
int main(int argc, char **argv) try {
    runChecks();
    inboxChecks();
    if (argc == 3 && std::string_view(argv[1]) == "--fixture") {
        auto file = std::filesystem::absolute(argv[2]).make_preferred();
        relay_qwk_test::check(!std::filesystem::exists(file), "fixture file exists");
        auto data = qwkFixture();
        std::ofstream out(file, std::ios::binary);
        out.write(data.data(), std::streamsize(data.size()));
        out.close();
        relay_qwk_test::check(bool(out), "fixture write");
        relay::qwk::Inbox box;
        std::wstring why;
        relay_qwk_test::check(box.open(file, why) && box.loaded && box.hits.size() == 6 && box.current(),
                              "local file read");
        relay_qwk_test::check(!box.open(file.parent_path(), why) && box.loaded && box.hits.size() == 6,
                              "failed open retains inbox");
        std::cout << "PASS QWK local fixture round trip\n";
    }
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL QWK " << e.what() << "\n";
    return 1;
}
#endif
