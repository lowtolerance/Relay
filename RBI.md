# Render by Instruction in Relay

The **TAF Auto** profile advertises RBI1 alongside IDX1. A cooperating board can send a scene and then update sprites, tiles, shapes, surfaces and sound with ordered drawing and audio instructions. The renderer is bundled in Relay. It runs in a dedicated QuickJS context with memory and time limits. The board supplies data only. Sound respects the user's playback and mute settings.

The [standalone project](https://github.com/lowtolerance/RBI) supplies the encoder, reference decoder and a [draft terminal protocol](https://github.com/lowtolerance/RBI/blob/main/PROTOCOL.md). The experimental TAF and TAF-Retro producers tested here supply raw scene packets. The host must add negotiation, framing and recovery to use those packets in a live session. Keep ANSI and other negotiated modes available for clients without RBI1.

## Try the demo

With Node 24 or newer, run `node demo/example.mjs` from the extracted Windows package or `node example.mjs` from the standalone RBI checkout. Connect Relay via **Raw TCP** to **127.0.0.1** on the printed port with **TAF Auto**. During the 300-frame orbit, press **Ctrl+Shift+I** to see the sequence number and two-byte position. The server returns to text and closes the connection. Stop listening with Ctrl+C in the host shell.

## State and recovery

Each frame can carry up to 64 KiB of opaque application data marked as a snapshot or a delta. The application defines the meaning. Relay's `Terminal::setRbiState` observer receives accepted frames in sequence, even when the display combines updates. Copy any bytes you need before the callback returns. Session recordings omit this field. Only transmit information the viewer is allowed to receive.

A gap, duplicate, bad checksum or failed decode requires a new setup and a complete redraw. Application state alone cannot restore cached drawing resources or the compression dictionary. See [transport.mjs](rbi/transport.mjs) for the sender and [rbi_receiver.hpp](src/rbi_receiver.hpp) for reassembly.

## Text behind a picture and large pictures

Relay lists `VIEW1` in its XTVERSION reply. It means two things.

- A picture can have up to 2,359,296 pixels and 4096 on a side. The renderer may use 160 MiB. Stored surfaces and the native `SURFACE1` decoder keep their earlier limits.
- A host can send `ESC _ RBI1;V;session ST` after its setup to say it can supply the text behind the picture. When someone starts a selection, or copies with nothing selected, Relay sends `ESC _ RBI1;T;session ST`. The host answers with ordinary text output and repeats the same message. Relay then shows that text until the selection is cleared, and Copy uses it. The picture, its frame numbers and its sound carry on, so an animated screen can keep drawing while someone selects.

Hosts that never send `V` are not asked. A full clear, a resize or a scroll still ends the picture, so a host updates the text in place. Recordings accept the larger pictures. Older Relay versions cannot open a recording that contains one.

## Rebuild and test on Windows

Follow the [Windows build instructions](README.md#build-on-windows) with a fresh SDK that includes libopus. The ordinary build uses the checked-in renderer. To regenerate it and run the integration tests, put these pinned source checkouts alongside Relay, or set `RELAY_TAF_ROOT` and `RELAY_RETRO_ROOT` to their absolute paths.

| Producer | Branch | Tested revision |
| --- | --- | --- |
| TAF | experimental/render-by-instruction | [897dcee](https://github.com/lowtolerance/TAF/commit/897dceeb47a5836feb5ad99480a2c9174484a95c) |
| TAF-Retro | experimental/nes-stream | [e7815a1](https://github.com/lowtolerance/TAF-Retro/commit/e7815a193721bc70d29717e20066b15728212657) |

From Relay's root with Node 24 or newer and the SDK installed, run the following commands.

```powershell
npm ci --ignore-scripts --no-audit --no-fund
.\rbi-tests.ps1
```

The script regenerates the engine, checks its hash, builds the client and exercises the terminal, mixer, network and hidden window. The fixtures use synthetic data. No game files, external board, passwords or personal settings are required.

## Verification results

The native receiver matched reference pixel and PCM checksums for all 288 loopback frames. Each test used 16 frames of TAF tiles and stereo synthesis, 16 of shapes and paint, and 16 from TAF-Retro's Game Boy translator driven by synthetic scanlines and audio.

| Platform | SSH | Telnet | WebSocket |
| --- | --- | --- | --- |
| Windows x64 | 48/48 | 48/48 | 48/48 |
| Linux native test harness | 48/48 | 48/48 | 48/48 |

A hidden Win32 test ran Relay's application code over Telnet. All 16 GDI captures matched the expected pixels and the separate offscreen Direct3D 11 captures. The test checked state, silent waveOut submission, mute and return to text. Other checks covered Opus decoder independence, fragmented state, sequence and checksum errors, resize, reset and graphics withdrawal.

These tests cover local compatibility. Live Nightline gameplay, internet latency, physical display timing and listening quality remain unmeasured.
