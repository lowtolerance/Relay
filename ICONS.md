# RIPscrip icon packs

Relay accepts an optional folder of 16-color RIPscrip 1.54 icons for each board. Use the RIP profile. A board can also construct icons directly on the canvas, so menus that build their own icons need no folder.

## Assign a local pack

1. Place your board’s extracted `.ICN` files in a dedicated local folder. Keep any matching `.HIC` files alongside them. Only files directly in this folder are imported.
2. In Relay’s board directory choose the board, verify the host and port, then select **RIP / ANSI graphics**.
3. Click **RIP icon folder...** and select the folder. Connect to load a fresh copy. To detach it later, click the same button and choose **No** when asked to select another folder.

Relay stores the association in `%LOCALAPPDATA%\TAF Relay Native\boards.ini`. The key contains the connection type, host and port. Two accounts on the same endpoint share this folder setting. Each call gets its own in-memory copy.

```ini
[RipIcons]
telnet-bbs.example.org@23=C:\BBS\Example\Icons
ssh-bbs.example.org@22=C:\BBS\Example\SecureIcons
```

A board can display icons from its own assigned pack. Files from unrelated folders and the system clipboard are outside the RIP interface. Relay does not fetch packs, extract archives or install assets from the board.

## Drawing and storage

| Operation | Relay behavior |
|---|---|
| `1I` | Draws at the viewport-relative position using copy, XOR, OR, AND or inverse. The optional clipboard flag copies the source icon to the scene clipboard. |
| `1W` | Stores the scene clipboard in the current call’s icon table. An existing name can be replaced for that call. Original files remain unchanged. |
| `1B`, `1U` | Icon and clipboard buttons use the image dimensions. An icon button with the hot flag can use a same-size `.HIC` image while pressed. Missing hot images fall back to inversion. |
| `*` | Clears the scene clipboard and mouse fields. Named icons survive scene changes and expire when the call ends. |

Names are case-insensitive ASCII basenames. An omitted extension defaults to `.ICN`. Keep the stem to 64 characters or fewer. Paths, device names and alternate streams are rejected. Missing images draw a crossed box. A missing icon button cannot create an invisible click target.

Only 640 × 350 or smaller EGA images are accepted. The decoder reads the two little-endian dimension values plus one, then four byte-padded planes per row, most significant plane first. The original trailing padding byte is optional. The terminal palette controls the colors. This format differs from Windows `.ICO` files.

The importer scans at most 4,096 directory entries and reads at most 16 MiB of candidate files. The per-call table holds up to 1,024 names and 8 MiB of decoded indices. The Windows importer accepts absolute paths on ordinary local disk volumes. It skips mapped shares, UNC and device paths, reparse points, offline entries and multiply linked files.

## Tests

From the repository root on Linux, run the standalone test or include the fragmented terminal stream checks.

```sh
c++ -std=c++20 -O2 tests/icons.cpp -o build/icons
./build/icons
c++ -std=c++20 -O2 -DRELAY_TEST_ICON_VT tests/icons.cpp src/terminal.cpp -lz -o build/icons-vt
./build/icons-vt
```

The tests generate their own icon data. They cover planar decoding, malformed lengths, clipping, button images, viewport offsets, logical modes, session isolation, links and file immutability. The Windows-specific local volume checks require a Windows run.

## References

- [TeleGrafix RIPscrip 1.54 specification](https://files.mpoli.fi/pub/unpacked/software/programm/pascal/ddplus71.zip/_riplink.zip/ripscrip.doc) covers RIP_WRITE_ICON, RIP_LOAD_ICON, RIP_BUTTON_STYLE and the icon file format.
- [Microsoft CreateFileW](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createfilew) documents directory handles and reparse-point handling.
