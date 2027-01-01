# MESH1, RGB15 and GEO1 build

This draft advertises MESH1, RGB15 and GEO1 alongside RBI1. Each extension is
opt-in. A board must receive the corresponding capability before enabling
it in setup. Existing sessions without those settings use their original
edit set. The board never supplies executable code.

Use Node 24 and set RELAY_RBI_ROOT to lowtolerance/RBI at
eadbf831d25b2992709d93017649ed67ef141252. Run `node rbi/build.mjs`
in this checkout to regenerate the embedded client. The generated resource
is checked in. A Windows build needs no external RBI checkout.

RGB15 edits repair RGB555 surfaces. The Windows decoder calls a bounded
C++20 routine for the range-coded work. Both the prior and resulting
surfaces must pass their checksums. The JS implementation in the fixed
bundle is available for reference comparisons without native bindings.
It exceeded the 200 ms per-frame QuickJS limit during development.
Windows retains that limit and uses the native path.

With the same RBI checkout and a C++20 compiler, run
`node tests/rgb15.mjs` to compare all five modes and rejection behavior.
The Windows test used the pinned-key SSH harness in tests/RBI-INTERNET.md.

Embedded resource SHA256
d3648233dba58531e0c851e979398deaaa4341d31be5bb60d1d921ac65d9b34e

GEO1 retains indexed objects, textures and per-instance transforms in the
embedded renderer. It uses the same persistent surfaces as ordinary paint
and RGB15 edits. Require a complete GEO1 token and set `geo: 1` only on
the negotiated session. The host handles source formats and selects
materials. The client validates scene-local indices, transform deltas and
raster work before drawing. Reinitialize on loss of packet history.
See [GEO1](https://github.com/lowtolerance/RBI/blob/eadbf831d25b2992709d93017649ed67ef141252/GEO1.md)
for the command layout, resource bounds and depth rules.
