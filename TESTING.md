# Relay 0.11.0 verification

**December 30, 2026 · Private Windows x64 preview**

The application compiled on Windows and cross-compiled on Linux with the same SHA-256 digest.

```text
a5d514c19a81922569443a6e306384afd75b46df1f5034d7ea92f51d9df0ea94
```

The application uses Win32, Direct3D 11 and a fixed local TAF bundle executed in QuickJS. It is unsigned. The test build uses the application’s own window procedure, resources, session code and renderer under temporary profiles. The shipping executable includes no QA command channel. Its offscreen benchmark was also run directly on Windows.

## This wave on Windows

| Area | What passed |
| --- | --- |
| Local interface | Navigation, search, filters, favorites, direct route selection, compact and split panes. Eleven bundle tests also passed in Node on Windows and Linux. |
| Settings | Windows preference tests covered 1,296 profile combinations, malformed values, edit conflicts, saving and reset. The window test saved Orchid with a 260 ms wipe, read it from disk, previewed a custom hex accent, canceled it and returned to the saved theme. |
| Motion | A Windows window rendered both the TAF fade and wipe with 788,800 pixels captured per checked frame. The test sampled the midpoint and end, then switched off motion and verified immediate navigation. System reduced-motion support is coded. The Windows system preference itself was left untouched. |
| Art | Four local originals loaded. Tests exercised full-color VGA previews, SAUCE metadata, cached rendering, search, sorting, nonrecursive folder browsing, invalid files, size limits and a separate gallery player. The window test selected Meridian, toggled credits, filtered for Tidal and opened it in the player. |
| QWK | The real window opened the fictional Northstar packet, hid private excerpts, navigated parent and reply links, composed a reply, queued it, edited it and exported it. Independent decoding verified a 500-byte ZIP containing NORTH.MSG, the GUEST to MARA address, area 12, parent 407 and the edited text. |
| REP writer | Independent checks on Windows and Linux covered record offsets, lengths, CRC, CP437, conference numbers, private flags, packet identity, reply limits, refused control recipients, unsupported netmail and exclusive file creation. |
| Compatibility | The separate Windows tests passed tabs, keyboard phases, dialogs, capture, gallery, saved credentials, login, preferences, sound output, visual rendering, RIP interaction and DEC reports. |

The native Save dialog was tested both ways. Canceling kept the reply queued and wrote no file. Selecting a fresh path created NORTH.REP and cleared the queue. The first automation pass could only exercise Cancel because it could not find the filename control. The updated test locates the field inside the test process’s own dialog and checks the full destination before accepting it.

The [reply guide](REPLIES.md) describes the export limits. The queue is in memory until export and the archive is unencrypted. These tests did not upload a packet, post on a board or verify acceptance by a particular mail door.

## Live desktop connections

Two simultaneous split-pane calls were tested at a time with VSync off. An existing test account was used for Nightline SSH with a pinned host key. The Telnet runs used public entry screens or guest prompts. No Nightline password was sent over Telnet.

| Service | Protocol | Bytes received | Recorded interval | Initial replay |
| --- | --- | ---: | ---: | --- |
| Nightline | SSH 22 | 37,919 | 3.773 s | Exact |
| Vertrauen | Telnet 23 | 12,314 | 3.771 s | Exact |
| Nightline | Telnet 23 | 43,911 | 3.835 s | Exact |
| The Windows Source | Telnet 2323 | 2,555 | 3.832 s | Exact |

Each comparison checked the visible text and all 100,000 pixels of the tested pane against the initial recorded frame. The raw character streams differed on both Nightline calls. The recorder intentionally strips concealed cells and characters under images. Visible text matched after independently applying those rules. The Nightline SSH screen and The Windows Source remained static during their short recorded intervals. The tests checked replay seeking to the end as well. These are short connection and compatibility checks.

The loopback tests used synthetic boards and isolated credentials. Both SSH-key and password session pairs passed, including simultaneous XMODEM downloads, login gating, macros, script review isolation and replay. The paired worker tests transferred 8,192 bytes per case using XMODEM, YMODEM, YMODEM-G, ZMODEM resume and Kermit over both SSH and Telnet. The desktop verified 32 synthetic IDX1 snapshots per transport over SSH, Telnet and WebSocket. Programmatic audio checks included test pulses, tracker formats, MIDI, cache behavior and the Windows output device. There was no listening assessment.

## Timing and capture

The desktop averaged **7.72 ms** for the embedded TAF board layout and native cell handoff over 40 warm renders of a fixed one-row board list in a 115 × 32 window. The skyline was cached. The Linux comparison took 6.73 ms. These timings exclude presentation, network input and terminal decoding.

| Windows executable benchmark | Median | p95 | p99 |
| --- | ---: | ---: | ---: |
| ANSI 120 × 40 parse and snapshot, 600 samples | 658 µs | 987 µs | 1,009 µs |
| Kitty 320 × 200 decode and snapshot, 600 samples | 559 µs | 831 µs | 867 µs |
| D3D11 single-row update and readback, 120 samples | 167 µs | 201 µs | 441 µs |
| D3D11 texture upload, scale and readback, 120 samples | 253 µs | 360 µs | 539 µs |

The GPU benchmark runs offscreen. It does not measure compositor scheduling or input latency.

The silent tour uses 76 captures of Relay’s Direct3D surface from Windows at 1160 × 680 with a synthetic profile. The test advances the animation clock at selected times. Still frames are held to make the 17.23-second tour readable. The 30 fps H.264 video demonstrates the workflow. Its playback rate is independent of desktop frame rate.
