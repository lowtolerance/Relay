# SCENE3 · experimental

Version 3 of [SCENE1](SCENE1.md), for games with richer shading, such as GameCube games. Relay advertises all three, and the setup's `"scene"` number picks one. 1 and 2 behave as before. The packet format is in TAF-Retro's `experiments/gamecube-scene/SCENE3.md`.

It adds up to 16 shading steps and 8 pictures, lamps with a place and a cone, directions and two colors for every corner, coordinates made from places or directions, smaller copies of artwork, and 24-bit depth. Every picture is 640 by 480.

`src/scene3.hpp` unpacks and checks. `src/scene3_raster.hpp` draws, on up to four threads. Neither changes what the other versions do.

## Check it

With TAF-Retro beside Relay, or `RELAY_SCENE_ROOT` set, run `node tests/scene3.mjs`, then build and run `tests/scene3.cpp`.

| Check | Result |
| --- | --- |
| Against the JavaScript client, 120 made-up scenes | All 9,119 matrices and 18,946 corners the same |
| 19,086 broken packets under address and undefined behavior checks | 17,006 refused, the rest drawn, no faults |
| Shading against values worked out by hand | Steps, comparing, blending, cutouts, depth, sides, a lamp, fog and a picture |
| SCENE1 and SCENE2 tests | Scene checks pass. SCENE2's refusal check now uses version 4 |

`tools/scene3-compare.cpp` draws recorded packets beside an emulator's pictures. `tools/scene3-live.cpp` plays a live host with Relay's receiver and renderer, without a window. Both were built on Linux. Results are in TAF-Retro's `experiments/gamecube-scene/README.md`.

**Not done:** a complete Relay build with this change, and a real Windows computer. The renderer does compile for Windows by itself. SCENE1's last check, for ordinary RBI packets, was not run here.
