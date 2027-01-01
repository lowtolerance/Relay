# Relay Native 0.11.0 connections

Pick the protocol that the board advertises. Use the operator's port number if it differs from the directory default. Enter a hostname or IP address in **Host** and a number in **Port**. WS and WSS can also take a path after the host. See [WEBSOCKET.md](WEBSOCKET.md) for WebSocket details.

| Protocol | Default | What crosses the connection |
| --- | --- | --- |
| SSH | 22 | Encrypted shell with SSH host key verification |
| Telnet | 23 | Plaintext Telnet, including terminal type and window size negotiation |
| Telnet TLS | 992 | Telnet inside a verified TLS connection from the first byte |
| Raw TCP | 23 | Plaintext byte stream, including literal 0xFF |
| Raw TLS | 443 | Verified TLS byte stream, including literal 0xFF |
| RLogin | 513 | Plaintext BBS login handshake followed by raw terminal bytes |
| WS | 80 | WebSocket frames over plaintext HTTP upgrade |
| WSS | 443 | WebSocket frames over verified TLS |
| Serial | 115200 baud | Local Windows COM port, 8N1 |

**Protect your credentials.** Telnet, RLogin, WS and Raw TCP expose everything you send to anyone who can observe the connection. Use SSH or a verified TLS endpoint when available. The saved password and SSH identity features stay on SSH. The serial link itself provides no encryption.

## Direct TLS

For a board that advertises encrypted Telnet, choose **Telnet TLS**. Use **Raw TLS** only when the board expects a plain byte stream inside TLS. The client never issues a STARTTLS command. It requires TLS 1.2 or later, checks the certificate chain and verifies the configured DNS name or IP address. DNS names also select the server certificate through SNI. Enter the board's certified hostname if its certificate does not include the IP you used.

OpenSSL uses certificates from the Windows ROOT store on Windows and its default verification paths in Linux tests. A failed verification ends the connection before terminal traffic starts. There is no override or automatic retry in plaintext.

## RLogin

Set **Remote user** to the handle expected by the board. A blank field uses `guest`. The client sends a fixed local identifier `Relay`, your remote handle and the selected terminal type with a nominal speed of 38400. It never reads your Windows account name for this handshake. A nonzero acknowledgment rejects the session.

The client uses an ordinary outbound TCP port. Some legacy Unix servers require a privileged source port and may refuse the connection. Servers can request the window size with the RFC 1282 urgent flag. Relay then reports the current rows, columns and pixel dimensions, and sends updates when they change. RLogin uses raw flow control for BBS traffic. It passes through Ctrl+S, Ctrl+Q and tilde sequences. Use the normal disconnect command to leave.

## Serial

Choose **Serial** and enter the actual device name shown by Device Manager, such as `COM12`. The **Baud** field replaces the TCP port. Choose the rate configured on your modem, serial bridge or other terminal device. Relay accepts COM1 through COM256 and 50 to 4,000,000 baud, subject to driver support. Local device paths and network shares are rejected. Only one program can hold the port at a time.

The port uses eight data bits, no parity, one stop bit, DTR and RTS enabled, and no hardware or software flow control. The port opens directly. If you use an external modem, enter any necessary dialing commands in the terminal. Relay preserves binary bytes and requests restoration of the previous settings when the port closes. Display speed simulation is separate from the actual serial line rate.

## Reproduce the isolated checks

Run from the repository root with Node available. No npm dependencies, existing certificates, live servers, accounts or COM devices are required.

On Linux with OpenSSL 3 or newer and libssh2 development files installed, run

    mkdir -p build
    g++ -std=c++20 -O2 -Isrc tests/connections.cpp src/network.cpp -lssh2 -lssl -lcrypto -pthread -o build/connections
    node tests/connections.mjs

For a Windows test build, use the SDK flags and libraries in `build.ps1`. Compile both sources together, in a separate executable, with `-DRELAY_CONNECTIONS_TEST`. This test-only switch replaces the Windows ROOT reader with a private fixture trust file for the child process. Leave the switch out of application builds.

    & $cxx @opts -DRELAY_CONNECTIONS_TEST tests/connections.cpp src/network.cpp -o build/connections.exe @libs
    node tests/connections.mjs build/connections.exe

The tests create short-lived certificates in memory and put only the public trust certificate in a temporary directory. The runner checks negotiated Telnet options across split records, raw binary streams, WSS, DNS and IP verification, hostname mismatch, untrusted certificates, plaintext refusal, RLogin success and denial, urgent window reporting, resize, input validation and the SSH credential boundary.

On Windows, a local named pipe exercises the serial worker's overlapped reads, writes and cancellation. This check does not exercise a COM driver, line signals, physical loopback or a modem. To test actual hardware, use an isolated loopback adapter on a known test port and confirm that typed characters return once at the intended line speed.
