# VECTOR1 · experimental

Two-dimensional pictures as shapes, paints and words, such as a web page's canvas. Relay lists `VECTOR1` in its XTVERSION reply, and a setup with `"vector":1` picks it. The format and the setup are in [RBI's VECTOR1.md](https://github.com/lowtolerance/RBI/blob/experimental/vector1/VECTOR1.md). It names no browser.

`src/vector.hpp` unpacks and checks. `src/vector_raster.hpp` draws, on up to four threads in bands of 16 rows. Both follow RBI's JavaScript, so both clients show the same picture. Scenes and ordinary RBI1 are untouched.

- **Words** are drawn in Relay's VGA letters, at the size and place the sender gave. Characters that set lacks show as a question mark.
- **A busy line or computer** skips pictures, not packets. Drawing that something covers later is never done.
- **The picture** sits on the grid where the setup says, over any text there. Resizing or clearing the screen ends it, and the sender starts again.

## Check it

With RBI's `experimental/vector1` beside Relay, or `RELAY_RBI_ROOT` set, run `node tests/vector.mjs`, then build and run `tests/vector.cpp`.

| Check | Result |
| --- | --- |
| 1,500 made-up pictures against the JavaScript client | Every call and word the same. Pixels off by 0.003 of 255 on average, and by more than 2 in 0.003% of them |
| Skipping three pictures of four | The same pixels in the end |
| 12,000 broken packets under address and undefined behavior checks | 9,717 refused, the rest drawn, no faults |
| The thread checker, same pictures and 300 broken packets | No faults |
| The same test as a Windows program, under Wine | The same numbers |
| `tests/vector-window.cpp`: the whole Windows app, hidden, playing Carrier's Bricks under Wine | 58 pictures a second through Direct3D 11, then back to the menu and hung up |

Drawing recorded canvas pages at 640 x 400 on two x86 cores, milliseconds a picture from packet to pixels:

| | Game | Chart.js | Particles | XOR | Fire |
| --- | ---: | ---: | ---: | ---: | ---: |
| Mean | 4.8 | 6.6 | 9.1 | 1.0 | 4.1 |
| 99% are under | 7.4 | 10.6 | 14.2 | 1.5 | 5.9 |

`tools/vector-play.cpp` measures that. `tools/vector-live.cpp` visits a live host with Relay's terminal, without a window. [Carrier's live host](https://github.com/lowtolerance/Carrier/tree/experimental/canvas-by-instruction/experiments/canvas-by-instruction) has six pages to visit, one of them to play.

The Windows app was built with `build.sh` and passed `--benchmark` under Wine. Its libraries came from their official GitHub tags, which are not the versions `win-deps.ps1` pins. It has not run on real Windows yet.

## Limits

- 16 million pixels in all surfaces and pictures, 4,096 a side, 60,000 calls a packet, and 64 million pixels of clips.
- One surface is shown. A page with two canvases needs two sessions, which RBI1 does not have.
- Drawing may take 600 ms. Past that the session ends and the sender has to start again.
- Words cannot be selected or copied yet.
