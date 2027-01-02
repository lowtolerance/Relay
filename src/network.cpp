#include "network.hpp"
#include "websocket.hpp"
#include "tls_stream.hpp"
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
// These exports are in Ws2_32 on Windows 8+, but some mingw-w64
// header sets only declare GetAddrInfoExW itself.
extern "C" int WSAAPI GetAddrInfoExCancel(LPHANDLE);
extern "C" int WSAAPI GetAddrInfoExOverlappedResult(LPOVERLAPPED);
#else
// Linux event backend for testing the same protocol loops on localhost.
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#endif
#include <libssh2.h>
#include "serial.hpp"
#include "ssh_key.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace relay {
namespace {
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr size_t MaxPending = 1024 * 1024;
constexpr int WouldBlock = LIBSSH2_ERROR_EAGAIN;
struct Size {
    int cols = 80, rows = 25, w = 800, h = 500;
    bool operator==(const Size &) const = default;
};

void erase(void *data, size_t bytes) {
#ifdef _WIN32
    SecureZeroMemory(data, bytes);
#else
    explicit_bzero(data, bytes);
#endif
}
struct Secret {
    std::string text;
    ~Secret() { erase(text.data(), text.size()); }
};
[[noreturn]] void fail(const char *reason) {
    throw std::runtime_error(reason);
}

#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket Invalid = INVALID_SOCKET;
bool blocked() {
    return WSAGetLastError() == WSAEWOULDBLOCK;
}
void closeSocket(Socket s) {
    closesocket(s);
}
struct Sockets {
    WSADATA data{};
    bool ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    ~Sockets() {
        if (ok)
            WSACleanup();
    }
};
using Address = ADDRINFOEXW;
struct Addresses {
    Address *head = nullptr;
    ~Addresses() {
        if (head)
            FreeAddrInfoExW(head);
    }
};
struct Event {
    HANDLE h = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Event() {
        if (h)
            CloseHandle(h);
    }
};
#else
using Socket = int;
constexpr Socket Invalid = -1;
bool blocked() {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS;
}
void closeSocket(Socket s) {
    close(s);
}
using Address = addrinfo;
struct Addresses {
    Address *head = nullptr;
    ~Addresses() {
        if (head)
            freeaddrinfo(head);
    }
};
#endif

struct SshRuntime {
    bool ok = libssh2_init(0) == 0;
    ~SshRuntime() {
        if (ok)
            libssh2_exit();
    }
};

// OpenSSH displays the raw SHA-256 host key hash in unpadded Base64.
std::string fingerprint(LIBSSH2_SESSION *session) {
    auto *hash =
        reinterpret_cast<const unsigned char *>(libssh2_hostkey_hash(session, LIBSSH2_HOSTKEY_HASH_SHA256));
    if (!hash)
        fail("SSH server key unavailable.");
    constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string result = "SHA256:";
    unsigned bits = 0, count = 0;
    for (int i = 0; i < 32; ++i) {
        bits = (bits << 8) | hash[i];
        count += 8;
        while (count >= 6) {
            count -= 6;
            result += alphabet[(bits >> count) & 63];
        }
    }
    if (count)
        result += alphabet[(bits << (6 - count)) & 63];
    return result;
}

constexpr unsigned char IAC = 255, DONT = 254, DO = 253, WONT = 252, WILL = 251, SB = 250, SE = 240;
constexpr unsigned char BINARY = 0, ECHO_OPT = 1, SGA = 3, TTYPE = 24, NAWS = 31;
void octet(std::string &s, unsigned value) {
    s.push_back(static_cast<char>(value));
    if ((value & 255) == IAC)
        s.push_back(static_cast<char>(IAC));
}

// Consume options across arbitrary TCP boundaries using constant parser
// space. Only IAC SB TTYPE SEND is meaningful inbound to this client.
class Telnet {
    enum class State { text, iac, option, sub, subIac } state = State::text;
    bool local[256]{}, remote[256]{};
    unsigned char verb = 0, sub[2]{};
    int count = 0;

  public:
    void resize(std::string &wire, Size size) const {
        if (!local[NAWS])
            return;
        wire.append("\xff\xfa\x1f", 3);
        octet(wire, size.cols >> 8);
        octet(wire, size.cols);
        octet(wire, size.rows >> 8);
        octet(wire, size.rows);
        wire.append("\xff\xf0", 2);
    }
    void option(unsigned char opt, Size size, std::string &wire) {
        const bool us = verb == DO || verb == DONT;
        const bool supported =
            opt == BINARY || opt == SGA || (us ? (opt == TTYPE || opt == NAWS) : opt == ECHO_OPT);
        bool &active = us ? local[opt] : remote[opt];
        const bool requested = verb == DO || verb == WILL;
        const bool enable = requested && supported;
        if (active == enable && (!requested || supported))
            return;
        active = enable;
        wire.push_back(char(IAC));
        wire.push_back(char(us ? (enable ? WILL : WONT) : (enable ? DO : DONT)));
        wire.push_back(char(opt));
        if (us && enable && opt == NAWS)
            resize(wire, size);
    }
    std::string_view filter(char *data, size_t n, const std::string &term, Size size, std::string &replies) {
        if (state == State::text && !std::memchr(data, IAC, n))
            return {data, n};
        size_t out = 0;
        for (size_t i = 0; i < n; ++i) {
            unsigned char b = static_cast<unsigned char>(data[i]);
            switch (state) {
            case State::text:
                if (b == IAC)
                    state = State::iac;
                else
                    data[out++] = char(b);
                break;
            case State::iac:
                if (b == SB) {
                    count = 0;
                    state = State::sub;
                } else if (b >= WILL && b <= DONT) {
                    verb = b;
                    state = State::option;
                } else {
                    if (b == IAC)
                        data[out++] = char(IAC);
                    state = State::text;
                }
                break;
            case State::option:
                option(b, size, replies);
                state = State::text;
                break;
            case State::sub:
                if (b == IAC)
                    state = State::subIac;
                else if (count < 2)
                    sub[count++] = b;
                else
                    count = 3;
                break;
            case State::subIac:
                if (b == SE) {
                    if (local[TTYPE] && count == 2 && sub[0] == TTYPE && sub[1] == 1) {
                        replies.append("\xff\xfa\x18\0", 4);
                        replies.append(term);
                        replies.append("\xff\xf0", 2);
                    }
                    state = State::text;
                } else {
                    count = 3;
                    state = State::sub;
                }
                break;
            }
            if (replies.size() > MaxPending)
                fail("Telnet option flood.");
        }
        return {data, out};
    }
};
} // namespace

struct Network::Impl {
    Connection link;
    Callbacks cb;
    Socket socket = Invalid;
    LIBSSH2_SESSION *session = nullptr;
    LIBSSH2_CHANNEL *channel = nullptr;
    std::atomic<bool> stopping{false}, overflow{false}, started{false};
    std::mutex mutex;
    std::string outgoing;
    Size requested;
    Telnet telnet;
    std::unique_ptr<TlsStream> tls;
    int questions = 0;
    bool cancelled = false;
    struct Response {
        char *data = nullptr;
        size_t length = 0;
    };
    std::array<Response, 16> secrets{};
#ifdef _WIN32
    Event wake;
    HANDLE available = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#else
    int wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
#endif

    Impl(Connection c, Callbacks handlers) : link(std::move(c)), cb(std::move(handlers)) {}
    ~Impl() {
        erase(outgoing.data(), outgoing.size());
#ifdef _WIN32
        if (available)
            CloseHandle(available);
#else
        if (wake >= 0)
            close(wake);
#endif
    }

    void signal() {
#ifdef _WIN32
        SetEvent(wake.h);
#else
        uint64_t one = 1;
        auto ignored = write(wake, &one, sizeof one);
        (void)ignored;
#endif
    }
    void check() const {
        if (overflow.load())
            fail("The board stopped accepting input.");
        if (stopping.load())
            fail("Disconnected.");
    }
    void queue(std::string_view data, bool raw = false) {
        if (data.empty() || stopping.load())
            return;
        {
            std::lock_guard lock(mutex);
            const size_t budget = MaxPending - outgoing.size();
            const size_t extra = link.telnet() && !raw && data.size() <= budget
                                     ? size_t(std::count(data.begin(), data.end(), char(IAC)))
                                     : 0;
            if (data.size() > budget || extra > budget - data.size())
                overflow = true;
            else {
                // A login script can enqueue a private response on its SSH
                // channel. Clear the old allocation before growing the queue.
                const size_t need = outgoing.size() + data.size() + extra;
                if (need > outgoing.capacity() || outgoing.capacity() < 128) {
                    std::string larger;
                    larger.reserve(
                        std::max({size_t(128), need, std::min(MaxPending, outgoing.capacity() * 2)}));
                    larger.append(outgoing);
                    erase(outgoing.data(), outgoing.size());
                    outgoing.swap(larger);
                }
                if (extra)
                    for (unsigned char b : data)
                        octet(outgoing, b);
                else
                    outgoing.append(data);
            }
        }
        signal();
    }
    Size latest() {
        std::lock_guard lock(mutex);
        return requested;
    }

    // Socket notifications and cross-thread input share one wait. No
    // interval polling in the input path, including during bulk transfers.
    bool wait(int delayMs, bool writable, bool connecting = false) {
#ifdef _WIN32
        (void)writable; // FD_WRITE is signalled after a send would block.
        HANDLE events[]{wake.h, available};
        auto rc = WaitForMultipleObjects(2, events, FALSE, DWORD(delayMs));
        if (rc == WAIT_FAILED)
            fail("Socket wait failed.");
        if (rc != WAIT_OBJECT_0 + 1)
            return false;
        WSANETWORKEVENTS occurred{};
        if (WSAEnumNetworkEvents(socket, available, &occurred) != 0)
            fail("Socket event failed.");
        if (connecting) {
            if (occurred.lNetworkEvents & FD_CONNECT)
                return !(connectFailed = occurred.iErrorCode[FD_CONNECT_BIT] != 0);
            return false;
        }
        return true;
#else
        pollfd fds[] = {{wake, POLLIN, 0},
                        {socket, short(POLLIN | (writable ? POLLOUT : 0) | (link.rlogin ? POLLPRI : 0)), 0}};
        int rc = poll(fds, 2, delayMs);
        if (rc < 0 && errno != EINTR)
            fail("Socket wait failed.");
        if (fds[0].revents) {
            uint64_t x;
            auto ignored = read(wake, &x, sizeof x);
            (void)ignored;
        }
        if (connecting && fds[1].revents) {
            int error = 0;
            socklen_t n = sizeof error;
            return !(connectFailed = getsockopt(socket, SOL_SOCKET, SO_ERROR, &error, &n) || error);
        }
        return fds[1].revents != 0;
#endif
    }

    void resolve(Addresses &list) {
        Address hints{};
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_family = AF_UNSPEC;
        hints.ai_protocol = IPPROTO_TCP;
#ifdef _WIN32
        static Sockets sockets;
        if (!sockets.ok || !wake.h || !available)
            fail("Windows socket setup failed.");
        const std::wstring host(link.host.begin(), link.host.end());
        const auto port = std::to_wstring(link.port);
        Event done;
        if (!done.h)
            fail("Name lookup unavailable.");
        OVERLAPPED operation{};
        operation.hEvent = done.h;
        HANDLE cancel = nullptr;
        int result = GetAddrInfoExW(host.c_str(), port.c_str(), NS_ALL, nullptr, &hints, &list.head, nullptr,
                                    &operation, nullptr, &cancel);
        if (result == WSA_IO_PENDING) {
            const auto deadline = Clock::now() + 10000ms;
            HANDLE events[]{done.h, wake.h};
            for (;;) {
                auto rc = WaitForMultipleObjects(2, events, FALSE, 250);
                if (rc == WAIT_OBJECT_0)
                    break;
                if (stopping || rc == WAIT_FAILED || Clock::now() > deadline) {
                    GetAddrInfoExCancel(&cancel);
                    // OVERLAPPED and the result pointer must outlive cancellation.
                    WaitForSingleObject(done.h, INFINITE);
                    check();
                    fail("Name lookup timed out.");
                }
            }
            result = GetAddrInfoExOverlappedResult(&operation);
        }
#else
        if (wake < 0)
            fail("Network event setup failed.");
        int result = getaddrinfo(link.host.c_str(), std::to_string(link.port).c_str(), &hints, &list.head);
#endif
        if (result != 0 || !list.head)
            fail("Could not resolve the board address.");
    }

    void dial() {
        if (link.host.size() >= 2 && link.host.front() == '[' && link.host.back() == ']')
            link.host = link.host.substr(1, link.host.size() - 2);
        if (link.host.empty() || link.host.size() > 253 || link.port < 1 || link.port > 65535 ||
            link.host.find_first_not_of(
                "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-.:_%") != std::string::npos ||
            link.term.empty() || link.term.size() > 128 ||
            std::any_of(link.term.begin(), link.term.end(),
                        [](unsigned char c) { return c < 33 || c > 126; }) ||
            (link.rlogin && link.term.find('/') != link.term.npos) ||
            ((link.ssh || link.rlogin) && ((link.ssh && link.user.empty()) || link.user.size() > 256 ||
                                           std::any_of(link.user.begin(), link.user.end(),
                                                       [](unsigned char c) { return c < 32 || c == 127; }))))
            fail("Invalid board address, port, terminal type or username.");
        check();
        Addresses list;
        resolve(list);
        const auto end = Clock::now() + 16s;
        for (auto *a = list.head; a && Clock::now() < end; a = a->ai_next) {
            check();
            socket = ::socket(a->ai_family, a->ai_socktype, a->ai_protocol);
            if (socket == Invalid)
                continue;
#ifdef _WIN32
            ResetEvent(available);
            if (WSAEventSelect(socket, available,
                               FD_CONNECT | FD_READ | FD_WRITE | FD_CLOSE | (link.rlogin ? FD_OOB : 0)))
                fail("Socket registration failed.");
#else
            if (fcntl(socket, F_SETFL, O_NONBLOCK) < 0)
                fail("Socket registration failed.");
#endif
            bool connected = ::connect(socket, a->ai_addr, int(a->ai_addrlen)) == 0;
            if (!connected && blocked()) {
                const auto deadline = std::min(end, Clock::now() + (a->ai_next ? 4s : 16s));
                while (!connected && Clock::now() < deadline) {
                    check();
                    connected = wait(100, true, true);
                    if (connectFailed)
                        break;
                }
            }
            if (connected) {
                int on = 1;
                setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<char *>(&on), sizeof on);
                setsockopt(socket, SOL_SOCKET, SO_KEEPALIVE, reinterpret_cast<char *>(&on), sizeof on);
                return;
            }
            closeSocket(socket);
            socket = Invalid;
            connectFailed = false;
        }
        fail("Unable to connect. Check the board address and port.");
    }
    bool connectFailed = false;

    // Route allocation through the client CRT, including challenge responses.
    // Track only those response buffers which require clearing before free.
    static void *allocate(size_t bytes, void **) { return std::malloc(bytes); }
    static void *reallocate(void *p, size_t n, void **) { return std::realloc(p, n); }
    static void release(void *p, void **opaque) {
        if (p && opaque && *opaque) {
            auto &me = *static_cast<Impl *>(*opaque);
            for (int i = 0; i < me.questions; ++i) {
                auto &entry = me.secrets[i];
                if (entry.data == p) {
                    erase(p, entry.length);
                    entry = {};
                    break;
                }
            }
        }
        std::free(p);
    }
    static void challenge(const char *, int, const char *, int, int count,
                          const LIBSSH2_USERAUTH_KBDINT_PROMPT *prompts,
                          LIBSSH2_USERAUTH_KBDINT_RESPONSE *answers, void **opaque) noexcept {
        auto &me = *static_cast<Impl *>(*opaque);
        if (count < 0 || count > 16 - me.questions || me.cancelled) {
            me.cancelled = true;
            return;
        }
        try {
            for (int i = 0; i < count; ++i) {
                me.check();
                const auto &prompt = prompts[i];
                std::string label = "SSH challenge";
                if (prompt.text && prompt.length) {
                    // Server-controlled prompts must never impersonate the
                    // locally generated "SSH password" authentication callback.
                    label += ": ";
                    label.append(reinterpret_cast<const char *>(prompt.text),
                                 std::min<size_t>(prompt.length, 256));
                    for (char &c : label)
                        if (static_cast<unsigned char>(c) < 32 || c == 127)
                            c = ' ';
                }
                Secret answer{me.cb.password(std::move(label))};
                if (answer.text.empty() || answer.text.size() > 4096 || me.stopping) {
                    me.cancelled = true;
                    return;
                }
                size_t n = answer.text.size();
                auto *memory = static_cast<char *>(std::malloc(n + 1));
                if (!memory) {
                    me.cancelled = true;
                    return;
                }
                std::memcpy(memory, answer.text.c_str(), n + 1);
                me.secrets[me.questions++] = {memory, n};
                answers[i].text = memory;
                answers[i].length = static_cast<unsigned>(n);
            }
        } catch (...) {
            me.cancelled = true;
        }
    }

    bool needOutput() const {
        return (libssh2_session_block_directions(session) & LIBSSH2_SESSION_BLOCK_OUTBOUND) != 0;
    }
    template <class Task> int retry(Task fn) {
        const auto deadline = Clock::now() + 25s;
        for (;;) {
            check();
            if (cancelled)
                fail("SSH sign-in cancelled.");
            const int result = fn();
            if (result != WouldBlock)
                return result;
            if (Clock::now() >= deadline)
                fail("SSH handshake or sign-in timed out.");
            wait(100, needOutput());
        }
    }
    void authenticateKey(const char *user, unsigned n) {
        // Keep a single bounded snapshot alive at the same address throughout
        // nonblocking retries. Neither the library nor a peer resolves a path.
        Secret key;
        if (!sshkey::read(link.key.path, key.text))
            fail("Could not open the selected local SSH key. Check SSH key settings.");
        const auto kind = sshkey::envelope(key.text);
        if (kind == sshkey::Kind::invalid)
            fail("Unsupported SSH private key file. Select an OpenSSH or PEM private key.");
        const bool locked = kind == sshkey::Kind::locked;
        check();
        if (locked && !cb.keyPassphrase)
            fail("SSH key passphrase required.");
        Secret pass{locked ? cb.keyPassphrase() : std::string{}};
        if (locked && pass.text.empty())
            fail("SSH key sign-in cancelled.");
        if (pass.text.size() > 4096 || pass.text.find('\0') != std::string::npos)
            fail("Invalid SSH key passphrase.");
        const int result = retry([&] {
            return libssh2_userauth_publickey_frommemory(session, user, n, nullptr, 0, key.text.data(),
                                                         key.text.size(), pass.text.c_str());
        });
        if (result != 0 || !libssh2_userauth_authenticated(session))
            fail("SSH key sign-in failed. Check your username, key format, passphrase and board access.");
    }
    void authenticate() {
        const auto actual = fingerprint(session);
        const bool keyOnly = link.key.configured();
        if (keyOnly && actual != link.key.pinned)
            fail("SSH host fingerprint differs from the pin for this key. Sign-in stopped.");
        if (!cb.trust || !cb.trust(actual))
            fail("SSH host key not accepted.");
        check();
        const char *user = link.user.c_str();
        const auto n = static_cast<unsigned>(link.user.size());
        char *list = nullptr;
        int result = retry([&] {
            list = libssh2_userauth_list(session, user, n);
            return list || libssh2_userauth_authenticated(session) ? 0 : libssh2_session_last_errno(session);
        });
        if (libssh2_userauth_authenticated(session)) {
            if (keyOnly)
                fail("SSH server did not request the selected key.");
            return;
        }
        if (result || !list)
            fail("Could not obtain SSH authentication methods.");
        const auto methods = std::string(",") + list + ",";
        if (keyOnly) {
            if (methods.find(",publickey,") == std::string::npos)
                fail("The board does not offer SSH public key authentication.");
            return authenticateKey(user, n);
        }
        if (!cb.password)
            fail("SSH credentials required.");
        if (methods.find(",password,") != std::string::npos) {
            Secret answer{cb.password("SSH password")};
            if (answer.text.empty())
                fail("SSH sign-in cancelled.");
            if (answer.text.size() > 4096)
                fail("SSH response too long.");
            result = retry([&] {
                return libssh2_userauth_password_ex(session, user, n, answer.text.data(),
                                                    static_cast<unsigned>(answer.text.size()), nullptr);
            });
            if (result == 0 && libssh2_userauth_authenticated(session))
                return;
            if (result != LIBSSH2_ERROR_AUTHENTICATION_FAILED)
                fail("SSH authentication failed.");
        }
        if (methods.find(",keyboard-interactive,") != std::string::npos) {
            result =
                retry([&] { return libssh2_userauth_keyboard_interactive_ex(session, user, n, challenge); });
            if (cancelled)
                fail("SSH sign-in cancelled.");
            if (result == 0 && libssh2_userauth_authenticated(session))
                return;
        } else if (methods.find(",password,") == std::string::npos) {
            fail("The board requires an unsupported SSH sign-in method.");
        }
        fail("SSH sign-in failed. Check your handle and password.");
    }
    Size signIn() {
        static SshRuntime ssh;
        if (!ssh.ok)
            fail("SSH initialization failed.");
        session = libssh2_session_init_ex(allocate, release, reallocate, this);
        if (!session)
            fail("Could not start the SSH session.");
        libssh2_session_set_blocking(session, 0);
        if (retry([&] { return libssh2_session_handshake(session, socket); }) != 0)
            fail("SSH handshake failed. Check the protocol and port.");
        authenticate();
        if (retry([&] {
                channel = libssh2_channel_open_session(session);
                return channel ? 0 : libssh2_session_last_errno(session);
            }) != 0 ||
            !channel)
            fail("SSH shell channel unavailable.");
        // TERM conveys the color profile even on servers which decline env.
        if (link.term.find("kitty") != std::string::npos || link.term.find("direct") != std::string::npos) {
            retry([&] { return libssh2_channel_setenv(channel, "LANG", "en_US.UTF-8"); });
            retry([&] { return libssh2_channel_setenv(channel, "COLORTERM", "truecolor"); });
        }
        const Size size = latest();
        if (retry([&] {
                return libssh2_channel_request_pty_ex(channel, link.term.c_str(),
                                                      static_cast<unsigned>(link.term.size()), nullptr, 0,
                                                      size.cols, size.rows, size.w, size.h);
            }) != 0)
            fail("The board declined an SSH terminal.");
        if (retry([&] {
                return libssh2_channel_handle_extended_data2(channel, LIBSSH2_CHANNEL_EXTENDED_DATA_MERGE);
            }) != 0 ||
            retry([&] { return libssh2_channel_shell(channel); }) != 0)
            fail("The board did not start a shell.");
        return size;
    }

    void serialPort() {
        int number = serial::portNumber(link.host);
        if (!number || !serial::validBaud(link.baud))
            fail("Invalid serial port or baud rate.");
#ifdef _WIN32
        if (!wake.h)
            fail("Serial event setup failed.");
        check();
        serial::Port device;
        auto port = device.open(number, link.baud);
        check();
        if (cb.ready)
            cb.ready();
        serial::transfer(
            port, wake.h, link.baud, [&] { check(); },
            [&](std::string &bytes) {
                std::lock_guard lock(mutex);
                bytes.swap(outgoing);
            },
            [&](std::string_view bytes) { cb.data(bytes); },
            [&] {
                if (cb.idle)
                    cb.idle();
            });
#else
        fail("Serial connections require Windows.");
#endif
    }

    void startTls() {
        const auto deadline = Clock::now() + 15s;
        tls = std::make_unique<TlsStream>(int(socket), link.host);
        for (;;) {
            check();
            if (Clock::now() > deadline)
                fail("TLS handshake timed out.");
            ERR_clear_error();
            int rc = SSL_connect(tls->get());
            if (rc == 1)
                return;
            wait(20, tls->retry(rc));
        }
    }

    int writeStream(const char *bytes, int n, bool &writable) {
        if (tls) {
            ERR_clear_error();
            int rc = SSL_write(tls->get(), bytes, n);
            if (rc > 0)
                return rc;
            writable = tls->retry(rc);
            return WouldBlock;
        }
#ifdef _WIN32
        int rc = ::send(socket, bytes, n, 0);
#else
        int rc = int(::send(socket, bytes, n, MSG_NOSIGNAL));
#endif
        if (rc > 0)
            return rc;
        if (!rc || !blocked())
            fail("Disconnected while sending input.");
        writable = true;
        return WouldBlock;
    }
    int readStream(char *bytes, int n, bool &writable) {
        if (tls) {
            ERR_clear_error();
            int rc = SSL_read(tls->get(), bytes, n);
            if (rc > 0)
                return rc;
            writable |= tls->retry(rc);
            return WouldBlock;
        }
        int rc = int(::recv(socket, bytes, n, 0));
        if (rc < 0 && blocked())
            return WouldBlock;
        return rc;
    }

    void startRlogin() {
        // No Windows account names or credentials on this cleartext path.
        std::string hello("\0Relay\0", 7);
        hello += link.user.empty() ? "guest" : link.user;
        hello += '\0';
        hello += link.term;
        hello += "/38400";
        hello += '\0';
        const auto deadline = Clock::now() + 15s;
        size_t sent = 0;
        for (;;) {
            check();
            if (Clock::now() > deadline)
                fail("RLogin handshake timed out.");
            bool writable = false;
            if (sent < hello.size()) {
                int n = writeStream(hello.data() + sent, int(hello.size() - sent), writable);
                if (n > 0) {
                    sent += size_t(n);
                    continue;
                }
            } else {
                // Consume just the acknowledgment, leaving a coalesced
                // banner and binary data untouched in the socket.
                char ack = 0;
                int n = readStream(&ack, 1, writable);
                if (n == 1 && !ack)
                    return;
                if (n != WouldBlock)
                    fail("RLogin refused. Check the username, protocol and port.");
            }
            wait(50, writable);
        }
    }

    // Only consume normal bytes if the socket actually advertised them.
    // A speculative recv() can otherwise move past a new urgent mark
    // between the MSG_OOB check and the ordinary read.
    bool rloginReadable(bool &report) {
#ifdef _WIN32
        fd_set normal, urgent;
        FD_ZERO(&normal);
        FD_SET(socket, &normal);
        FD_ZERO(&urgent);
        FD_SET(socket, &urgent);
        timeval now{};
        int rc = ::select(0, &normal, nullptr, &urgent, &now);
        if (rc < 0)
            fail("RLogin socket error.");
        bool control = FD_ISSET(socket, &urgent);
        bool readable = FD_ISSET(socket, &normal);
#else
        pollfd event{socket, POLLIN | POLLPRI, 0};
        int rc = ::poll(&event, 1, 0);
        if (rc < 0 && errno != EINTR)
            fail("RLogin socket error.");
        bool control = event.revents & POLLPRI;
        bool readable = event.revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL);
#endif
        if (control) {
            char flags = 0;
            if (::recv(socket, &flags, 1, MSG_OOB) == 1)
                report = (flags & 0x80) != 0;
        }
        return readable;
    }

    void websocket() {
        WebSocket ws;
        auto deadline = Clock::now() + 15s;
        auto pending = ws.request(link.host, link.port, link.wsPath);
        size_t pos = 0;
        std::string control;
        std::array<char, 65536> bytes;
        auto progress = Clock::now();
        bool notified = false;
        while (true) {
            check();
            if (!ws.ready && Clock::now() > deadline)
                fail("WebSocket upgrade timed out.");
            if (pos == pending.size()) {
                pending.clear();
                pos = 0;
                if (!control.empty())
                    pending.swap(control);
                else if (ws.closing)
                    return;
                else if (ws.ready) {
                    std::lock_guard lock(mutex);
                    if (!outgoing.empty()) {
                        pending = WebSocket::frame(2, outgoing);
                        erase(outgoing.data(), outgoing.size());
                        outgoing.clear();
                    }
                }
                progress = Clock::now();
            }
            bool busy = false, writable = false;
            if (!pending.empty()) {
                if (Clock::now() - progress > 20s)
                    fail("WebSocket send timed out.");
                auto p = pending.data() + pos;
                int n = int(std::min<size_t>(32768, pending.size() - pos)), rc;
                rc = writeStream(p, n, writable);
                if (rc > 0) {
                    pos += rc;
                    busy = true;
                    progress = Clock::now();
                }
            }
            if (!ws.closing && !(tls && writable)) {
                int n = readStream(bytes.data(), int(bytes.size()), writable);
                if (n <= 0 && n != WouldBlock)
                    fail("WebSocket closed unexpectedly.");
                if (n > 0) {
                    busy = true;
                    auto notify = [&]() {
                        if (!notified && ws.ready) {
                            notified = true;
                            if (cb.ready)
                                cb.ready();
                        }
                    };
                    ws.receive(
                        {bytes.data(), size_t(n)},
                        [&](auto data) {
                            notify();
                            cb.data(data);
                        },
                        [&](auto response) {
                            if (control.size() + response.size() > MaxPending)
                                fail("WebSocket control flood.");
                            control += response;
                        });
                    notify();
                }
            }
            if (notified && cb.present && cb.present(busy))
                busy = true;
            if (cb.idle && notified)
                cb.idle();
            if (!busy)
                wait(10, writable);
        }
    }

    void pump(Size sent) {
        std::array<char, 65536> chunk;
        std::string replies;
        Secret pending;
        size_t pos = 0;
        Size next = sent;
        bool resizing = false, rloginWindow = false;
        auto progress = Clock::now();
        if (cb.ready)
            cb.ready();
        for (;;) {
            check();
            bool busy = false, writable = false;
            // RFC 1282 window requests are separate from terminal data.
            // Keep raw flow control for binary BBS protocols.
            bool report = false;
            bool readable = !link.rlogin || rloginReadable(report);
            if (report) {
                rloginWindow = true;
                sent.cols = 0; // force a report even without a resize
            }
            // A nonblocking libssh2 or TLS write must be retried with the
            // same pointer and length. Never append to the in-flight buffer.
            if (pending.text.empty() && !resizing) {
                std::lock_guard lock(mutex);
                next = requested;
                if (next != sent) {
                    if (channel)
                        resizing = true;
                    else {
                        if (link.telnet())
                            telnet.resize(pending.text, next);
                        else if (rloginWindow) {
                            pending.text.append("\xff\xffss", 4);
                            for (int value : {next.rows, next.cols, next.w, next.h}) {
                                value = std::min(value, 65535);
                                pending.text += char(value >> 8);
                                pending.text += char(value);
                            }
                        }
                        sent = next;
                    }
                }
                if (!resizing && pending.text.empty())
                    outgoing.swap(pending.text);
                progress = Clock::now();
            }
            if (resizing) {
                int rc = libssh2_channel_request_pty_size_ex(channel, next.cols, next.rows, next.w, next.h);
                if (rc == 0) {
                    sent = next;
                    resizing = false;
                    busy = true;
                } else if (rc != WouldBlock)
                    fail("SSH window resize failed.");
                else
                    writable = needOutput();
            }
            if (!pending.text.empty()) {
                const auto len = std::min<size_t>(pending.text.size() - pos, 32768);
                auto *buf = pending.text.data() + pos;
                int written;
                if (channel)
                    written = int(libssh2_channel_write(channel, buf, len));
                else
                    written = writeStream(buf, int(len), writable);
                if (written > 0) {
                    erase(buf, size_t(written));
                    pos += size_t(written);
                    progress = Clock::now();
                    busy = true;
                    if (pos == pending.text.size()) {
                        pending.text.clear();
                        pos = 0;
                    }
                } else if (written == WouldBlock || (!written && channel)) {
                    if (channel)
                        writable = needOutput();
                } else
                    fail("Disconnected while sending input.");
            }
            if ((resizing || !pending.text.empty()) && Clock::now() - progress > 20s)
                fail("The board stopped accepting input.");

            if (channel) {
                if (!writable) {
                    auto n = libssh2_channel_read(channel, chunk.data(), chunk.size());
                    if (n > 0) {
                        cb.data({chunk.data(), size_t(n)});
                        busy = true;
                    } else if ((n < 0 && n != WouldBlock) || libssh2_channel_eof(channel))
                        break;
                    else
                        writable = needOutput();
                }
            } else if (readable && !(tls && writable)) {
                // A TLS write returning WANT_WRITE must be repeated before
                // trying another SSL operation that could touch the wire.
                int n = readStream(chunk.data(), int(chunk.size()), writable);
                if (n > 0) {
                    std::string_view data(chunk.data(), size_t(n));
                    if (link.telnet()) {
                        replies.clear();
                        data = telnet.filter(chunk.data(), size_t(n), link.term, sent, replies);
                        if (!replies.empty())
                            queue(replies, true);
                    }
                    if (!data.empty())
                        cb.data(data);
                    busy = true;
                } else if (n != WouldBlock)
                    break;
            }
            if (cb.present && cb.present(busy))
                busy = true;
            if (cb.idle)
                cb.idle();
            if (!busy)
                wait(10, writable);
        }
        if (cb.idle)
            cb.idle();
    }

    void shutdownLink() {
        tls.reset();
        if (socket != Invalid)
            ::shutdown(socket, 2);
        if (session) {
            libssh2_session_set_blocking(session, 1);
            libssh2_session_set_timeout(session, 300);
            libssh2_session_free(session);
            session = nullptr;
            channel = nullptr;
        }
        if (socket != Invalid) {
            closeSocket(socket);
            socket = Invalid;
        }
        std::lock_guard lock(mutex);
        erase(outgoing.data(), outgoing.size());
        outgoing.clear();
    }
};

Network::Network(Connection c, Callbacks cb) : impl(std::make_unique<Impl>(std::move(c), std::move(cb))) {}
Network::~Network() = default;
std::string Network::run() {
    if (impl->started.exchange(true))
        return "This session was already started.";
    std::string status = "The board closed the connection.";
    try {
        if (!impl->cb.data)
            fail("No terminal attached.");
        if (const auto &c = impl->link;
            c.key.configured() &&
            (!c.ssh || c.user.empty() || c.key.path.empty() || !sshkey::validPin(c.key.pinned)))
            fail("SSH key requires a saved host fingerprint and username. Check SSH key settings.");
        const auto &c = impl->link;
        const bool web = !c.wsPath.empty();
        if (int(c.ssh) + int(web) + int(c.baud != 0) + int(c.rlogin) + int(c.raw || c.tls) > 1 ||
            (c.secureWs && !web))
            fail("Conflicting transports.");
        if (c.baud)
            impl->serialPort();
        else {
            impl->dial();
            if (c.secureWs || c.tls)
                impl->startTls();
            if (web)
                impl->websocket();
            else {
                if (c.rlogin)
                    impl->startRlogin();
                auto size = c.ssh ? impl->signIn() : impl->latest();
                impl->pump(size);
            }
        }
    } catch (const std::runtime_error &e) {
        status = e.what();
    } catch (...) {
        status = "Connection interrupted.";
    }
    impl->stopping = true;
    impl->shutdownLink();
    return status;
}
void Network::send(std::string_view bytes) {
    impl->queue(bytes);
}
void Network::resize(int cols, int rows, int w, int h) {
    {
        std::lock_guard lock(impl->mutex);
        impl->requested = {std::clamp(cols, 1, 65535), std::clamp(rows, 1, 65535), std::clamp(w, 1, 1048576),
                           std::clamp(h, 1, 1048576)};
    }
    impl->signal();
}
bool Network::writable() const {
    std::lock_guard lock(impl->mutex);
    return impl->outgoing.size() < 65536;
}
void Network::stop() {
    impl->stopping = true;
    impl->signal();
}
} // namespace relay
