// Build with C++20 and zlib. This exercises a synthetic packet and isolated
// local files only. With --sample, keep one fictional NORTH.REP for inspection.
#define RELAY_QWK_FIXTURE_ONLY
#include "qwk.cpp"
#include "../src/replies.hpp"
#include <chrono>
#include <iterator>

namespace fs = std::filesystem;
using relay_qwk_test::check;
using std::string;
using std::string_view;
using namespace relay::qwk;

static string readFile(const fs::path &file) {
    std::ifstream f(file, std::ios::binary);
    return string(std::istreambuf_iterator<char>(f), {});
}

// Inspect the ZIP structures independently. No calls into Relay's ZIP
// parsing code and no reads through the writer's helpers.
static string inspect(string_view zip) {
    auto word = [zip](size_t at) { return uint8_t(zip.at(at)) | unsigned(uint8_t(zip.at(at + 1))) << 8; };
    auto dword = [&](size_t at) { return word(at) | word(at + 2) << 16; };
    check(zip.size() > 100 && zip.substr(0, 4) == "PK\003\004", "local ZIP signature");
    const size_t end = zip.size() - 22;
    const size_t directory = dword(end + 16);
    check(dword(end) == 0x06054b50 && word(end + 8) == 1 && word(end + 10) == 1 && !word(end + 20) &&
              end == directory + dword(end + 12),
          "ZIP end");
    check(dword(directory) == 0x02014b50 && word(directory + 28) == 9 && !word(directory + 30) &&
              !dword(directory + 42) && zip.substr(directory + 46, 9) == "NORTH.MSG" && directory + 55 == end,
          "directory member");
    check(!word(6) && !word(8) && word(26) == 9 && !word(28) && zip.substr(30, 9) == "NORTH.MSG" &&
              zip.substr(4, 26) == zip.substr(directory + 6, 26),
          "ZIP flags, local and central headers");
    const auto msg = zip.substr(39, directory - 39);
    check(dword(18) == msg.size() && dword(22) == msg.size() &&
              dword(14) == crc32(0, reinterpret_cast<const Bytef *>(msg.data()), uInt(msg.size())),
          "member byte count and CRC");
    check(msg.size() == 8 * 128 && msg.substr(0, 128) == "NORTH" + string(123, ' '), "board ID");
    auto record = [msg](size_t i) { return msg.substr(i * 128, 128); };
    auto a = record(1);
    check(a.substr(0, 8) == " 12     " && a[10] == '-' && a[13] == '-' && a[18] == ':' &&
              a.substr(21, 25) == "MARA" + string(21, ' ') && a.substr(46, 25) == "GUEST" + string(20, ' ') &&
              a.substr(71, 25) == "Re: After the last call  " && a.substr(96, 12) == string(12, ' ') &&
              a.substr(108, 14) == "407     2     " && a.substr(122, 6) == string("\xe1\x0c\0\1\0 ", 6),
          "record one headers");
    auto body = string("Caf\x82\xe3") + "Second line\xe3\xe3\xdb\xe3";
    body.resize(128, ' ');
    check(record(2) == body, "Latin CP437, line endings, graphics and padding");
    auto b = record(3);
    check(b.substr(0, 8) == " 301    " && b.substr(21, 4) == "CAF\x90" &&
              b.substr(108, 14) == "84      3     " && b.substr(122, 6) == string("\xe1\x2d\x01\2\0 ", 6) &&
              record(4) == string(128, 'A') && record(5) == string(1, char(227)) + string(127, ' '),
          "two-byte conference, lowercase input, extended recipient, exact end-of-block LF");
    auto c = record(6);
    check(c.substr(0, 8) == "*0      " && c.substr(21, 5) == "STAFF" &&
              c.substr(108, 14) == "8       2     " && c.substr(122, 6) == string("\xe1\0\0\3\0 ", 6) &&
              record(7) == string("Private\xe3") + string(120, ' '),
          "private reply and single final newline");
    return string(msg);
}

int main(int argc, char **argv) try {
    using namespace relay_qwk_test;
    auto scratch =
        fs::current_path() /
        ("relay-rep-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(scratch), "create isolated directory");
    struct Clean {
        fs::path root;
        ~Clean() {
            std::error_code ec;
            fs::remove_all(root, ec);
        }
    } clean{scratch};
    auto path = scratch / "NORTH.REP";
    Packet p;
    std::wstring e;
    ReplyQueue q;
    ReplyDraft d;
    check(parse(qwkFixture(), p, e) && p.id == L"NORTH" && p.user == L"GUEST", "load sample");
    check(!q.save(p, path, e) && !fs::exists(path), "no empty packets");
    check(q.begin(p, p.messages[0], d, e) && d.from == L"GUEST" && d.to == L"MARA" &&
              d.subject == L"Re: After the last call" && d.conference == 12 && d.replyTo == 407 &&
              !d.isPrivate && d.body.empty(),
          "prefill from packet");
    check(!q.queue(p, d, e), "no empty replies");
    for (auto body : {L" ", L"\n\n", L"a\u03c0", L"\x1b[2J", L"text\t", L"\U0001F44D"}) {
        d.body = body;
        check(!q.queue(p, d, e) && !e.empty() && q.empty(), "reject ambiguous CP437 or empty body");
    }
    d.body.assign(8193, L'A');
    check(!q.queue(p, d, e), "body bound");
    d.body = L"Valid";
    for (auto subject : {L"", L"\n", L"Robot\r", L"01234567890123456789012345", L"\u20ac"}) {
        auto bad = d;
        bad.subject = subject;
        check(!q.queue(p, bad, e) && q.empty(), "invalid subject");
    }
    auto altered = d;
    altered.to = L"ELSEWHERE";
    check(!q.queue(p, altered, e), "recipient pinned");
    altered = d;
    altered.conference = 301;
    check(!q.queue(p, altered, e), "conference pinned");
    altered = d;
    altered.from = L"OTHER";
    check(!q.queue(p, altered, e), "sender pinned");
    altered = d;
    altered.replyTo = 418;
    check(!q.queue(p, altered, e), "parent pinned");
    check(q.queue(p, d, e) && q.size() == 1, "add first reply");
    d.body = L"Café\r\nSecond line\n\n█";
    check(q.replace(0, p, d, e) && q.at(0).body == d.body, "edit first reply");
    check(!q.replace(1, p, d, e), "invalid index");
    d.body.clear();
    check(!q.replace(0, p, d, e) && !q.at(0).body.empty(), "failed edit preserves text");
    check(q.begin(p, p.messages[4], d, e) && d.subject == L"Re: Sixteen colors", "avoid duplicate prefix");
    d.body.assign(128, L'A');
    check(q.queue(p, d, e), "second response");
    check(q.begin(p, p.messages[3], d, e) && d.isPrivate, "retain private status");
    d.body = L"Private\n";
    d.isPrivate = false;
    check(!q.queue(p, d, e) && !q.replace(0, p, d, e), "no downgrade");
    d.isPrivate = true;
    check(q.queue(p, d, e) && q.size() == 3, "private response");
    Packet other;
    other = p;
    other.id = L"OTHER";
    check(!q.save(other, path, e) && !fs::exists(path), "refuse to relabel packet");
    check(parse(qwkFixture(), other, e) && !q.queue(other, d, e) && !q.save(other, path, e) &&
              !fs::exists(path),
          "reject another packet, same board");
    check(!q.save(p, "NORTH.REP", e) && !q.save(p, scratch / "WRONG.ZIP", e) &&
              !q.save(p, scratch / ".." / "BAD.REP", e),
          "reject path, type or traversal");
#ifndef _WIN32
    fs::create_directory_symlink(scratch, scratch / "linked");
    check(!q.save(p, scratch / "linked" / "NORTH.REP", e), "reject symlinked output folder");
#else
    check(!q.save(p, scratch / L"CON.rep", e) && !q.save(p, scratch / L"file:alt.rep", e),
          "reject device and ADS");
#endif
    check(q.save(p, path, e) && q.size() == 3 && e.empty(), "write archive");
    auto zip = readFile(path);
    auto msg = inspect(zip);
    check(!q.save(p, path, e) && !e.empty() && readFile(path) == zip && q.size() == 3,
          "never replace an existing archive, keep queue");
    check(parse(bundle(msg), other, e) && other.messages.size() == 3 &&
              other.messages[0].body == L"Café\nSecond line\n\n█" && other.messages[1].conference == 301 &&
              other.messages[1].replyTo == 84 && other.messages[2].isPrivate,
          "QWK records decode");
    if (argc == 2 && std::string_view(argv[1]) == "--sample")
        check(q.save(p, fs::current_path() / "NORTH.REP", e), "sample filename occupied");
    std::cout << "PASS REP independent ZIP, CRC, record lengths, CP437, references, conference and privacy\n";
    q.erase(1);
    q.erase(999);
    check(q.size() == 2 && q.at(1).isPrivate, "delete one reply");
    q.clear();
    check(q.empty() && !q.queue(other, d, e), "draft bound to original packet");
    check(q.begin(p, p.messages[0], d, e), "new response");
    d.body.assign(8192, L'A');
    for (unsigned i = 0; i < 64; ++i)
        check(q.queue(p, d, e), "within queue bounds");
    check(!q.queue(p, d, e) && q.size() == 64 && !q.begin(p, p.messages.front(), d, e) &&
              q.save(p, scratch / "LARGE.rep", e),
          "queue budget and maximum-sized output");
    q.clear();
    for (auto id : {"../ROOT", "/ABS", "..", "CON", "COM1", "a:b", "A,B", "", "NORTHSTAR", "Q\x1b[2J"}) {
        auto meta = control();
        meta.replace(meta.find("NORTH"), 5, id);
        check(parse(bundle(messages(), meta), other, e) && other.id.empty() &&
                  !q.begin(other, other.messages.front(), d, e),
              "read-only when BBSID is unsafe");
    }
    const auto one = post(17, 12, 0, "Mara", "Guest", "Morning", "OK");
    auto reject = [&](const string &posts, const string &meta) {
        check(parse(bundle(base() + posts, meta), other, e) && !other.messages.empty() &&
                  !q.begin(other, other.messages.front(), d, e),
              "unsupported original");
    };
    reject(one + one, control());
    reject(post(0, 12, 0, "MARA", "GUEST", "Morning", "OK"), control());
    reject(post(1, 12, 0, "QMAIL", "GUEST", "Morning", "OK"), control());
    reject(post(1, 12, 0, "M\x1b[2JARA", "GUEST", "Morning", "OK"), control());
    auto meta = control();
    meta.replace(meta.find("GUEST"), 5, "Alice");
    check(parse(bundle(base() + one, meta), other, e) && q.begin(other, other.messages[0], d, e) &&
              d.from == L"ALICE" && d.to == L"MARA",
          "uppercase sender and recipient");
    meta.replace(meta.find("0\r\n6\r\n2"), 1, "12");
    reject(one, meta);
    std::cout
        << "PASS REP limits, scoped editing, bad metadata, addresses, NetMail and exclusive local output\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "FAIL replies " << e.what() << "\n";
    return 1;
}
