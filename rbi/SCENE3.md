# SCENE3 · experimental

Version 3 of [SCENE1](SCENE1.md), for games with richer shading, such as GameCube games. Relay advertises all three, and the setup's `"scene"` number picks one. 1 and 2 behave as before. The packet format is in TAF-Retro's `experiments/gamecube-scene/SCENE3.md`.

It adds up to 16 shading steps and 8 pictures, lamps with a place and a cone, directions and two colors for every corner, coordinates made from places or directions, smaller copies of artwork, and 24-bit depth. Every picture is 640 by 480.

`src/scene3.hpp` unpacks and checks. `src/scene3_raster.hpp` draws, on up to four threads. Neither changes what the other versions do.

## Swarms

With `SWARM1`, a model can be a swarm of small triangles that moves itself one step for every packet, a burst of dots can arrive as one short instruction, and a call can leave triangles out. TAF-Quake uses both. Packets without them are handled as before.

## Sorting

With `SORT1`, a style can ask for its faces to be drawn farthest first, together with those of neighboring calls that ask too. Dreamcast games need it. N64, Dreamcast and GameCube hosts all send SCENE3 now. SCENE1 and SCENE2 still work, for hosts that have not moved.

## Gamma, corner fog and trails

`GAMMA1` brightens the finished picture, `FOG1` works fog out at the corners of a face instead of at every pixel, and `KEEP1` draws over the last picture. N64 games need all three. A host that uses none sends the same bytes as before.

## Check it

With TAF-Retro beside Relay, or `RELAY_SCENE_ROOT` set, run `node tests/scene3.mjs`, then build and run `tests/scene3.cpp`.

| Check | Result |
| --- | --- |
| Against the JavaScript client, 120 made-up scenes | All 9,119 matrices and 18,946 corners the same |
| 19,093 broken packets under address and undefined behavior checks | 16,949 refused, the rest drawn, no faults |
| Shading against values worked out by hand | Steps, comparing, blending, cutouts, depth, sides, a lamp, fog and a picture |
| Swarms, `tests/swarm3.mjs` and `.cpp`: 150 made-up scenes | All 2,303,405 dots exactly as in JavaScript, 28 bursts among them, and a late joiner agrees |
| 15,000 broken swarm packets under the same checks | 10,291 refused, the rest moved and drawn, no faults |
| `tests/plain.mjs` and `.cpp`: 240 made-up SCENE1 and SCENE2 scenes, also as SCENE3 | Alike to a median of 30 and 40 dB. The two blend colors and texels differently |
| SCENE1 and SCENE2 tests | Scene checks pass. SCENE2's refusal check now uses version 4 |

`tools/scene3-compare.cpp` draws recorded packets beside an emulator's pictures. `tools/scene3-live.cpp` plays a live host with Relay's receiver and renderer, without a window. Both were built on Linux. Results are in TAF-Retro's `experiments/gamecube-scene/README.md`.

The complete Relay now builds for Windows with `build.sh`. It did not before: Windows headers erase the words `near` and `far`, which the scene headers use as names. They are shielded inside those headers now. That build passed Relay's `--benchmark` and played TAF-Quake live, both under Wine. Its libraries came from their official GitHub tags at the pinned versions, not the pinned MSYS2 files.

Surfaces that only copy a picture take a shorter way through the renderer, with the same pixels. A level of detail that was sometimes read before it was set is fixed. When drawing a picture takes over 200 ms, it gets two more tries before the session ends.

**Not done:** a real Windows computer. SCENE1's last check, for ordinary RBI packets, was not run here.
