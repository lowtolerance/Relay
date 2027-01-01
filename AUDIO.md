# Relay audio

Enable audio for a session to play ANSI sound and BBS effects. The Windows worker mixes 44.1 kHz stereo PCM in 512-frame blocks, with up to four blocks queued to waveOut. Muting clears the queues, sample slots and memory cache. A failed output device leaves the terminal usable.

## Supported commands

Relay implements a subset of the [SyncTERM CTerm protocol](https://www.syncterm.net/cterm.html).

- ANSI sound runs on channel 0. The parser supports octave and tempo changes, note length, accidentals, rests, numbered notes, dotted lengths, legato, normal and staccato articulation. The FM option uses a software approximation. Playback is asynchronous.
- The `SyncTERM:A` commands include `Synth`, `LoadBlob`, `Load`, `Copy`, `Queue`, `Flush`, `Volume` and `Update`. Queue consumes its slot. Use Copy first to keep the sample available. Channels 2 through 15 each hold up to 32 queued effects. Loop, fade, crossfade with fade-in and separate left and right volume are supported.
- `SyncTERM:C;S;name;data` stores base64 data in session memory. Relay also accepts `C;A;name;data` to append another independently encoded chunk to an existing entry. `C;L;name` gives an exact-name cache response with the protocol's MD5 checksum or an empty listing. Wildcard and filesystem listings are unavailable. The checksum is for cache comparison only.
- `CSI = 7 n` reports active channels. `CSI = 7 ; channel n` reports one channel. `Update` requests one idle notification. These reports refer to mixer state. Submitted frames may still be in the device queue.
- `SyncTERM:Q` handles libsndfile, libsndfileFormat, MIDI and module capability queries. The sample decoder is built in. Format support covers WAV type 1 with subtypes 2 through 6. MIDI and module playback report available when the local audio worker is enabled and usable.

## Music and ambient playback

Enable **Sound → ANSI music and board effects** before connecting. The terminal bell is controlled separately. **Stop playback and clear cache** empties the current queues while leaving audio enabled for future commands.

| CTerm command | Relay behavior |
|---|---|
| QueueMIDI, QueueModule | Read a named entry from the session cache. Share the channel 0 FIFO with ANSI music. |
| AmbientPCM, AmbientMIDI, AmbientModule | Register a cached name on channel 16. Playback starts after AmbientSequence or AmbientShuffle. |
| AmbientSequence, AmbientShuffle | Cycle through entries in order or shuffle the list. An empty playlist is armed for the next entry. |
| AmbientRemove, AmbientSkip | Remove or advance an entry, with an optional fade. |
| Volume, Flush | Change stereo gain or clear the channel, with optional fade-out. Flush on channel 16 also clears the playlist. |

The [MIDI synthesizer](MIDI.md) accepts SMF types 0 and 1 and uses no system bank. The tracker decoder uses statically linked libxmp 4.7.4 with memory-backed input for common self-contained MOD, XM, S3M and IT files. It stops after one traversal or 30 minutes. Archived modules and external instruments are outside the supported formats. MIDI and tracker files use PCM output. The remote host cannot drive a MIDI port.

The music queue accepts a new file while it has fewer than 128 voices, including queued ANSI notes. Queued music data is bounded to 8 MiB in addition to the cache. The ambient list holds 64 names. The decoder may skip invalid or unsupported entries. Reconnect to start a new session cache.

## Limits

The decoder accepts mono or stereo RIFF WAV from 4 to 192 kHz with unsigned 8-bit or signed 16-, 24- or 32-bit PCM, or 32-bit IEEE float. Samples are resampled with linear interpolation. Compressed PCM files, blocking waits and external file access are unsupported.

The per-session cache holds up to 64 entries, 2 MiB per entry and 8 MiB total. Each base64 chunk is limited to 1 MiB of encoded text. Names are at most 128 ASCII characters. Absolute paths, backslashes, control characters, double slashes and double dots are rejected. No cache entry is written to disk. Individual effects last at most 30 seconds before looping. Decoded sample slots and queued samples share a budget of 4,194,304 stereo frames.

## Verification

Run from the repository root on Linux with libxmp, OpenSSL and zlib development headers installed.

```sh
g++ -std=c++20 -O2 tests/sound.cpp src/terminal.cpp -lxmp -lz -lcrypto -o /tmp/relay-sound
/tmp/relay-sound
```

The tests use synthetic pulses and silence. They check parser dispatch, PCM and float decoding, rejection of truncated input, cache lookup and append, mixing, gain, queue lifetime, fades, status replies and ANSI timing. On Windows, the player counts successful waveOut submissions, the subset with nonzero samples and the highest absolute sample value. Those counters verify delivery to the output API. Physical speaker output depends on device routing and volume.
