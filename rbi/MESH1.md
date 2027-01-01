# MESH1 and RGB15 build

This draft advertises MESH1 and RGB15 alongside RBI1. Each extension is
opt-in. A board must receive the corresponding capability before enabling
it in setup. Existing sessions without those settings use their original
edit set. The board never supplies executable code.

Use Node 24 and set RELAY_RBI_ROOT to lowtolerance/RBI at
95286df9f5fdd9d281be50493437685817629c34. Run `node rbi/build.mjs`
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
7b80d322de676417c8d71eba686e09f4a5a308ad49b08be1d95205f77090a53e
