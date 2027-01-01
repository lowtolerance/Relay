# Experimental 1.7 • Relay Native 0.8.0 source baseline

2026-12-30. Linux x64 Node 24.24.0 and Windows 11 x64 Node 26.15.1. All services bound to 127.0.0.1 on ephemeral ports. No GitHub Actions.

| Native receiver | SSH shell | Telnet | Binary WebSocket |
| --- | --- | --- | --- |
| Linux | PASS | PASS | PASS |
| Windows | PASS | PASS | PASS |

Each run negotiated XTVERSION, then compared 32 sequence bytes and 32 × 64,000 expanded BGRA pixels against the sender’s original data. Cases included an unchanged frame, palette change, motion, stale sequence rejection, a raw combined update and key rollover. The independent C++ regression suite also passed on both systems. See tests/INDEXED.md for coverage.

Node adapters use ssh2 with ephemeral host key and fixture-only none authentication, TCP with Telnet WILL/DO ECHO, and ws. The test bridge passes complete APC streams over a local pipe and re-fragments them into 67-byte pieces before Terminal::feed. It returns snapshots over the pipe for exact comparison. The private pipe delimiter never crosses the network. The native terminal and image decoder run on each OS. These tests exclude the GUI, native network connection manager, production login, WAN latency, throughput, and third-party terminals. WebSocket support here is in the adapter.

From the repository root on Linux with g++, zlib development headers and Node:

    mkdir -p build
    for n in receiver indexed; do g++ -std=c++20 -O2 tests/$n.cpp src/terminal.cpp -lz -o build/$n; done
    build/indexed
    npm ci --ignore-scripts --no-audit --no-fund
    node tests/transports.mjs

On Windows use the same source with the project's LLVM MinGW SDK and static zlib. Run `.\classic-tests.ps1` from the repository root to compile the receiver and decoder test binaries in `build/` along with the rest of the suite. Run build\indexed.exe followed by the npm and node commands above. The fixture SSH server must remain loopback-only.
