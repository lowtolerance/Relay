# SCENE2 · experimental

Version 2 of [SCENE1](SCENE1.md), for games whose pictures carry no models of their own, such as Dreamcast games. Relay advertises both, and the setup's `"scene"` number picks one. `"scene":1` behaves exactly as before. The packet format is in TAF-Retro's `experiments/dreamcast-scene/SCENE2.md`.

It adds 1/w depth, second corner colors, all 64 blends, table and corner fog, see-through faces sorted by depth, hidden ranges, edits to meshes already held, and artwork packed as squares of four pixels. Every picture is 640 by 480.

Limits are those of SCENE1, except 16 million pixels of artwork together, 1,048,576 in one texture, and 4,096 hidden ranges in a call.

## Check it

With TAF-Retro beside Relay, or `RELAY_SCENE_ROOT` set, run `node tests/mesh-scene2.mjs`, then build and run `tests/mesh-scene2.cpp`.

| Check | Result |
| --- | --- |
| Against the JavaScript client, 120 made-up scenes | All 4,251 matrices and 20,849 edited corners the same |
| 22,247 broken packets under address and undefined behavior checks | 19,653 refused, the rest drawn, no faults |
| Shading against values worked out by hand | Five ways to lay pixels, second colors, cutouts, both fogs, sorting and hidden ranges |
| SCENE1's own tests | Pass. Its packets and pictures are unchanged |

Results against a Dreamcast emulator, and in live play, are in TAF-Retro's `experiments/dreamcast-scene/README.md`.

**Not done:** a complete Relay build with this change, and a real Windows computer.
