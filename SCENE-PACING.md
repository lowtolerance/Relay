# SCENE pacing on live connections

On the Windows enhanced profile, the socket reader applies each SCENE3
update to the retained scene in sequence. It keeps one presentation
candidate. Drawing takes place after a read drains or at a read boundary
once at least four milliseconds have elapsed since the first pending
update. This threshold prevents unbounded deferral during continuous
reads. It does not limit the duration of drawing or guarantee a frame rate.
State observers and audio still receive each accepted update. A protocol
gap, fault, setup or end cancels a pending candidate. A SCENE3 draw
clears its color and depth buffers. SCENE1 and SCENE2 can retain existing
color and depend on draw order, so they continue to draw every update.

The SCENE3 software renderer skips unused shader inputs and draws with
no observable color or depth writes. Serial, playback and unmodified
decoder users keep the synchronous path.

## Reproduce

Regenerate the three sets of 120 synthetic packets with the TAF-Retro
experimental/rbi-gamecube checkout. Use the same compiler flags as the
build under test. The example assumes a POSIX shell and a built terminal
object. Run from this checkout's root.

```sh
RELAY_SCENE_ROOT=../TAF-Retro node tests/scene-profile.mjs
c++ -std=c++20 -O2 -ffp-contract=off -Isrc tests/scene-profile.cpp -lz -o build/profile
./build/profile > build/profile.csv
c++ -std=c++20 -O2 -ffp-contract=off -Isrc tests/scene-pacing.cpp build/terminal.o -lz -o build/pacing
./build/pacing
```

The CSV separates decoding, drawing, and copying. Check all 360 CRCs
against an unmodified build. The pacing test also checks ordered opaque
state, burst presentation, a deadline, persistent color, recovery and end.
Neither test measures monitor scanout.

## Texture level regression

A depth test can hide the first pixel that would initialize the texture
level used by later pixels. The renderer now calculates the level at the
first visible pixel of each four-pixel group and keeps the original
per-pixel evaluation at the start of the scanline. The additional fixture
from scene-profile.mjs uses seed 88. It checks 18 frames on one thread and
a sparse set of seven presentations with three helpers.

```sh
c++ -std=c++20 -O2 -ffp-contract=off -Isrc tests/scene-lod.cpp -lz -o build/lod
./build/lod
```
