<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Cutscenes, audio playback, and environmental effects

## Provenance / Observation Scope

The supplied black-box observations cover user-owned GOG builds DD1 v2.0.0.21 EN and BD v1.4.9 EN. File inventories, Bink parameters and MPEG framing below describe those observations. Decoder coverage and playback policies are implementation requirements. Verify remaining stream variants and soundtrack mappings locally during implementation using synthetic fixtures for regression tests.

## DD1 Bink 1

The four observed `BIKi` files are `larian.bik`, `kz.bik`, `scene1.bik` and `scene2.bik`. They use 640×480 video at 25/1 frames per second and one 22,050 Hz audio track. Observed audio flags are `0xe000` for stereo and `0x7000` for mono. Verify individual flag meanings before accepting other combinations.

Implement a standalone clean-room C23 container parser, video bitstream decoder with inverse DCT reconstruction and audio track decoder using publicly documented Bink 1 behavior. Validate dimensions, frame rate, track descriptors, frame index spans and audio block lengths before decode. Bound bit reads to their packet and cap reference frames, output frames and audio samples before allocation.

Schedule frames at 40 ms intervals from a monotonic playback origin. Compare presented audio sample time with that timeline and correct drift without changing simulation time. Check skip and cancellation between bounded decode units, discard queued media and return promptly to the caller. On malformed or unsupported input, stop playback, release buffers and allow the game to continue.

## BD MPEG-1 Program Streams

The five observed files are `intro.mpg`, `Act2.mpg`, `Act3.mpg`, `Act4.mpg` and `outro.mpg`. The ISO/IEC 11172-1 framing uses the 24-bit start-code prefix of 23 zero bits followed by one set bit. The next byte identifies a pack (`0xBA`) or system header (`0xBB`).

Implement a standalone C23 Program Stream demultiplexer, MPEG-1 Video decoder (ISO/IEC 11172-2) and MPEG-1 Audio Layer II and III decoder. Verify the actual layer per stream. Both cutscene paths must run independently of external multimedia frameworks, proprietary SDKs and proprietary codecs.

Validate marker bits, stream IDs and packet lengths against available input. Require optional fields to fit before subtracting header length. Check presentation and decoding timestamps (PTS and DTS) for legal presence, encoding and marker bits. Account for timestamp wrap and picture reordering. Decode in dependency order and present by PTS against a monotonic clock.

Use bounded input, picture and PCM rings with backpressure. Retain required reference pictures even when skipping late presentation. Cap dimensions, decoded bytes and work per update. Include buffers in the overall VIM1S targets of less than 256 MiB for DD1 and less than 384 MiB for BD. Apply the same cancellation and error handling as for Bink.

## Ogg Vorbis and RIFF WAV

Read standard unencrypted streams from loose files or bounded entries in [sound.cmp and voice.cmp](01-archives-cmp-sav.md). Use minimal pure-C decoders under permissive licenses or original C23 implementations. Validate stream headers, channel counts, rates and packet or chunk extents. Convert sample rate, channel layout and sample representation to the device format with bounded scratch storage.

Stream music and voice. Cache frequently used short PCM effects within a byte limit. Enforce a fixed voice-channel limit and resolve contention by priority, then oldest start sequence and stable channel index.

## Optional soundtrack overrides

Accept user-supplied `DD_game_OST_MP3.zip` or `BG_ingame_soundtrack.zip` as read-only sources. Resolve each game, Act and `music.dat` cue ID through an explicit mapping to a unique archive member. Verify mappings locally. Never infer track order from archive enumeration. Bound expanded sizes and reject ambiguous paths. If a mapping, archive or playable member is missing or invalid, use the original installed cue. Leave music unchanged and exclude recordings from distributions.

## Environmental reverb

Use the [reverb definitions and regions](01-archives-cmp-sav.md) from `reverbs.dat` (eight presets and 19 region strings) and ASCII `reverbregions.dat`. Map verified EAX 1.0–3.0 parameters to supported effects in their documented units. Reject NaN and infinity, clamp finite parameters and bound feedback and output gain. Crossfade wet returns smoothly on region changes, starting from the current mix if another transition intervenes. Allow dry-only bypass on low-power hardware and disable effects in headless tests.

## Synthetic fixtures

Use only minimal, original clips and streams built from public format descriptions. Exercise mono and stereo playback, invalid frame offsets, truncated packets, timestamp wrap, reordered pictures, cancellation, ring saturation and resampling. Check cue fallback with absent and duplicate members. Test rapid region changes, nonfinite parameters and bypass. Include no game media.
