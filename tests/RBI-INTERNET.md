# Testing Retro with the Windows application

This opt-in test builds a hidden Win32 client using the same application, keyboard, terminal, network and rendering sources as Relay. It uses an empty test directory and does not open your normal profile. The peer must be an isolated test board serving the [RBI Retro door](https://github.com/lowtolerance/TAF-Retro/tree/experimental/rbi). Supply an authenticated SSH endpoint with its independently verified SHA256 host key and a disposable test account. Enable the door's diagnostic state for checksum and input verification.

Build the [Windows client](../README.md#build-on-windows) first. From the checkout root run `.\tests\rbi-internet.ps1 -BuildOnly`. In a new PowerShell process supply `RBI_HOST`, `RBI_PORT`, `RBI_USER`, `RBI_PIN` and `RBI_PASSWORD` through the process environment. The pin uses OpenSSH's unpadded SHA256 format. Set the password only after compilation. The client verifies the pin before answering the SSH password prompt. Never put passwords in keyboard scripts.

For the bundled Squirrel Domino on a clean test account with a one-game shelf, the following example selects the game, starts play, moves the piece, rotates it and drops it.

```powershell
$env:RBI_COLS = '96'
$env:RBI_ROWS = '42'
$env:RBI_SECONDS = '12'
$env:RBI_BEFORE = '1500:ENTER:100'
$env:RBI_KEYS = '1200:ENTER:230,2100:ENTER:230,3450:RIGHT:380,4140:X:200,4890:LEFT:360,5600:DOWN:500'
$env:RBI_SHOTS = '500,3200,3900,4700,6200'
.\tests\rbi-internet.ps1 -SkipBuild
```

Omit the shelf key for a direct launch. Each event gives its time in milliseconds, key and hold time. The startup script begins when the session comes online. Game timings begin with the first painted RBI frame. The script can continue through a text pause menu. The harness checks incoming BGRA CRCs against the game's 12-byte diagnostic snapshots, compares selected full-window captures against an offscreen D3D11 draw and logs timestamps for pad changes. Playback is muted. The audio command count includes buffers received before the local mute stage.

Keep the output directory private. It includes the temporary profile, CSV files, screen captures and, if enabled, diagnostic text. Use `RBI_TEXT=1` only with disposable synthetic accounts. `RBI_STATE=1` opts in to saving up to 64 bytes of public state per frame. Keep both disabled for any stream that might contain confidential data. The latency summary measures the first painted packet containing the applied pad bit. The game may move later, and a hidden window cannot measure monitor scanout.
