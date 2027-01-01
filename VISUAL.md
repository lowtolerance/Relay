# Relay display options

The system font uses Windows Consolas. Five embedded bitmap sets work without installing fonts or changing Windows settings.

| Selection | Glyph source | Native mask | Intended use |
|---|---|---|---|
| IBM VGA | VileR, PxPlus IBM VGA | 8 × 16 | DOS ANSI art and CP437 |
| IBM EGA | VileR, PxPlus IBM EGA | 8 × 14 | EGA-era menus and text |
| Commodore 64 | zeiche, c64 | 8 × 8 | PETSCII and legacy computing symbols |
| Amiga | Alex Limi, Topaz Double Serif | 8 × 16 | Workbench 1.x letterforms with double-height pixels |
| Atari ST | ntwk, Atarist | 8 × 16 | ST monochrome text and Cyrillic |

Select a compatible terminal encoding separately from the font. The Atari mask uses the ST design. An ATASCII board targets the older 8-bit line and can use different graphics. The VGA and EGA sets cover every printable CP437 character. Unavailable glyphs use Windows text fallback. The embedded masks preserve their original weight and slope. Attributes such as underline and strikeout still apply. Link cells have an underline. Up to two Unicode combining marks share a cell with the base character. Relay asks Windows to precompose the sequence before searching the bitmap font. Complex scripts depend on Windows font support.

The renderer samples bitmap masks at pixel centers with nearest-neighbor scaling. Native size or whole-number zoom preserves each original dot. Fractional scaling, especially shrinking small fonts, can lose strokes. Box drawing and block cells use connected geometric masks except in the PC fonts at whole-number sizes. PC shading uses the original dot pattern at those sizes and screen-space dithering otherwise.

## CRT effects

- **Scanlines** reduce alternate lines to 78 percent brightness.
- **Bloom** adds a short halo around bright edges using four neighbors.
- **Persistence** keeps an exponentially decaying image, with a 46 ms time constant and a 240 ms cutoff on static screens.

Effects can be combined independently. They are off by default. The GPU performs one extra pass when enabled. The fallback renderer implements the same operations in software. To bound surface allocations, windows over 16,777,216 pixels display without effects. The CRT controls change the display only. They have no influence on network negotiation or incoming terminal data.

## Verification

On Windows, compile `tests/visual.cpp` as a console program with `src/renderer.cpp` and the same libraries and flags as the normal build. The test uses an offscreen surface. It checks live font changes, combining marks, scanlines, glow and phosphor decay. It fails if turning on CRT causes a GPU-to-software fallback. Check the printed renderer name to identify the initial backend.

On Linux, the following program checks all embedded glyph masks, native size, integer scaling, CP437 coverage and the software CRT reference.

```sh
g++ -std=c++20 -O2 tests/visual.cpp -o /tmp/relay-visual
/tmp/relay-visual
```

## Font sources

Distribute `FONT-LICENSES.txt` with the application. See it for credits, source URLs and the license for each font. The bitmap arrays in `src/retro_fonts.hpp` are the only required assets. To recreate them, install fontTools and pass these five inputs to `python tests/font_tables.py` in order. The generator checks their hashes.

1. PxPlus_IBM_VGA_8x16.ttf
2. PxPlus_IBM_EGA_8x14.ttf
3. c64.ttf
4. The file named 16 inside Fonts/Topaz Double Serif
5. atarist-normal.bdf
