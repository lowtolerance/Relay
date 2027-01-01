# Relay terminal profiles

The terminal parses a byte stream on the network worker. The renderer receives row revisions, decoded cells and immutable bitmap snapshots. Incoming terminal commands cannot open a local image file or fetch a URL.

## Traditional boards

| Directory choice | Supported behavior |
| --- | --- |
| ANSI 16 / CP437 | DOS graphic characters, ANSI foreground intensity, iCE-style bright backgrounds, line and block characters, form feed clear |
| PETSCII | C64 upper/graphics and lower/uppercase sets, 16 pen colors, reverse video, home, clear, delete, insert, return and cursor movement |
| ATASCII | Standard graphics, high-bit inverse, display escape, tab controls, cursor movement, erase, insert and delete |
| RIP / ANSI graphics | RIPscrip menus and drawing at 640 × 350 with a 16-entry EGA palette |
| TAF / UTF-8 text, 16 colors | UTF-8 and a 16-color palette without Sixel, Kitty bitmap, IDX1 or inline PNG support |
| CTerm / CP437 + audio | Explicit CTerm identification, DOS text and Sixel, opt-in ANSI and sample playback |

PETSCII and ATASCII use Unicode representations of the symbols. Symbol availability varies with the font. PETSCII shift changes subsequent text. Neither profile simulates a whole vintage computer or its screen editor. Choose the 40-column grid when calling a 40-column service.

The RIP profile recognizes a RIP detection request and replies with RIPSCRIP015400. It supports interactive regions, button labels and hotkeys. Commands have a 32 KiB line limit and a drawing budget. See [RIP.md](RIP.md) for the supported subset and input restrictions.

## DEC and xterm

The VT profiles handle margins, cursor and keypad modes, scrolling, origin-relative reports, double-width and double-height lines and protected cells. VT220 and VT320 modes support 8-bit C1 controls, Latin-1 and national replacement sets. See [DEC.md](DEC.md) for details. Use an xterm profile for UTF-8.

UTF-8 keeps up to two nonspacing marks on the preceding cell, including wide glyphs. This does not provide complete complex-script shaping or emoji cluster layout. OSC 8 retains HTTP and HTTPS targets through scrolling and rejects non-web schemes, raw control characters, non-ASCII URLs and targets over 2,048 bytes. It uses a bounded link table per connection. OSC 52 clipboard writes are ignored.

## Graphics

Sixel DCS strings support raster dimensions, RGB or HLS palette registers, run lengths and overlaid color planes. iTerm2 OSC 1337 accepts a single in-band File payload with inline=1 containing an 8-bit non-interlaced PNG. It handles cell, pixel and percent size hints, validates chunk CRCs and flattens transparency onto the current background. JPEG, animated or multipart file transfers, remote file references and complete Sixel scrolling or aspect-ratio semantics are outside this version. Display area is constrained to available cells. Scrolling or resizing clears placed images. Sixel and PNG strings are limited to 1 MiB encoded, 524,288 pixels per image and the terminal's existing image count and pixel limits. Kitty and the TAF indexed path retain their own validated packet handling.

## Audio parsing

The default CTerm music introducers are CSI | and CSI N. CSI = 0 M enables the first only. CSI = 1 M restores the default. CSI = 2 M additionally enables the ambiguous unparameterized CSI M introducer, which otherwise means delete line. A music string ends with SO. The parser limits music to 4,096 characters and dispatches SyncTERM audio APC messages up to 2 MiB to the sound backend. Actual playback depends on backend and local settings.

## Verification

From the repository root, build the portable test with a C++20 compiler and zlib.

```sh
g++ -std=c++20 -O2 tests/emulation.cpp src/terminal.cpp -lz -o emulation
./emulation
```

Protocol references include the [SyncTERM CTerm manual](https://syncterm.bbsdev.net/cterm.html), [RIPscrip 1.54](https://files.mpoli.fi/pub/unpacked/software/programm/pascal/ddplus71.zip/_riplink.zip/ripscrip.doc), [PETSCII mapping](https://en.wikipedia.org/wiki/PETSCII) and [ATASCII mapping](https://en.wikipedia.org/wiki/ATASCII).

## Windows integration

The C64 profiles pick a 40 × 25 grid and differ only in their initial character set. Choose Text start for lower/uppercase until the board sends a shift. The Atari profile selects 40 × 24. Both profiles translate arrows, Home, Backspace and Return. DEC and CP437 input use their selected single-byte encodings. The xterm and ANSI profiles advertise Sixel in the primary device attributes reply. CP437 can receive Sixel with Kitty disabled. TAF Auto and Truecolor accept iTerm2 PNG and direct Kitty. The 256-color profile accepts Sixel.

Choose CTerm / CP437 + audio for hosts that use CTerm identification. Relay reports version 1.329 in this profile and advertises Sixel and mouse support in the extended reply. The audio switch remains independent. Enable it before dialing for sound discovery. The worker accepts individual audio messages of up to 1,100,000 bytes. See [AUDIO.md](AUDIO.md) for the supported subset and limits.

Search runs from the newest row toward older rows, wraps, and uses ordinal case-insensitive matching within one row at a time. Copy uses the original Unicode cells. Alt-drag preserves rectangular spacing. Shift overrides board mouse capture. The current display and scrollback remain available after hangup until you return home or place another call.
