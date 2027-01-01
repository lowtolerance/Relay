# Relay MIDI player

Relay's software synthesizer reads Standard MIDI Files in memory. It does not send messages to MIDI devices, load external samples or use a system sound bank. The 16 instrument families use original additive synthesis with different envelopes and harmonic weights. They approximate General MIDI timbres. Channel 10 has synthesized percussion including kicks, snares, toms, hi-hats and cymbals.

## Playback

- SMF formats 0 and 1, running status, tempo events, ticks per quarter note, SMPTE 24/25/30 and drop-frame 29.97 are supported. Simultaneous events retain track and file order. Tempo changes preserve fractional sample timing.
- Controls include program change, velocity, channel volume, expression, equal-power pan, sustain, modulation, pitch bend and registered parameter 0 for bend sensitivity up to 24 semitones and 99 cents. All Notes Off, All Sound Off and Reset All Controllers are supported.
- Sysex packets and metadata other than tempo and end markers are skipped. Pressure, effects sends, channel banks, SMPTE start offsets, custom sound banks, format 2 and RIFF-wrapped MIDI are unsupported.
- The player limits input to 2 MiB, 64 tracks, 65,536 events including metadata, 16 channels and 30 minutes. More than 512 channel messages in any 512-frame interval are rejected. Each track requires an end marker, and the file must span at least one PCM frame.
- Up to 32 voices play together. At capacity the quietest releasing voice or the oldest active voice is replaced. Playback stops at the final track boundary with a short fade over the last 88 frames.

## Integration and testing

`MidiPlayer::open` parses the entire input and returns false on invalid data. The caller can immediately discard the input. `frames()` gives the total length at 44,100 Hz. `render(buffer, frames)` writes interleaved signed 16-bit stereo and returns the number of stereo frames written. A short final block leaves the rest of the caller's buffer untouched. `active()` becomes false at the end. Rendering and `rewind()` require no heap allocations.

Tests use isolated test pulses and silence. Run from the repository root.

```sh
g++ -std=c++20 -O2 -Wall -Wextra tests/midi.cpp -o /tmp/relay-midi
/tmp/relay-midi
```

References include the [MIDI Association's Standard MIDI Files specification](https://midi.org/standard-midi-files) and [Microsoft's MIDI timing documentation](https://learn.microsoft.com/en-us/windows/win32/multimedia/timing-information).
