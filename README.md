# TAF Relay Native 0.11.0

Relay is a native BBS terminal for Windows 10 and 11 on x64. Connect over SSH, Telnet, WebSocket or serial, keep two boards side by side, browse ANSI art and read QWK mail offline. The C++20 client uses Win32 and Direct3D 11. Its local interface runs a bundled TAF layout in QuickJS.

[Build on Windows](#build-on-windows) · [First connection and shortcuts](START-HERE.txt) · [Workspace](WORKSPACE.md) · [Terminal profiles](#design) · [WebSocket and IDX1](WEBSOCKET.md) · [Preview test results](TESTING.md)

This repository contains the source, test fixtures and build scripts for the 0.11.0 preview. The Windows executable and SDK are separate from the source tree.

## Experimental RBI client

This branch adds [Render by Instruction](RBI.md) for graphics, audio and optional per-frame application state. Choose TAF Auto and try the [standalone loopback demo](https://github.com/lowtolerance/RBI). Existing boards keep their existing display modes. The draft requires a cooperating server.

## New in 0.11

- **F8** opens [workspace settings](SETTINGS.md). Try six palettes, a custom accent, four transition durations and the compact board list. Settings can be previewed, saved or discarded.
- TAF timeline easing and transition masks coordinate local fades and wipes with the Direct3D text and image layers. The active terminal, live board colors and artwork keep their original rendering paths.
- **F5** opens the [ANSI art browser](ART.md) with four original works, folder browsing, SAUCE details, VGA previews and a link to the animation player.
- **F3** opens local QWK mail. [Reply to a message](REPLIES.md) with R, queue it with F9, then export the Outbox to a new .REP file. Posting is a separate step on the board.

## New in 0.10

- [TAF interface](WORKSPACE.md) with keyboard and mouse controls, responsive panes and original pixel artwork. The JSX and native engine are bundled in the executable.
- [Board discovery](DISCOVERY.md) with local search, favorites, filters and a starter catalog of 13 BBSes.
- [QWK mail](QWK.md) with a preview pane, full text search, conference filters, thread navigation and a sample packet.
- [Menu scripting](SCRIPTING.md) with a review screen, prompt checks, conditional branches, bounded repeats, pause and cancellation.

## New in 0.9

- [Board cards](DIRECTORY.md) show artwork, time online, last call and traffic. Last screens require opt-in and are encrypted under your Windows login.
- **Split view** keeps two sessions visible. Use Ctrl+Shift+X or Y to arrange them, K to switch focus and Z to return to one pane, holding Ctrl+Shift throughout.
- [Nine connection modes](CONNECTIONS.md) include native WS and WSS, Telnet over TLS, RLogin, serial and raw TCP with optional TLS.
- [Board preferences](PREFERENCES.md) include function key assignments, opt-in shared shortcuts, text macros and display and sound overrides.
- [ANSI gallery](GALLERY.md) plays local animations and reads SAUCE credits. Open with Ctrl+Shift+A. The bundled Signal artwork also appears on the directory card.

## New in 0.8

- **[SyncTERM directory import](IMPORT.md)** previews compatible SSH and Telnet entries, detects duplicates and backs up the destination before importing. A directory holds 1,024 boards. You can try the included Relay-Examples.lst without sharing a personal directory.
- **[SSH public-key authentication](SSH-KEYS.md)** associates a local key file with an account and a trusted server fingerprint. A selected key takes precedence over password authentication. Unlock encrypted keys locally on each call.
- **[Login scripts](LOGIN.md)** now support 12 steps, alternate prompts, forward branches, optional actions, per-step timeouts, waits and delays. Existing 0.7 login steps remain readable. Scripts cannot execute local commands.
- **[Transfer manager](TRANSFERS.md)** opens with Ctrl+Shift+J and tracks each open tab. Start transfers, inspect results, cancel a selected job or jump to its tab. The manager retains up to 192 finished transfers for the lifetime of the window.

## Features introduced in 0.7

- **Tabbed calls** share one Win32 frame. A tab owns a connection, terminal, input state, scrollback, recorder and renderer. Inactive tabs continue parsing. Updates signal unread activity without forcing presentation. Close individual calls, switch via Ctrl+Tab or use Ctrl+Shift+T to open a fresh tab. Each window accepts 12 tabs.
- **[Saved passwords](VAULT.md)** use Windows current-user DPAPI. SSH and subsequent BBS passwords have distinct records. Automatic use requires an explicit choice and a previously verified host key. A saved host key change fails closed. Telnet and interactive SSH challenges never receive saved passwords.
- **[Login automation](LOGIN.md)** matches decoded prompt lines per account. An ordered sequence can answer pauses, send public handles and commands or request a separate saved BBS password. Manual input cancels it. Ctrl+Shift+P pauses or resumes.
- **[Session recordings](RECORDING.md)** retain inert screen frames with an indexed timeline. Use Ctrl+Shift+B to record after sign-in and Ctrl+Shift+O to open a file in a free tab. Files contain unencrypted display content. Stop before handling sensitive material.

## Features introduced in 0.6

- The [RIP profile](RIP.md) draws ANSI text windows over menus, supports radio and checkbox groups and prompts for form input. Associate a local [icon pack](ICONS.md) with a host and port from the directory.
- The [audio mixer](AUDIO.md) streams [MIDI](MIDI.md) and tracker files from a memory-only cache. Playback begins only when the user enables board sound.
- **Connection management** adds named boards, groups, pinned favorites, search, save without connecting and redial. Metadata lives in a separate Labels section, preserving older connection records. The most recent settings for the same endpoint and account replace its existing entry. At capacity, remove an entry before adding another. A new board never silently replaces an unrelated one.
- **Screen export** adds PNG, UTF-8 and ANSI [captures](CAPTURE.md). The PNG uses Relay's own render target.
- **TAF** adds an explicit 16-color text profile and Ctrl+Shift+I session details. The report identifies visible IDX1 frames and their sequence, image size, input modes, sound commands, received payload, display updates and deferred presents. The status bar distinguishes indexed graphics from other bitmaps.

The optional [Nightline example](tools/nightline-audio/README.md) includes a caller-initiated CTerm playback adapter and a transport test.

## Design

The application is C++20 with Win32 controls and a Direct3D 11 renderer. Each session has a worker for transport, escape sequences and image decompression. Both visible panes share the native window message loop and retain independent rendering surfaces and presentation retry timers. Local input signals the worker. The UI receives a coalesced notification and swaps in the latest published snapshot. This keeps an overloaded display from queueing a separate paint for every network packet. Intermediate paints can be skipped while the parser still processes the stream in order.

The GPU uses a packed cell texture, a cached glyph atlas and a shader for the grid. It updates the range of changed rows. Block graphics use cell-aligned masks. Opaque graphics covering the entire grid can skip the text draw. The renderer also supports Direct3D WARP and software drawing through GDI. Vertical sync starts disabled. Right-click to enable it.

| Directory profile | Advertised terminal | Main use |
|---|---|---|
| TAF Auto / Kitty | xterm-kitty | TAF discovery, UTF-8, truecolor and direct bitmap display |
| TAF / UTF-8 text, 16 colors | xterm | Text-only fallback, no bitmap capability advertisement |
| Truecolor / UTF-8 | xterm-direct | Truecolor text |
| 256 colors / UTF-8 | xterm-256color | Indexed text |
| ANSI 16 / CP437 | ansi-bbs | Classic DOS boards |
| PETSCII / Commodore and Text start | petscii | Upper/graphics or lower/uppercase at 40 × 25 |
| ATASCII / Atari | atascii | Inverse and control graphics at 40 × 24 |
| RIP / ANSI graphics | ansi-bbs | [RIPscrip menus](RIP.md), mouse regions, button hotkeys and drawing |
| CTerm / CP437 + audio | cterm | DOS graphics, CTerm identification and [sound effects](AUDIO.md) |
| DEC / VT100, VT220 and VT320 | vt100, vt220, vt320 | [DEC line sizes and reports](DEC.md), C1 and national sets on VT220/320 |

Each call uses its own tab. Use Ctrl+Shift+N to open another window. The directory stores the encoding, transport and grid for each board. Scrollback is bounded by 8,192 lines and 1,048,576 cells. See [EMULATION.md](EMULATION.md) for terminal behavior and sound, [VISUAL.md](VISUAL.md) for the renderer and [TRANSFERS.md](TRANSFERS.md) for transfer details and independent peer testing.

The TAF path supports direct Kitty RGB and RGBA, zlib, chunking, placement, replacement, deletion and indexed frames. Images are opaque. The decoder limits images to 524,288 pixels each and 16 images totaling at most 1,048,576 pixels. SSH supports public keys, passwords and keyboard-interactive authentication. SSH agent authentication remains outside this release.

## Build on Windows

Use x64 Windows with PowerShell, Git, curl.exe, tar.exe and Node 24 or newer. Start in a writable folder with space for the checkout and a sibling `sdk` directory. Node unpacks Zstandard archives during setup. The terminal itself uses native Windows libraries plus statically linked dependencies.

```powershell
git clone --branch experimental/rbi https://github.com/lowtolerance/Relay.git
Set-Location .\Relay
.\tests\win-deps.ps1
.\build.ps1
Copy-Item .\assets\*.ans, .\assets\Northstar.qwk, .\Relay-Example.relay, .\Relay-Examples.lst -Destination .\build\
.\build\TAF-Relay-Native.exe
```

The optional copy step puts the four ANSI works beside the executable for F5 and makes the example mail, script and directory easy to find. To rebuild, run `.\build.ps1` from the repository root.

The setup script checks the pinned SHA-256 digests of LLVM-MinGW 20261215 and the MSYS2 UCRT64 packages for libssh2, OpenSSL, zlib, libxmp and Opus. It also checks QuickJS 2025-09-13-2. It creates a sibling sdk directory. Run it once in a fresh environment. Use a fresh SDK folder if the existing one lacks Opus. The normal build reads the included TAF reference streams and writes build\TAF-Relay-Native.exe. A TAF checkout is unnecessary for this step.

## Quick checks

From the repository root, run the bundled TAF interface and audio adapter tests with Node 24 or newer. They use local fixtures and require no npm installation or live board.

```sh
node --test tests/taf-ui.mjs tools/nightline-audio/test.mjs
```

For Linux checks, see the [IDX1 decoder tests](tests/INDEXED.md) and [isolated connection tests](CONNECTIONS.md#reproduce-the-isolated-checks).

## Run the Windows tests

Run the classic regression suite in an interactive Windows desktop session. It builds Relay and runs isolated terminal, transfer, mixer, silent output device, Direct3D and Win32 window tests. The network test drivers are separate from the release executable. No external board is called by the suite. Use -DeferWindow in a non-interactive session to skip window, graphics and device tests.

```powershell
npm ci --ignore-scripts --no-audit --no-fund
.\classic-tests.ps1
node tests/compat.mjs build/board.exe
.\pair-tests.ps1
node tests/music.mjs build/board.exe
node tests/session.mjs build/session.exe
node tests/session.mjs build/session.exe --key
node tests/key_pair.mjs build/key_pair.exe
node --test tools/nightline-audio/test.mjs
```

To test the native Save dialog, run build/hub.exe with `--dialogs` from a fresh disposable working directory. It exports one fictional reply into that directory.

For an offline capture, run the hub test from an empty, disposable working directory. It uses the assets directory next to build. With `--tour` it writes a silent sequence of native surface frames in tour.dat. The file starts with the width and height as little-endian 32-bit integers. Each record contains two 32-bit integers giving the 30 Hz hold count and compressed byte count, followed by the zlib-compressed XOR difference from the previous BGRA frame. The initial previous frame is zero. The test advances the local animation clock at prescribed times. It does not record the desktop.

The dual-session check uses a fresh local folder named dual or dual-key and ephemeral loopback ports. Use an empty private working directory and absolute script and executable paths for successive runs. The fixture authenticates synthetic SSH and site passwords, answers fragmented public prompts on both transports, exercises tab input routing, records both displays, and compares live and replayed Direct3D pixels and checks two concurrent XMODEM downloads through the file manager. The --key variant uses a temporary Ed25519 key and opens a split view. It sends distinct F1 macros and checks that only the opted-in test board receives a preview. The separate key_pair test covers 16 positive and negative cases on loopback. The manual form of `tests/session.cpp` can publish private screens in its working directory. Use only with authorized test accounts in an isolated folder and remove the entire folder afterward. Both test drivers override Local AppData. The Windows release contains no QA control features.

The optional compat.mjs check uses six short-lived connections and plays short WAV, XM, S3M and IT test effects. It exercises the RIP click and hotkey messages, a VT320 cursor report and CTerm negotiation, cache and audio notifications. It requires a working unmuted default device and reads only the test process's audio session peak. It runs on loopback with Node 24 or newer.

The manual board driver is intended for QA only. Use a separate empty private working directory for every launch. It publishes a screen snapshot there, which may contain private text, reads local actions from that folder, and exits after seven minutes. Remove the folder after testing. Never run it in a shared folder. In SSH mode it reads a password on standard input and requires a matching host fingerprint. Incoming ZMODEM needs an explicit arm action. The automated upload action accepts only loopback and generates its own RETURN.BIN fixture. The test builds are excluded from the Windows package.

The music suite exercises MIDI and MOD from a loopback board with the same cache and channel status calls on both SSH and Telnet. It requires the ssh2 module and opens one Relay window for each combination. All sound fixtures are generated in code.

The pair suite connects two Relay network workers through ephemeral loopback sockets, for both SSH and Telnet. It never uses saved connections or real credentials. The optional older TAF-specific transport and timing fixtures require a compatible lowtolerance/TAF checkout.

```powershell
$env:RELAY_TAF_ROOT = (Resolve-Path ..\taf).Path
.\build.ps1 -Test
```

The fixture uses an ephemeral key and binds to 127.0.0.1 on OS-selected ports. The window test redirects the profile to a new subdirectory of build. It creates hidden windows and uses the same production keyboard, configuration, network, frame and rendering code. The two timing workloads are part of the test harness. The application can run the component benchmark independently with `--benchmark`.

To regenerate the reference streams after intentionally changing TAF, use `node tests/workloads.mjs` with RELAY_TAF_ROOT set. This rewrites the three .taf files under assets. The included original coast.rgb image provides the opening screen.

## Linux build and verification

For cross-compilation, use the matching [LLVM-MinGW Linux toolchain](https://github.com/mstorsjo/llvm-mingw/releases/download/20261215/llvm-mingw-20261215-ucrt-ubuntu-22.04-x86_64.tar.xz), SHA-256 `7f4e94c4c3a22644d55d161c15c3c0cb4aae2373a83af87e460bb8c0af7058be`. Extract it into ../sdk/llvm with the first path component stripped. Extract the ucrt64 trees from the five MSYS2 archives identified in tests/win-deps.ps1 into ../sdk, verifying the same hashes. Verify the QuickJS archive against tests/win-deps.ps1. Extract it to ../sdk/quickjs with the first path component stripped. Run `bash build.sh` from the repository root. The SDK variable can override ../sdk.

Portable checks require a C++20 compiler, libssh2, OpenSSL, libxmp and zlib development files. The network fixture also needs the same TAF checkout and ssh2 package as above.

```bash
mkdir -p build
g++ -std=c++20 -O3 -Isrc tests/vt.cpp src/terminal.cpp -lz -o build/vt
build/vt assets/bitmap.taf
g++ -std=c++20 -O3 -Isrc tests/bench.cpp src/terminal.cpp -lz -o build/perf
build/perf
g++ -std=c++20 -O3 -Isrc tests/network.cpp src/terminal.cpp src/network.cpp -lssh2 -lssl -lcrypto -pthread -lz -o build/network
RELAY_TAF_ROOT="$PWD/../taf" node tests/network.mjs build/network
```

Keep the [third-party notices](THIRD-PARTY.txt), [font notices](FONT-LICENSES.txt), [TAF license](TAF-LICENSE.txt), [QuickJS license](QUICKJS-LICENSE.txt) and [winpthreads license](WINPTHREAD-LICENSE.txt) with the relevant components and executable. The SDK, installed npm dependencies and user settings are excluded.

## Experimental 1.7

[TAF Indexed specification and sender](indexed/README.md) · [Relay reference tests](IDX1-TESTS.md)
