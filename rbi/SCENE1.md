# SCENE1 · experimental

A scene sends models, matrices, textures and shading steps. Relay keeps them and draws each picture itself. It knows nothing about any console. The packet format comes from TAF-Retro's `experiments/n64-scene`.

## Use

Require the whole `SCENE1` token in the identification reply, then send an RBI1 setup of `{"setup":{"scene":1,"size":[320,240]}}`, or `[640,480]` for a game that draws at that size. Each RBI1 frame carries one scene packet. Framing, checksums, state, receipts and recovery are unchanged. Any other setup still goes to the RBI engine.

Relay draws both at 640 by 480, on the CPU, with up to four threads. The picture then takes the same path as any other RBI image. Every packet is drawn, because pictures build on the one before.

## Sound

With `"sound":2` in the setup, every packet starts with sound: a count of pieces, up to 8, then each as a length and that many bytes. Counts and lengths are u. Each piece is 20 ms of Opus, 48 kHz stereo, decoded in order. The ordinary packet follows. If at most one byte is left, there is no scene and the picture stays. Sound sits outside the DEFLATE stream so it cannot push artwork out of the dictionary.

Relay starts sound 60 ms late. Each time it runs dry it waits 20 ms longer, up to 100 ms.

## Limits

Going over any of these, or sending a broken packet, ends the scene with a reset request.

| Thing | Most |
| --- | --- |
| One packet, unpacked | 4 MiB |
| Textures held | 4,096, and 8 million pixels together. One is at most 1,024 on a side and 262,144 pixels |
| Meshes held | 16,384, and 1,048,576 triangle corners together |
| Styles and views held | 4,096 each |
| Matrices | 8,192, and 15 to a mesh |
| Drawing calls, corners in one picture | 8,192 and 300,000 |
| Time to unpack and draw | 200 ms |

A sender stays below them by retiring what it no longer draws. Bit 1 of a packet's flags says four lists follow: textures, meshes, styles, views. Each is a count, then ascending numbers as differences. Clients without this change cannot read such a packet.

## Check it

With TAF-Retro beside Relay, or `RELAY_SCENE_ROOT` set, run `node tests/mesh-scene.mjs` and `node tests/rbi-cases.mjs`, then build and run `tests/mesh-scene.cpp`. `tests/mesh-live.cpp` plays a live host and measures it.

| Check | Result |
| --- | --- |
| Matrices against the JavaScript client, 120 made-up scenes | All 3,360 the same, bit for bit |
| Picture against the WebGL client, Goose64 and made-up scenes, 1x and 3x | At most 0.08% of pixels off by more than 8 of 255 |
| 19,696 broken packets under address and undefined behavior checks | 16,228 refused, the rest drawn, no faults |
| Windows build of the renderer under Wine against Linux | Same pixels |
| Goose64 live on one computer, 40 seconds | 30.0 pictures a second, 6.0 KB a second. One restart, when the game switched to 640 by 480 |
| Key sent to picture ready, same run | 33 ms median, 43 ms at 95%. An earlier run gave 67 ms at 95% |
| Star Fox 64 live, menus and Training, 80 seconds | 29.5 pictures a second, 11.7 KB a second. Key 33 ms median, 58 ms at 95% |
| Star Fox 64 live, map, briefing and Corneria, 120 seconds | 28.6 pictures a second, 45.6 KB a second. Key 44 ms median, 81 ms at 95% |
| The first with sound | 18.2 KB a second. Key 33 ms median, 59 ms at 95%. Ran dry twice, 29 ms together |
| The second with sound | 28.1 pictures a second, 52.4 KB a second. Key 54 ms median, 98 ms at 95%. Ran dry twice, 17 ms together |

The live rates include RBI1 framing. The key time leaves out the keyboard, network, window and monitor. Two processor cores ran the emulator, the host and the client together.

**Not done:** a complete Relay build with this change, a real Windows computer, play over the internet, and sound through a real sound card. The tests keep a clock in its place.
