<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# World sectors, objects, and persistent state

## Provenance / Observation Scope

The supplied black-box observations cover user-owned GOG builds DD1 v2.0.0.21 EN and BD v1.4.9 EN. They identify file families, sector indexing, inventory pairs and a quest-log signature. The roles below are working interpretations where layouts remain open. Verify those layouts empirically during implementation and exercise them with synthetic fixtures. Streaming and commit rules specify port behavior.

## DD1 `main/startup/`

In the table, `x0..x4` denotes five matching suffixes. Verify how suffixes map to world areas before joining layers.

| File family | Purpose and checks |
| --- | --- |
| `data.000` | General startup state. Verify record boundaries and references to other stores. |
| `dialogs.000` | Dialogue state. Validate references against known dialogue IDs. |
| `world.x0..x4` | Sector offset tables locate streamed world geometry. Validate table indices and sector extents before reads. |
| `objects.x0..x4` | Object placement. Check object IDs, coordinates and sector membership. |
| `shroud.x0..x4` | Fog-of-war coverage. Check grid dimensions and mask extent against the corresponding area. |
| `extfree.x0..x4` | Tentative free-space bookkeeping. Verify units and ownership before interpreting ranges as reusable. |
| `inv.i0..i2` and `inv.b0..b2` | Each inventory index references the blob with the same numeric suffix. Check every referenced span against that blob. |
| `items.000` | Item records. Validate item identities and inventory links. |
| `mapflags.000` | World map notes and markers. Bound annotation lengths and validate map positions. |
| `quest_log.000` | Quest log and progress. The observed header starts with ASCII `ML3ID` followed by a NUL terminator. Check both before reading records. |
| `quickinfo.000` | Tentative quick-access metadata. Verify entry counts and target references. |
| `telpstates.000` | Teleport states. Validate destination IDs and state values. |
| `info.000` | General metadata. Verify field lengths and associations with startup state. |

Internal sub-record layouts remain open, including byte order, field widths, offset bases, empty-sector markers, mask packing and inventory record framing. A matching signature alone cannot establish a valid quest log.

## BD Act data

Keep `Dynamic/` and `Dat/` resources under `Acts/Act1` through `Acts/Act5` scoped to their Act. Include the Act in cache keys and reference resolution. Verify file placement and suffix associations per Act before pairing layers.

| Family | Role |
| --- | --- |
| `world.*`, `objects.*` | Sector geometry and object placement |
| `height.*` | Additional BD terrain height layer. Verify sample scale, signedness and alignment with geometry. |
| `shroud.*`, `extfree.*` | Visibility and presumed free-space metadata |
| `roofs.000` | Roof layer streamed by sector or tile |
| `diary_flags.txt` | Diary progress flags keyed to Act state |

For Battlefields, `bf_config.txt` supplies generation settings, `bf_dgen_layout.txt` describes dungeon layout templates and `bf_story.txt` associates story rules with generated content. Verify directive syntax and reference semantics. Bound lines, template counts, dimensions and expansion steps. Reject conflicting IDs, missing references and impossible ranges before generation. Run generation in bounded Ada state with an explicit seed and stable template order. Identical templates and seeds must yield identical layouts or the same bounded failure.

## Bounds and streaming

Validate world coordinates against the area's origin and dimensions before converting to sector and local coordinates. Check each axis separately. Check multiplication and addition for overflow when computing the linear sector index and its byte position. Require the complete table entry to fit, then check the resolved offset against file length and the sector size against the remaining bytes. Verify offset ordering before deriving lengths from adjacent entries.

Use a fixed-capacity LRU sector cache keyed by game, Act or area, layer, sector and state generation. Stream only requested sectors. Limit decoded bytes as well as entry count. Pin active sectors and stage dirty state before eviction. If no slot is available, defer loading or return a bounded failure. Include indexes, scratch space and pending writes in the overall VIM1S targets of under 256 MiB for DD1 and under 384 MiB for BD. Ada uses fixed storage with no dynamic heap or secondary stack under `gnat.adc`.

## Atomic Act transitions and saves

1. Validate the incoming Act and retain the current Act until commit. Stage changed dynamic state in a temporary sibling file or a recoverable journal on the same filesystem.
2. Verify staged lengths, references and checksums. Flush buffered writes and sync staged data before publication. Keep the previous committed state available.
3. For one file, atomically replace the target. For a save directory or several Act files, stage a complete generation, sync its files and directories, then atomically replace one manifest selecting that generation. Separate file replacements cannot guarantee a consistent directory.
4. Sync the containing directory where supported, then publish the new Act in memory. On restart select a complete verified generation and discard incomplete staging only after recovery. Retain the previous generation until the new commit is durable.

## Synthetic fixtures

Use invented sectors and records only. Exercise boundary coordinates, overflowing table arithmetic, truncated sectors, mismatched layers, invalid inventory spans, missing signature terminators and broken object links. Force cache eviction with pinned and dirty entries. Repeat seeded generation with valid and cyclic templates. Interrupt each commit step and verify that recovery exposes one complete old or new generation with no mixed Act state.
