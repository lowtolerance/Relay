# TAF art browser

Open a new tab with **Ctrl+Shift+T**, then press **F5**. Each tab has its own art selection. The board in another tab keeps running. Relay does not send art or browser keystrokes to a board.

## First visit

Select **Signal** and press **Enter** to watch the animation. Press **Space** to pause and **Esc** to leave the player. Back in the browser, select **Meridian** for the aurora, **Orchard** for sunset in the valley or **Tidal** for the coastal beacon. All four pieces use CP437 characters and the 16-color VGA palette.

Signal is built into the executable. The other three originals ship as ANSI files alongside it. Keep them in the same directory as the executable to see them in the starter collection.

| Control | Action |
| --- | --- |
| O or Open | Choose a local artwork, including a .txt file |
| F or Folder | Browse one local folder |
| / | Filter the current list by filename |
| Enter while filtering | Finish entering the search |
| Esc while filtering | Clear the filter |
| Arrows, Page Up, Page Down, Home, End, mouse wheel | Change selection |
| S | Reverse the list, keeping the selected file |
| I or the artwork title | Toggle SAUCE credits and preview |
| Enter, Space, Play or click the selected row | Open the current selection in the player |
| R or click the collection heading | Return to Relay originals |
| Esc | Return to Boards |

A folder opens in alphabetical order. A single file replaces the list. Large panes show the file list and preview side by side. Narrow panes stack them. If space runs out, press **Ctrl+Shift+Z** to expand the pane. The selected art uses its own VGA colors in every Relay theme.

## Files and metadata

Folder browsing looks for **.ans**, **.asc**, **.diz** and **.nfo** in the chosen folder only. It skips hidden and system files, empty files, links, cloud placeholders and files larger than 2 MiB. Use Open for a specific **.txt**. A plus sign after the folder name indicates that Relay reached the limit of 1,024 matches or 8,192 scanned entries. Use smaller folders to see the remaining files. Search applies to filenames in the current list.

The preview renders the first available page after decoding the stream, including the finished frame of an animation. On wide screens the sidebar shows credits and a sample of the artwork’s colors. The credits panel shows available SAUCE fields and a short comment preview. Missing size or font metadata can make the original appear different. For tall art and animation controls see [GALLERY.md](GALLERY.md).

The browser keeps its selection and cached preview in memory. Reopen a folder or file after changing it on disk. The gallery checks files again when opening them. Artwork is restricted to local drives and the gallery’s graphics-only ANSI subset. Terminal queries, music commands and external image instructions do not execute.

## Developer checks

The Windows test needs the same objects and resources as the gallery test. Place the three .ans originals in the source assets folder when running the test from build. For the portable checks, use the native source directory.

```sh
g++ -std=c++20 -O2 -Isrc tests/art_browser.cpp src/terminal.cpp -lz -o build/art-browser
build/art-browser
```

The optional `--layout` argument writes sample view models as newline-delimited JSON for the JSX renderer.
