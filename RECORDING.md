# Recording a Relay call

**Start after signing in.** A recording begins with the current screen. Anyone with the file can read what the board displays, including private messages and any password it echoes. The file is compressed and unencrypted. Stop recording before entering sensitive information.

1. Connect to a board, finish login and return to the live screen. Recording is unavailable during automatic login and file transfers.
2. Press **Ctrl+Shift+B** or right-click and choose **Login and recording → Record screen…**. Confirm the privacy warning. Choose a new `.rly` filename in a private local folder. Relay does not overwrite existing files.
3. Look for **REC** on the status bar. Press **Ctrl+Shift+B** again or choose **Stop recording** to finish. Opening scrollback, searching history, starting a transfer or disconnecting also ends the recording. Wait for the recording to finish before closing Relay or moving the file.

## Play a recording

Open an idle tab and press **Ctrl+Shift+O** or select **Login and recording → Open recording…**. Playback runs locally. You can use a separate tab while another call is connected.

| Control | Action |
|---|---|
| Space or left-click | Pause or resume. At the end, restart from the beginning. |
| Left / Right | Move back / forward five seconds. |
| Mouse wheel | Scroll down to rewind or up to advance five seconds. |
| Home / End | Jump to the first or last frame. |
| Up / Down or numeric keypad + / − | Double or halve playback speed, from ⅛× through 8×. |
| Esc | Leave playback. |

Seeking while paused lets you inspect a frame. Playback pauses automatically at the end. The player fits the recorded grid to the current window. Font selection is recorded, while CRT effects and display scaling follow the current display.

## What the file contains

The recorder stores elapsed milliseconds, screen dimensions, cursor position and visibility, font selection, cell characters, combining marks, colors, text styles and bitmap pixels. It omits text hidden under opaque images and suppresses glyphs rendered with identical ink and paper. A recording includes the terminal image of a menu or game without its interactive regions.

Relay does not record network packets, outgoing keys, password dialogs, SSH authentication responses, terminal escape streams, file-transfer packets, audio, hidden hyperlink targets, RIP actions, timestamps of the call’s start or board profile details. Information printed on screen can still be visible. The replay decoder creates display frames directly. It never sends bytes through the terminal parser or initiates a connection.

## Limits and recovery

- The recorder queues at most six pending screen updates with a combined estimate of 16 MiB. Compression and frame writes run on a worker. When storage falls behind, updates can be skipped. The next recorded frame still contains the state of the screen at its timestamp.
- A capture ends at 24 hours, 512 MiB or 500,000 stored frames, whichever limit is reached first. Previously completed frames are finalized when the configured limit is reached. Screen limits are 512 columns, 220 rows and 16 images totaling at most 1,048,576 source pixels.
- A normal stop drains the worker and writes the index. Interrupted writes, disk errors and crashes can leave an incomplete file that Relay rejects. If a damaged packet is encountered later during playback, replay stops before publishing that frame.

## Format and tests

Version 1 uses a binary `RLYREC` header, zlib-compressed keyframes and bytewise XOR deltas, then a checksummed index and footer. Each frame is checked against a CRC of its reconstructed contents. CRCs detect accidental damage and do not authenticate a recording. The decoder checks dimensions, byte counts, index ordering and decompression bounds. Seeking decodes at most 90 frames or 12 MiB of uncompressed frame data from the nearest keyframe.

Run from the repository root with a C++20 compiler and zlib.

```sh
c++ -std=c++20 -O2 -pthread tests/recording.cpp -lz -o build/recording
./build/recording
```

Tests use synthetic screens in a disposable local directory. They cover timing and speed, backward seeks, resizes, graphics layers, concealed text, inert metadata, queue pressure, exclusive creation, malformed headers and truncated or corrupted streams.
