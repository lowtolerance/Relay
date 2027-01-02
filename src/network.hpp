#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace relay {

struct SshKeyFile {
    std::filesystem::path path;
    std::string pinned;
    // A partial or stale association must fail closed.
    bool configured() const { return !path.empty() || !pinned.empty(); }
};

struct Connection {
    std::string host, user, term;
    int port = 22;
    bool ssh = true;
    SshKeyFile key{};
    std::string wsPath{};
    bool secureWs=false;
    // All of these require ssh=false. TLS can wrap Telnet or raw TCP.
    bool tls=false, raw=false, rlogin=false;
    int baud=0; // Nonzero selects a local Windows COM device.
    bool telnet() const {
        return !ssh && wsPath.empty() && !raw && !rlogin && !baud;
    }
};

// All callbacks are invoked synchronously by the worker running run().
// A false trust result or an empty challenge response cancels sign-in.
// The data view is only valid during the callback.
struct Callbacks {
    std::function<bool(std::string)> trust;
    std::function<std::string(std::string)> password;
    std::function<void(std::string_view)> data;
    std::function<void()> ready;
    std::function<void()> idle;
    // A local decryption request, never a server challenge or saved password.
    std::function<std::string()> keyPassphrase{};
    // True on work so the network is polled again immediately after drawing.
    std::function<bool(bool)> present{};
};

class Network {
public:
    Network(Connection, Callbacks);
    ~Network();
    Network(const Network&) = delete;
    Network& operator=(const Network&) = delete;

    // Run once on a worker thread. Stop and join that thread before
    // destroying the Network. The other three operations are thread-safe.
    std::string run();
    void send(std::string_view);
    void resize(int cols, int rows, int pxWidth, int pxHeight);
    bool writable() const;
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}
