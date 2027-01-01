// Isolated loopback fixtures. No external hosts or installed certificates.
#include "network.hpp"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using Socket = SOCKET;
constexpr Socket invalidSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <signal.h>
#include <unistd.h>
using Socket = int;
constexpr Socket invalidSocket = -1;
#define closesocket close
#endif
#include "serial.hpp"
#ifdef X509_NAME
#undef X509_NAME
#endif
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace relay;
using namespace std::string_literals;

namespace {
void require(bool ok, const char *what) {
    if (!ok)
        throw std::runtime_error(what);
}

// Mint a disposable, self-signed leaf certificate. PEM goes through the
// test runner's private pipe. The private key never goes into a file.
void certificate(bool dnsOnly) {
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(
        EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "prime256v1"), EVP_PKEY_free);
    std::unique_ptr<X509, decltype(&X509_free)> cert(X509_new(), X509_free);
    auto x = cert.get();
    require(x && key && X509_set_version(x, 2) && ASN1_INTEGER_set(X509_get_serialNumber(x), 1) &&
                X509_gmtime_adj(X509_getm_notBefore(x), -60) &&
                X509_gmtime_adj(X509_getm_notAfter(x), 3600) && X509_set_pubkey(x, key.get()),
            "certificate setup");
    std::unique_ptr<X509_NAME, decltype(&X509_NAME_free)> subject(X509_NAME_new(), X509_NAME_free);
    auto name = subject.get();
    require(name &&
                X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
                                           reinterpret_cast<const unsigned char *>("localhost"), -1, -1,
                                           0) == 1 &&
                X509_set_subject_name(x, name) && X509_set_issuer_name(x, name),
            "certificate name");
    auto ext = X509V3_EXT_nconf_nid(nullptr, nullptr, NID_subject_alt_name,
                                    dnsOnly ? "DNS:localhost" : "DNS:localhost,IP:127.0.0.1");
    require(ext && X509_add_ext(x, ext, -1), "certificate SAN");
    X509_EXTENSION_free(ext);
    require(X509_sign(x, key.get(), EVP_sha256()) > 0 && PEM_write_X509(stdout, x) &&
                PEM_write_PrivateKey(stdout, key.get(), nullptr, nullptr, 0, nullptr, nullptr),
            "fixture key");
}

#ifdef _WIN32
void serialPipe() {
    // Exercise real overlapped ReadFile/WriteFile and pending cancellation
    // without opening any COM device or changing any of its settings.
    auto name = L"\\\\.\\pipe\\relay-port-fixture-" + std::to_wstring(GetCurrentProcessId());
    HANDLE peer =
        CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                         PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                         8192, 8192, 0, nullptr);
    require(peer != INVALID_HANDLE_VALUE, "test pipe");
    HANDLE port = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                              FILE_FLAG_OVERLAPPED, nullptr);
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    require(port != INVALID_HANDLE_VALUE && wake &&
                (ConnectNamedPipe(peer, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED),
            "connect test pipe");
    auto sample = "\xff\0\x11\x13\r\n"s;
    std::string input, output = sample;
    DWORD n = 0;
    require(WriteFile(peer, sample.data(), DWORD(sample.size()), &n, nullptr) && n == sample.size(),
            "pipe input");
    struct Done {};
    int ticks = 0;
    try {
        serial::transfer(
            port, wake, 115200,
            [&] {
                if (ticks > 2)
                    throw Done{};
            },
            [&](std::string &bytes) { bytes.swap(output); }, [&](std::string_view s) { input.append(s); },
            [&] {
                if (input == sample)
                    ++ticks;
            });
    } catch (const Done &) {
    }
    char bytes[16]{};
    require(ReadFile(peer, bytes, sizeof bytes, &n, nullptr) && sample == std::string_view(bytes, n),
            "pipe round trip");
    CloseHandle(wake);
    CloseHandle(port);
    CloseHandle(peer);
    std::cout << "PASS Windows serial worker byte stream and pending read cancellation over named pipe\n";
}
#endif

void validation() {
    require(serial::portNumber("Com9") == 9 && serial::portNumber("COM256") == 256, "port numbers");
    for (auto bad :
         {"", "COM", "COM0", "COM01", "COM257", "COM1:", "COM2\\", "C:", "\\\\.\\COM1", "LPT1", "NUL"})
        require(!serial::portNumber(bad), "serial path validation");
    require(!serial::validBaud(49) && !serial::validBaud(4000001) && serial::validBaud(115200), "baud");
    auto rejects = [](Connection c, std::string_view text) {
        Callbacks cb;
        cb.data = [](auto) {};
        require(Network(c, cb).run().starts_with(text), "transport rejected incorrectly");
    };
    Connection c{"127.0.0.1", "User", "ansi", 513, false};
    c.tls = c.rlogin = true;
    rejects(c, "Conflicting");
    c.tls = false;
    c.user = "user\0private"s;
    rejects(c, "Invalid");
    c.rlogin = false;
    c.baud = 115200;
    rejects(c, "Invalid serial");
    c.raw = true;
    rejects(c, "Conflicting");
    c.baud = 0;
    c.key.path = "unavailable";
    rejects(c, "SSH key requires");
    std::cout
        << "PASS serial names, rates, transport conflicts, RLogin delimiters and SSH credential isolation\n";
#ifdef _WIN32
    serialPipe();
#endif
}

void rloginSize() {
#ifdef _WIN32
    WSADATA data{};
    require(!WSAStartup(MAKEWORD(2, 2), &data), "WSA startup");
#endif
    Socket listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof addr;
    auto p = reinterpret_cast<sockaddr *>(&addr);
    require(listener != invalidSocket && !bind(listener, p, len) && !getsockname(listener, p, &len) &&
                !listen(listener, 1),
            "RLogin listener");
    Connection c{"127.0.0.1", "Unit", "ansi", ntohs(addr.sin_port), false};
    c.rlogin = true;
    std::string seen;
    Network net(c, {{},
                    {},
                    [&](std::string_view s) {
                        seen += s;
                        if (seen == "resize")
                            net.resize(132, 50, 1056, 70000);
                    },
                    [&] { net.send("Y"); }});
    net.resize(80, 25, 640, 400);
    std::thread client([&] { net.run(); });
    Socket peer = accept(listener, nullptr, nullptr);
    auto expect = [&](std::string expected) {
        std::string wire(expected.size(), 0);
        for (size_t pos = 0; pos < wire.size();) {
            auto n = recv(peer, wire.data() + pos, int(wire.size() - pos), 0);
            require(n > 0, "RLogin peer closed");
            pos += size_t(n);
        }
        require(wire == expected, "unexpected RLogin bytes");
    };
    expect("\0Relay\0Unit\0ansi/38400\0"s);
    require(send(peer, "\0", 1, 0) == 1, "RLogin ACK");
    expect("Y");
    require(send(peer, "\x80", 1, MSG_OOB) == 1, "urgent request");
    expect("\xff\xffss\0\x19\0\x50\x02\x80\x01\x90"s);
    require(send(peer, "resize", 6, 0) == 6, "RLogin resize");
    expect("\xff\xffss\0\x32\0\x84\x04\x20\xff\xff"s);
    closesocket(peer);
    closesocket(listener);
    client.join();
    require(seen == "resize", "control byte leaked into data");
#ifdef _WIN32
    WSACleanup();
#endif
    std::cout << "PASS RLogin urgent window request, ordered network bytes and subsequent resize\n";
}

int client(std::string mode, int port) {
    const bool dns = mode == "tls-raw";
    Connection c{dns ? "localhost" : "127.0.0.1", "Unit", "ansi", port, false};
    c.tls = mode.starts_with("tls");
    c.raw = mode == "raw" || dns;
    c.rlogin = mode.starts_with("rlogin");
    if (mode == "rlogin-guest")
        c.user.clear();
    if (mode == "wss") {
        c.wsPath = "/fixture";
        c.secureWs = true;
    }
    bool ready = false, wrong = false;
    std::string seen;
    const auto expected = "\xff\0\x11\x13OK"s;
    Network net(c, {[&](auto) {
                        wrong = true;
                        return false;
                    },
                    [&](auto) {
                        wrong = true;
                        return ""s;
                    },
                    [&](std::string_view bytes) {
                        if (!ready)
                            wrong = true;
                        seen += bytes;
                        if (seen == expected)
                            net.send("A\xff\0B"s);
                        if (seen.size() > 64)
                            net.stop();
                    },
                    [&] {
                        if (ready)
                            wrong = true;
                        ready = true;
                    }});
    net.resize(80, 25, 640, 400);
    auto result = net.run();
    bool ok = ready && seen == expected + "BYE";
    if (mode == "rlogin-deny")
        ok = !ready && seen.empty() && result.starts_with("RLogin refused");
    if (mode == "tls-untrusted" || mode == "tls-mismatch")
        ok = !ready && seen.empty() && result.starts_with("TLS certificate verification failed");
    if (mode == "tls-plain")
        ok = !ready && seen.empty() && result.starts_with("TLS connection failed");
    if (wrong || !ok) {
        std::cerr << "FAIL " << mode << " ready=" << ready << " bytes=" << seen.size() << " result=" << result
                  << "\n";
        return 1;
    }
    std::cout << "PASS " << mode << "\n";
    return 0;
}
} // namespace

int main(int argc, char **argv) {
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
    try {
        if (argc == 1) {
            validation();
            rloginSize();
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]).starts_with("cert")) {
            certificate(std::string_view(argv[1]) == "cert-dns");
            return 0;
        }
        if (argc == 3)
            return client(argv[1], std::stoi(argv[2]));
    } catch (const std::exception &e) {
        std::cerr << e.what() << "\n";
        return 1;
    }
    return 2;
}
