# MESH1 build

This build advertises MESH1 alongside RBI1. The additional opcode is opt-in
per session. The same fixed embedded QuickJS program handles legacy sessions.
No network-delivered JavaScript is used.

To regenerate the embedded program, check out lowtolerance/RBI at
2c405e1980e3c6a5414caa390e8bb0ac87a27193 and set RELAY_RBI_ROOT
to its root. With Node 24 run node rbi/build.mjs from this checkout.
The generated resource is checked in so regular builds need no RBI checkout.
The wire layout, resource limits and test suite are in that RBI revision.

The tested Windows engine.js resource had SHA256
03dd0d8406bff438808b2f105214dd5c4ca8888579b88ef29ee665f6f0cb01fc.
