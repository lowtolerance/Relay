# Interactive RIPscrip in Relay

Select the RIP profile for a board offering RIP menus. A scene is a 640 × 350 indexed canvas scaled to the terminal surface. Click a menu item, type its assigned letter, or press Enter for a default button. The newest overlapping region wins. The board determines what each button sends. A click can submit a board command immediately.

## Text windows

A board can place an ANSI prompt over its artwork or below a graphical menu. Characters, cell backgrounds and graphics paint the same surface in arrival order. If a text window overlaps the artwork, erasing or scrolling text also affects that part of the picture. The graphics viewport clips drawing independently.

The initial text area is 80 × 43. The `w` command selects inclusive text coordinates, wrapping and cell size. Sizes 0 through 4 select 8 × 8, 7 × 8, 8 × 14, 7 × 14 and 16 × 14 cells. For example, `!|w000M270O12|e` sets up the last three lines of an 80 × 25 display. The all-zero window hides text. Redefining the same bounds and size preserves the cursor, even if the wrap flag changes.

ANSI support includes 16-color attributes, cursor movement and reporting, save and restore, line and character edits, tab, wrapping and scrolling. The text is rasterized with embedded VGA and EGA glyphs. Copy and search operate on the ordinary terminal grid and do not recover words from a RIP image. A full ANSI display clear exits a legacy graphical menu unless the board set an explicit window. Inside an explicit window it clears the text area in the current ANSI background.

## Buttons and forms

Radio choices select one option in their group. Checkboxes toggle independently. Pressed choices use an available matching hot icon or an inverted rectangle. A selected option alone sends nothing. The board can combine selected values into a submit command with a one-level group reference. For instance, radio choices `[1:]A` and `[1:]B` supply the value for `$?1$`. Selected checkboxes concatenate in creation order.

Relay asks for text when the user activates a command referencing a field. A `1D` definition can supply the question, initial value, required flag and width. For example, a field defined as `!|1D00200CITY,20:?City?London` appears when activating a command using `$CITY$`. Undefined identifiers show a generic prompt. Repeated references within a command share the same answer.

Treat prompt text as coming from the board. Avoid entering passwords or private information in these forms. Canceling the prompt sends nothing. Relay handles values as literal printable ASCII and discards them after submission. It ignores requests for persistent storage, unattended submission and access to local information.

## Command coverage

| Commands | Behavior |
|---|---|
| `w`, `e`, `g`, `H`, `>` | Text-window definition, clear, local cursor addressing, home and erase to end of line. |
| `1M`, `1K`, `*` | Viewport-relative hot regions, deletion and scene reset. Regions retain screen coordinates when the viewport moves. |
| `1B`, `1U`, `1D` | Fixed and dynamic buttons, bevels, labels, accents, hotkeys, Enter defaults, selection groups and text fields. |
| `1C`, `1P`, `1I`, `1W` | Scene clipboard, icon buttons and in-memory icon operations. See [ICONS.md](ICONS.md) for optional local icon packs. |
| `v`, `E`, `c`, `a`, `Q`, `W` | Graphics viewport, erase, drawing color, palette edits and XOR. |
| `X`, `L`, `R`, `B`, `C`, `A`, `O`, `V`, `o`, `Z` | Points, lines, boxes, circular and elliptical arcs, filled ellipses and segmented cubic Bézier curves. |
| `=`, `S`, `s`, `P`, `p`, `l`, `F` | Line masks and thickness, twelve standard fills, custom patterns, polygons, polylines and bounded four-way flood fill. |
| `m`, `T`, `@`, `Y` | Positioned labels using the embedded VGA bitmap with optional magnification. |

This is a subset of RIPscrip 1.54. Stroke fonts, exact RIPterm styling, pick lists, chained templates, active variable commands, filesystem queries and scripted transfers are unsupported.

## Input and resource limits

RIP lines start with `!|` at a line boundary. Inline sequences use SOH or STX followed by a vertical bar. Continuation lines and escaped delimiters are supported. A line is limited to 32 KiB and has a drawing budget. Oversized drawings may be incomplete.

A scene holds up to 128 regions and 32 variable definitions. One action can request up to eight distinct fields of 1–60 characters each. Both the template and submitted command are limited to 256 bytes. A final `^M` or `^m` can add one carriage return. Use `^^` for a literal caret. Relay rejects embedded controls, multiline input, overlong substitutions and actions for deleted or replaced regions. The scene clipboard stays separate from the Windows clipboard.

## Portable tests

Run from the repository root with C++20 and zlib.

```sh
c++ -std=c++20 -O2 -Wall -Wextra tests/rip.cpp -o /tmp/relay-rip
/tmp/relay-rip
c++ -std=c++20 -O2 -Wall -Wextra tests/emulation.cpp src/terminal.cpp -lz -o /tmp/relay-emu
/tmp/relay-emu
```

These tests exercise decoding, rendering, hit testing and synthetic form submission without a network connection. Windows dialogs and live boards require separate checks.

Protocol reference links include the [TeleGrafix RIPscrip 1.54 manual](https://files.mpoli.fi/pub/unpacked/software/programm/pascal/ddplus71.zip/_riplink.zip/ripscrip.doc) and [ENiGMA½ menu examples](https://enigma-bbs.github.io/servers/loginservers/rip/). See FONT-LICENSES.txt for font licenses.
