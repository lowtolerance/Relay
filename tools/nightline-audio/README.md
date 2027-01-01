# Nightline CTerm audio probe

This opt-in diagnostic sends a single generated noise transient as a MOD and a single percussion event as a MIDI file. It uses Node 24 and no external audio assets. It does not install a board feature, change a database or give a terminal remote control.

## Isolated checks

Run `node --test test.mjs` from this folder. The tests simulate both Nightline session types, fragmented replies, disabled audio, a busy channel, abort, timeout, a corrupt cache response and the exact 2 MiB entry boundary.

For an optional Linux test against the Relay terminal parser and mixer, run the following from the repository root with libxmp, OpenSSL and zlib development files installed.

```sh
c++ -std=c++20 -O2 -Isrc tools/nightline-audio/decoder.cpp src/terminal.cpp -lxmp -lcrypto -lz -o /tmp/relay-decoder
node tools/nightline-audio/decoder.mjs /tmp/relay-decoder
```

This feeds actual control bytes through the parser one byte at a time, checks for nonzero decoded PCM and requires successful completion on both cold and warm cache runs. The decoder test uses Linux pipes. It does not open a sound device.

## Optional Windows loopback

Use an existing trusted Nightline checkout with its dependencies installed. From this folder run one command at a time.

```powershell
node fixture.mjs C:\Nightline\bbs ssh --consent
node fixture.mjs C:\Nightline\bbs telnet --consent
```

The fixture imports Nightline’s vendored TAF SSH or Telnet transport and terminal session directly from the specified folder. It does not start Nightline. It listens on a random IPv4 loopback port for one connection. Enable audio in Relay and connect to the printed address and port. For SSH compare the printed temporary host fingerprint and use the one-time test credentials shown by the script. Avoid saving the temporary host entry. The fixture closes automatically. It tests both formats twice and prints a result for each pass. A completed status requires a matching cache reply and channel 0 start and stop reports. These responses alone cannot verify speaker output.

## Nightline integration point

A Nightline test menu could invoke `await runPulse(session, {consent: true, format: 'module'})` or use `format: 'midi'` immediately after an explicit caller request. Use a dedicated interaction while signed in, with the regular key reader stopped. The adapter takes temporary ownership of the binary byte stream using the same session method as the file-transfer UI. It discards unrelated keystrokes, aborts on Ctrl+C and releases the input listener on return. Catch errors in the menu and redraw afterward. It skips web sessions, active transfers, raw doors and busy channel 0. No callback is installed in Nightline by these files.

The probe asks for module capability 103 or MIDI capability 102. A positive reply is required before sending audio. SHA-256 names identify the generated cache entries. CTerm's exact-name listing reports an MD5 checksum, used only to check transfer integrity. Each store or append chunk has independent base64 padding. The probe verifies the assembled cache entry before issuing QueueModule or QueueMIDI. There is no wildcard listing, automatic playback on login, saved playlist or filesystem access from a board command.


## Playing a caller-selected track

Use the exported queueTrack function inside a dedicated Nightline menu action. The host provides an authorized in-memory Buffer and checks that the caller selected the track and enabled playback. The function probes the remote player, skips a busy channel, verifies the cache entry, queues playback and releases the binary session on the start response. It never loads a local path. Redraw the menu and return control to the regular key reader. Handle timeouts, missing support, busy state and errors without disconnecting the caller. The byte limit per entry is 2 MiB.

~~~js
import {queueTrack} from './adapter.mjs';
const result = await queueTrack(session, {consent: playbackEnabled, format: 'module', bytes: selectedData});
~~~

For a full local transport check, use Node 24 and an existing trusted Nightline checkout. Run from the repository root on Linux.

~~~sh
c++ -std=c++20 -O2 -Isrc tools/nightline-audio/peer.cpp src/terminal.cpp src/network.cpp -lxmp -lssh2 -lssl -lcrypto -lz -pthread -o /tmp/relay-peer
node tools/nightline-audio/loopback.mjs /path/to/Nightline/bbs /tmp/relay-peer
~~~

The headless peer verifies the ephemeral SSH host key. Both transports use loopback. Only the generated pulses are sent. No board data directory is opened.
