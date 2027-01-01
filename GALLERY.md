# ANSI gallery

Press **Ctrl+Shift+A** in Relay. The gallery opens in a separate window, so you can keep your current call connected. Its first piece, **Signal**, is an original 80 × 25 CP437 animation. Watch the skyline appear and the relay tower pulse, or press **End** to see the final frame.

**Open** lets you choose up to 128 local files at once. Each selection replaces the previous list and keeps Signal at the beginning. Static art opens at the first available page. Files with the SAUCE ANSiMation type begin playing automatically. **Info** shows the artist, group, date, declared font and a preview of any SAUCE comments.

| Action | Control |
| --- | --- |
| Choose files | Ctrl+O |
| Previous or next artwork | Left or Right |
| Pause, resume or replay | Space |
| Change playback speed | B or click the baud rate |
| Rewind or finish | Home or End |
| Jump to a point | Click the timeline |
| Read a tall piece | Mouse wheel, Page Up or Page Down |
| View credits and controls | F1 |
| Close the gallery | Escape |

The six speeds range from 1,200 to 115,200 baud. Playback starts at 19,200 baud and uses ten bits per displayed stream byte. Timing follows the sanitized stream, so it approximates a modem connection. Seeking backward rebuilds the terminal from the beginning. Your active BBS connection and its speed stay unchanged.

## File support

Relay reads local `.ans`, `.asc`, `.diz`, `.nfo` and `.txt` files up to 2 MiB. Use DOS CP437 encoding. The gallery accepts SAUCE 00 character files of type ASCII, ANSI and ANSiMation. It reads the declared width up to 320 columns and shows up to 50 rows at once. Files without dimensions start at 80 × 25. The terminal retains up to 8,192 rows or 1,048,576 cells of scrollback, whichever fills first. Large files may lose their earliest rows.

The viewer uses Relay's VGA font, ANSI cursor and erase controls, color attributes and bright iCE backgrounds. The SAUCE font name is informational. The gallery omits device queries, sound, external graphics and links. It has no network or terminal send callback. It rejects Windows shares, junctions, links, cloud placeholders, malformed SAUCE comment blocks and excessive redraw workloads.

Board art in the dialing directory uses a reduced VGA rendering of the first available page. The directory can display it without reopening the original file.

## Verification

Run the parser and playback checks from the repository root.

```sh
g++ -std=c++20 -O2 -Isrc tests/gallery.cpp src/terminal.cpp -lz -o /tmp/relay-gallery
/tmp/relay-gallery
```

The Windows test uses the same renderer, terminal, resources and system libraries as Relay. Link `tests/gallery.cpp` as a console program with a standard `main`. It opens a native gallery, checks playback commands and aspect ratio, plays Signal to the end using the window timer and closes the viewer.
