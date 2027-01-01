# Relay Native 0.11.0 · experimental 1.7

Choose WS or WSS in the board directory. Enter a host and optional path such as board.example.org/terminal in the host field, with a separate port (80 or 443 by default). A missing path means /. Omit the scheme, query and fragment. Use TAF Auto with a graphics-capable grid for IDX1. The board must speak terminal bytes over WebSocket and negotiate IDX1. A browser application with a proprietary JSON protocol needs its own adapter.

The Windows executable includes the WebSocket implementation. It needs no Node process. It uses masked binary writes, accepts binary and valid UTF-8 text, reassembles fragments up to 4 MiB and handles ping, pong and peer close. There is no Telnet option negotiation, subprotocol, compression, automatic redirect or proprietary resize message on this route. WSS uses OpenSSL with TLS 1.2 or later, endpoint identity checking and roots from the Windows ROOT store or Linux default trust paths. WS is unencrypted. The saved password vault and SSH identity files remain SSH-only.

The experimental directory adds transport IDs 2 and 3 alongside 0 (Telnet) and 1 (SSH). Back up the existing Relay configuration before switching versions. Older clients can mistake a WebSocket record for SSH.

## Earlier 0.9.0-exp verification on December 30, 2026

These WAN runs used the separate experimental build. See TESTING.md for checks on this preview.

| Native client | SSH | Telnet | WS |
| --- | --- | --- | --- |
| Windows 11 x64 loopback | 32/32 | 32/32 | 32/32 |
| Linux x64 loopback | 32/32 | 32/32 | 32/32 |

Each session ran Relay Network and Terminal in the same C++ process, negotiated IDX1 and checked all 64,000 expanded pixels per frame through sequence rollover. The server waited for a client response before each next frame. WS split messages across fragments with interleaved ping. Node hosted synthetic fixtures only. The two-ended WAN harness also passed local rehearsals on both platforms. No WAN result is claimed. GUI interaction and Windows WSS remain unverified.

Linux passed a trusted local WSS fixture and rejected its untrusted certificate. WebSocket unit checks covered handshake rejection, masks, fragmentation, lengths, invalid UTF-8, ping and close. Existing Linux SSH and Telnet tests passed rejection, password, interactive login and pixel cases.

## Repeat locally from the repository root

    npm ci --ignore-scripts --no-audit --no-fund
    mkdir -p build
    g++ -std=c++20 -O2 -Isrc tests/idx-native.cpp src/network.cpp src/terminal.cpp -lssh2 -lssl -lcrypto -lz -pthread -o build/idx
    node tests/idx-server.mjs
    g++ -std=c++20 -Isrc tests/websocket.cpp -lssl -lcrypto -o build/ws-unit
    build/ws-unit

On Windows compile tests/idx-native.cpp with build/network.o and build/terminal.o using the SDK flags and libraries in build.ps1, producing build/idx.exe. Use the same Node command. For Linux WSS supply a disposable IP-SAN 127.0.0.1 certificate at build/localhost.crt and its private key at build/localhost.key. Set SSL_CERT_FILE to the absolute certificate path for this process only and append wss to the server command.

## Two-host checks

Use an isolated Linux host with seven consecutive temporary TCP ports restricted to the Windows peer. Start node tests/idx-wan.mjs listen WINDOWS_IPV4 BASE_PORT on Linux. After READY run node tests/idx-wan.mjs dial LINUX_IPV4 BASE_PORT on Windows. Windows dials the Linux fixtures directly. Linux connects to a local forwarder carrying each byte stream over an outbound Windows connection to the Windows fixtures. The listener filters by source IPv4 and has a 150-second deadline. The fixture exchanges disposable host fingerprints on its test control connection. It provides no production identity assurance. Use only synthetic data. No real account, shell or BBS is needed.
