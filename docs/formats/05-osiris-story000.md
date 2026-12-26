<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Osiris story containers and deterministic evaluation

## Provenance / Observation Scope

The supplied black-box observations cover user-owned GOG builds DD1 v2.0.0.21 EN and BD v1.4.9 EN. Sizes and header values describe these samples. Companion roles are provisional. Verify open fields against user-owned files during implementation and test the resulting rules with synthetic stories. The capacity and scheduling policies below are proposed port requirements.

## DD1 `main/startup/story.000`

The observed file is exactly 3,983,383 bytes. Read the following fields in order, counting offsets from zero.

| Position | Observed content |
| --- | --- |
| Start | One NUL byte (`0x00`) |
| Banner | ASCII ending in `Version 1.4.` |
| Binary version | Tuple representing 1.4 |
| Runtime version | ASCII `2.7.68` |
| Remaining header | Zero padding up to but excluding offset `0xba` |
| Offset `0xba` | Two little-endian `u32` fields with values 128 and 14322, respectively |

Bound banner and version reads to the header. Check agreement between the version representations and reject unsupported versions. Verify tuple widths, string delimiters and the meaning of the two integers before using them as counts or offsets.

String tables contain NUL-terminated identifiers obfuscated with single-byte XOR `0xAD`. Symbols include object and character class identifiers. Restrict decoding to validated string spans. Confirm whether the terminator participates in the transform before scanning for it. Reject unterminated or oversized identifiers. Keep section boundaries, rule and goal encodings, database schemas, fact arguments and cross-reference namespaces open until independently verified. Validate every typed reference before activating a story.

## Companion data

| File | Role and open questions |
| --- | --- |
| DD1 `story.001` | Exactly 359,901 bytes observed. Verify whether it overlays or supplements the primary story and how conflicts resolve. |
| `binary.div` | Compiled story/runtime artifact. Verify section table layout, offsets and dependencies. |
| BD `osinames.000` | Act-specific name and symbol table. Verify record framing, encoding and ID scope. |
| BD `osiobjects.000` | Act-specific object bindings. Verify record layout and joins to symbols and world objects. |

## Bounded C23 to Ada 2022 interface

C23 owns file I/O, any verified decompression, XOR decoding, framing checks and translation into integer-indexed `div_osiris_ir_*` intermediate representation (IR) records. Check every count, product and span before reading or expanding data. The 32-byte `div_osiris_ir_header_t` carries magic, IR version, fact, rule, goal, string and event counts, then a reserved word. Validate string storage bytes separately from string count. Pass bounded indices and spans across the interface without file pointers.

Use the following provisional fixed ceilings per active story. Confirm them against record sizes, supported workloads and VIM1S memory measurements before freezing a replay profile.

| Resource | Maximum |
| --- | ---: |
| Symbols and string entries, each | 65,536 |
| Live facts | 65,536 |
| Rules | 32,768 |
| Goals | 8,192 |
| Pending events | 4,096 |
| Decoded string storage including terminators | 4,194,304 bytes |

Check limits before publishing IR or committing a transition. On overflow return a fixed-size diagnostic containing an error code, resource kind, failing index or offset and limit. Preserve the prior valid state. Never truncate a table or silently drop events. Ada owns fact transitions, rule evaluation, dispatch and replay under `gnat.adc`, with no heap allocation, secondary stack or tasking.

## Tick ordering and work limit

Order events by due tick then enqueue sequence, rules by descending priority then ascending stable rule ID, and facts by ascending stable fact ID. Assign IDs reproducibly and enqueue consequences in evaluation order. Pointer addresses, hash iteration and elapsed time must never decide ordering.

Propose a hard cap of 4,096 inference steps per simulation tick on VIM1S and all replay peers. Charge each event dispatch, candidate test, fact probe and rule firing before execution. Split variable-length operations into bounded steps. Queue recursive consequences. At exhaustion suspend before the next step and retain the queue, evaluation cursor and staged changes. Resume next tick without repeating effects. Include this continuation, sequence counters and budget profile in replay state.

## Synthetic fixtures

Hand-author minimal stories with invented identifiers. Check XOR decoding, missing terminators, conflicting versions, truncated padding, invalid references and each capacity at and just above its limit. Drive a cyclic rule past the tick cap and compare per-tick state and event order across platforms, including save and resume at exhaustion.
