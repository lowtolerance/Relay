# Using Relay with DEC hosts

Choose VT100 for 7-bit services. VT220 and VT320 add 8-bit C1 controls and single-byte text. The initial right-hand character set is Latin-1. For Unicode boards, select an xterm profile instead. Configure the column count the board expects before connecting. Relay keeps the window size under local control.

## Display and editing

The DEC profiles support single-width lines, double-width lines and paired double-height lines. A host sends the same text twice for a double-height heading, once after ESC # 3 for the top row and once after ESC # 4 for the bottom row. ESC # 6 selects double width alone. ESC # 5 restores single width.

Changing a row to double width discards the characters in its right half. On an 80-column display, the cursor position report on that row ranges from column 1 through 40. Insertion, deletion, wrapping, tabs and cursor addressing also use those logical columns. Scrolling retains the size of each row in history. Clearing the display with CSI 2 J restores single-width lines.

Vertical margins and origin mode affect cursor addressing, movement and position reports. Selective erase preserves characters protected with DECSCA. A soft reset clears the saved cursor, restores the editing modes, margins and default character sets, and leaves the displayed characters in place.

## Character sets and reports

Use CSI ? 42 h in VT220 or VT320 mode before selecting a national replacement set. CSI ? 42 l restores multinational mode. For example, ESC ( K designates German in G0, where an opening square bracket produces Ä. ESC ( B returns G0 to ASCII.

| Set | Designator | Set | Designator |
| --- | --- | --- | --- |
| UK | A | German | K |
| Dutch | 4 | Italian | Y |
| Finnish | C or 5 | Norwegian and Danish | E or 6 |
| French | R | Portuguese | %6 |
| French Canadian | Q or 9 | Spanish | Z |
| Swedish | H or 7 | Swiss | = |

The parser also recognizes DEC special graphics, DEC supplemental graphics and ISO Latin-1 supplemental designations. It supports G0 through G3, single shifts, left and right locking shifts, and cursor save and restore of character-set state. National replacements apply to received text. They do not remap a Windows keyboard.

Replies initially use 7-bit escape sequences. ESC Space G selects 8-bit CSI, DCS and ST replies for VT220 and VT320, and ESC Space F switches back. DECSCL can select a lower compatibility level and control encoding. DECRQSS reports vertical margins, rendition, protection and compatibility level. VT320 supports the tab-stop presentation state request CSI 2 $ w and restore DCS 2 $ t followed by slash-separated one-based columns and ST. An invalid list leaves all stops unchanged.

## Scope and testing

These are compatibility profiles. They omit VT52 mode, downloadable fonts, user-defined keys, printer output, host-controlled window resizing, a separate hardware status line and complete presentation-state transfer. Glyph coverage depends on the selected font. Character mapping and rendering are separate steps.

Build the portable regression suite from the repository root.

```sh
g++ -std=c++20 -O2 tests/emulation.cpp src/terminal.cpp -lz -o emulation
./emulation
```

The tests feed individual bytes through the parser and check responses, cell contents, attributes, scrollback and resize behavior. They do not exercise the Windows GPU or keyboard. Protocol references include the [DEC VT300 programmer pocket guide](https://vt100.net/dec/ek-vt3xx-hr-002.pdf) and [DEC text programming reference](https://vt100.net/dec/ek-vt3xx-tp-002.pdf).
