# TAF shared store in Relay

An enhanced connection with a graphics profile and an RBI decoder advertises
`TAFS1` in its XTVERSION response. Classic CP437, 16-color and DEC profiles
stay on the terminal path. Nightline can opt into this capability for public
chat. In the Windows app the same reader thread that interprets terminal
output now holds the replica. It paints into the ordinary Frame and Cell
arrays. The store path uses C++ with no script evaluation and no new runtime
dependencies.

## Session

1. The server sends scoped snapshots and a view binding using the TAF
   `frameStore` formatter. Each APC carries at most 4096 printable JSON
   characters. Keep all parts of a record together.
2. Relay asks for the named view using a framed `["V",hash]`. It verifies
   the incoming view hash and keeps the ANSI screen underneath it. Scope
   bindings must resolve to display the view.
3. The server sends ordered changes or merged catch-up records. Relay stages
   a change on a copy of that scope. If its sequence or checksum is wrong
   Relay retains the last accepted state and asks for a fresh snapshot once
   with `["r",number]`. Checksums detect data errors. Use an authenticated
   transport for private information.
4. Regular keystrokes continue to go to the host. Nightline handles editing
   and publishes a private draft. There is no local optimistic echo in this
   client. Dropping a bound scope with `x` exits the view. Send a fresh
   snapshot and binding when the caller returns. Nothing is cached across
   connections.

## Supported profile

Relay implements the Nightline chat subset of TAF's declarative views.
The layout handles rows, columns, width thresholds, lines, rules, lists,
text, spans, palette selection by handle and an end-of-line input field.
Time displays in UTC. The native character grid follows Relay's character
width rules and has two combining marks per cell. Arbitrary field cursor
placement, full Unicode case folding for palette selection and dim text
are outside this profile. Server-side application decisions and scope
authorization remain on the host.

Use canonical compact JSON produced by TAF. Up to eight scopes may each
contain 64 fields and up to 4096 rows per collection. The client caps a
record at 512 KiB of wire text, including Unicode escapes. State also has
a 512 Ki UTF-16 unit limit per scope. Other bounds include 32768 JSON
nodes, 32 levels of JSON, 16 levels of layout and a per-draw work budget.
Keep payloads within these bounds. Send smaller snapshots or fall back to
ANSI for larger rooms. A malformed initial snapshot or view may leave the
underlying text visible. Legacy ANSI, RIP and graphics state are separate
from the replica.

## Reproduce

Set TAF and NIGHTLINE to checkouts containing the store, its action API,
and the Nightline shared chat adapter. Test fixtures never need production
data. Both programs link against the normal terminal object.

```sh
export TAF=../TAF NIGHTLINE=../Nightline
c++ -std=c++20 -O2 -Isrc -c src/terminal.cpp -o terminal.o
for test in store store-chat
do
  node tests/$test.mjs &&
  c++ -std=c++20 -O2 -Isrc tests/$test.cpp terminal.o -lz -o build/$test &&
  ./build/$test || exit 1
done
```

On Windows, set the same environment variables and dot-source build.ps1
with the SDK path. Then run from the Relay root.

```powershell
foreach ($test in @('store','store-chat')) {
    node "tests/$test.mjs"
    if ($LASTEXITCODE) { throw "Fixture generation failed for $test" }
    & $cxx @opts -O2 "tests/$test.cpp" build/terminal.o @libs -o "build/$test.exe"
    if ($LASTEXITCODE) { throw "Compile failed for $test" }
    & ".\build\$test.exe"
    if ($LASTEXITCODE) { throw "Test failed for $test" }
}
```

The first test covers wire fragmentation, checksum failure, bad view
rejection, snapshot repair, merged catch-up, styles, resizing and classic
fallback. The second runs Nightline's actual room adapter against a
synthetic service with 200 members and 200 full-length Unicode messages.
It checks a private draft, ordered delivery, a skipped update, recovery
and exit. It exercises one native receiver, independently of server load
measurements.
