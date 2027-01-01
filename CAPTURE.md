# Saving a terminal screen

Select a screen export command, choose a location and keep the extension shown in the dialog. Relay takes a snapshot when you invoke the command. Later updates from the BBS do not change the saved file. Replacing an existing file requires a separate confirmation with **No** selected by default.

| Format | Contents |
| --- | --- |
| UTF-8 text (.txt) | Visible text rows with Windows line endings and trailing spaces removed. |
| UTF-8 ANSI art (.ans) | Colored cells, including blank backgrounds, with 24-bit foreground and background colors, bold, italic, underline and strikeout. Use a UTF-8 truecolor viewer at the original column width. Legacy CP437 viewers may display incorrect glyphs. |
| PNG image (.png) | Terminal graphics, text, active font, cursor and renderer effects at the terminal surface's pixel dimensions. |

Text and ANSI exports omit image-covered cells, link destinations, interactive actions and scrollback outside the current view. They replace embedded controls, malformed Unicode and directional overrides with replacement characters. The ANSI writer generates only color and style commands. The PNG exporter renders the current terminal frame into Relay's own Direct3D or software surface. It never reads the desktop, windows above Relay, application chrome or mouse pointer. Temporary selection highlights and pressed-button overlays are outside the terminal frame.

Visible information, including any credentials echoed by the remote system, may appear in a capture. Review saved files before sharing them.

## Limits and checks

PNG export is limited to 16,777,216 pixels with each dimension at most 16,384. Text formats accept up to 1,048,576 cells. Saving writes and flushes a temporary file beside the selected destination before publishing it. If a new file appears at a previously unused name, Relay refuses to replace it.

Run the portable format checks in the native folder with zlib available.

```sh
g++ -std=c++20 -O2 tests/capture.cpp -lz -o /tmp/relay-capture
/tmp/relay-capture
```

The tests decode PNG scanlines and verify channel order, chunk checksums and exact RGB pixels. They also check UTF-8 output, hidden content, controls and ANSI formatting. The Windows test additionally renders a hidden terminal surface, checks image placement and exercises file creation, refused replacement and confirmed replacement.
