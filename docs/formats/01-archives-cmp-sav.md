<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Archives, audio definitions, and save containers

## Provenance / Observation Scope

The empirical observations below are supplied for user-owned GOG builds DD1 v2.0.0.21 EN and BD v1.4.9 EN. They are reported observations, not measurements performed for this document. No external game directories or binaries were scanned. Fields identified as open must be verified during implementation against user-owned installations and original synthetic fixtures; do not commit extracted assets or names.

## Audio containers: sound.cmp and voice.cmp

The reported inventory contains 8,379 entries, all 8,379 payloads verified and none bad:

| Container | Entries | Payloads |
| --- | ---: | --- |
| DD1 sound.cmp | 1,457 | 64 OggS and 1,393 RIFF WAV |
| DD1 voice.cmp | 2,079 | 2,079 OggS |
| BD Act1 voice.cmp | 893 | 893 OggS |
| BD Act2 voice.cmp | 1,209 | 1,209 OggS |
| BD Act3 voice.cmp | 1,472 | 1,472 OggS |
| BD Act4 voice.cmp | 1,269 | 1,269 OggS |

All integers in the directory are little-endian. A leading unsigned 32-bit entry count is followed by sequential records:

| Field | Representation |
| --- | --- |
| Name length | unsigned 32-bit integer |
| Name | Obfuscated filename bytes and a NUL terminator |
| Offset | unsigned 32-bit byte offset in the container |
| Size | unsigned 32-bit payload size in bytes |
| Reserved | unsigned 32-bit integer, observed as zero |

The exact relationship of the stored name length to the terminator remains to be verified. Each offset points to a standard unencrypted OggS (Ogg Vorbis) or RIFF (WAV) stream. Filename obfuscation is stream/position-dependent; support lookup by index or hash first, and resolve and verify decoding empirically against user-owned archives without embedding extracted names in the repository. A name-derived hash requires a verified decoding and normalization rule.

Bound the count, name lengths and directory extent before allocation or reading; reject zero lengths where a name or payload is required, missing terminators, truncated records and nonzero reserved values unless later evidence defines them. Lengths are unsigned, so reject negative values in any signed intermediate or external input. Check addition for overflow before testing offset plus size against file length. Detect duplicate and overlapping payload ranges and reject them unless verified sharing semantics are established; also reject ranges overlapping the directory. Validate stream signatures and framing without assuming a filename determines the codec.

Expose read-only VFS handles limited to the selected payload range, with checked seek and bounded streaming reads. Keep only a bounded index in memory and stream payloads on demand. The overall VIM1S memory targets are under 256 MiB for DD1 and under 384 MiB for BD; account for the index, active streams and decoder buffers within those budgets.

## music.dat

Reported counts are 43 entries for DD1 and 79 for BD Act1. Little-endian data begins with an unsigned 32-bit count, followed by records in this order: unsigned 32-bit cue length, cue ASCII bytes, unsigned 32-bit file length, file ASCII bytes, and unsigned 32-bit flag. Bound counts and lengths, check every read and integer addition, and require strict ASCII. Verify whether each stored length includes a trailing NUL and whether termination is mandatory; reject embedded or missing terminators according to the verified rule. The flag semantics are open.

## reverbs.dat

The reported data contains eight presets of floating-point EAX-style environmental acoustics parameters and 19 named region strings. Field order, float representation, string framing and parameter units remain open. Reject NaN and infinity; clamp finite parameters to documented safe ranges after their meaning and units are verified. Map supported parameters explicitly to software reverb or platform audio effects, with a deterministic fallback for unsupported effects.

## reverbregions.dat

This ASCII text defines named region volumes. Its conceptual grammar is `object {REGION_Name,idx,(a,b,c,d)}`; the identifiers and values here are generic placeholders. Parse whitespace tolerantly with bounded tokens and input size. Validate integer indices and finite floating-point values, reject malformed or out-of-range values and ambiguous duplicates, and provide lookup by region index or name. Confirm the components' spatial meaning and actual grammar before interpreting volumes.

## BD save containers

The BD `Acts/Act*/Map/game.sav` and `battlefield.sav` containers begin with a little-endian unsigned 32-bit entry count, reported as nine in Act1, followed by payload descriptors starting with `world.sav`. Exact descriptor boundaries and save-state payload layouts remain open for empirical Milestone implementation. Bound all counts and ranges and preserve unknown data only when its framing is established. Validate readers and writers with synthetic round-trip fixtures. Write updates to a separate file and commit atomically only after successful validation and durable flushing as supported by the platform; retain the prior save on failure.

## Open verification and synthetic tests

Verify filename transform and length conventions, archive range-sharing behavior, music string termination and flags, reverb fields and units, region grammar, and save descriptor and payload boundaries. Use original synthetic fixtures only: cover empty, truncated, oversized and overflowed fields; unterminated and non-ASCII strings; duplicate and overlapping ranges; invalid floats; bounded stream seeks; and interrupted save commits. Round-trip synthetic saves and compare their semantic content. Keep real assets out of the repository.
