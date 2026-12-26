<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Localization, dialogue, quests, and shared gameplay tables

## Provenance / Observation Scope

The supplied black-box observations cover user-owned GOG builds DD1 v2.0.0.21 EN and BD v1.4.9 EN. Counts, field labels and row shapes below come from those observations. File roles guide implementation. Confirm open layouts against local user-owned data during implementation and test the resulting rules with original synthetic fixtures.

## Localization in `text.cmp`

| Build and scope | Version | Sections | Entries in section 0 |
| --- | --- | ---: | ---: |
| DD1 | v6 | 4 | 850 |
| BD Act1 | v2 | 4 | 75 |

The little-endian header contains a `u32` version followed by a `u32` section count. Each section groups entries containing an identifier, a length-prefixed string payload and trailing metadata bytes, in that order. The counts above describe these samples only.

Select the v2 or v6 reader before reading sections. Reject unknown versions. Verify section framing, identifier and length widths, length units, terminator rules and metadata extent independently for each version. Never find the next entry by guessing where metadata ends. Cap counts and lengths, check arithmetic before advancing, and require each field to fit both the enclosing section and the file. Detect duplicate identifiers within the verified lookup scope.

## DD1 dialogue stores

| File | Role |
| --- | --- |
| `dialogids.dat` | Maps dialogue identifiers to dialogue or text references. |
| `dialogtxt.dat` | Stores referenced dialogue text. |
| `dialogs.div` | Describes dialogue graph nodes and links. |
| `mono.cmp` | Stores monologues and short spoken lines. |

All four internal record layouts await black-box verification. Establish framing, reference types and cross-file joins before resolving identifiers. Test each join with synthetic records, including missing targets and invalid offsets.

## BD quests and localization

Plain-text `.qst` definitions contain the observed directives below. Confirm delimiters, value types, repeatability and required fields before assigning defaults.

| Directive | Role |
| --- | --- |
| `quest id`, `quest name` | Quest identity and name |
| `quest status` | Quest state |
| `quest title`, `quest description` | Display fields |
| `deed morality`, `quest reward` | Morality and reward data |

Bound line length, field length and directive count. Accept LF and CRLF, trimming trailing syntax whitespace while preserving meaningful value whitespace. Represent absent optional fields explicitly. Reject missing required identifiers, conflicting definitions and invalid state references. Map quest and state keys to stable integer IDs in Ada independently of file enumeration order.

BD `.gsm` files contain CSV rows of the generic form `0,quest_id,...,text`. The ellipsis denotes intervening columns. Verify their meaning and the leading field's role. Respect quoted fields, doubled quotes, embedded commas and line endings inside quotes. Bound each logical row and field, reject incomplete quoting and validate numeric IDs for full conversion and range. Resolve rows through Act-scoped localization tables. Keep extracted text outside the repository.

## BD dialogue and shared tables

Act-specific `.dlg` trees connect speakers, conditions, actions and text keys. Confirm the node syntax and branch ordering. Validate unique node IDs and resolve every link and referenced key before evaluation. Traverse branches in a defined order, detect cycles during evaluation and enforce a fixed step limit per interaction so repeated links cannot stall simulation.

| BD `Common/` file | Role |
| --- | --- |
| `classlist.txt` | Character class definitions |
| `modifiers.txt` | Item and stat modifiers |
| `itemgen.txt` | Procedural item generation rules |
| `skills.dat` | Skill metadata |
| `skillcosts.txt` | Skill costs keyed to skill definitions |
| `strings.txt` | Shared localization strings |

Verify each table's framing, key scope, numeric ranges and references separately. Reject unresolved dependencies before publishing the tables.

## Encoding and runtime boundary

Verify encoding per build and store. ASCII-only samples cannot distinguish Windows-1252 from other extended Latin encodings. Check discriminating characters before selecting a decoder. At load time C23 validates source strings, converts them to normalized UTF-8 and bounds the expanded byte length. Reject invalid input without merging distinct identifiers through replacement or normalization. Keep display text in C23 and pass checked integer IDs or handles and bounded records to Ada. Under `gnat.adc` the Ada core uses neither heap allocation nor the secondary stack.

## Synthetic fixtures

Exercise both versions with distinct section counts, truncated metadata, overflowing lengths, unknown versions and duplicate IDs. Test extended Latin conversion and UTF-8 expansion at capacity. Cover missing directives, CRLF, quoted multiline CSV, invalid numeric keys, broken table joins, dangling graph edges and loops. Reorder inputs and verify identical IDs and evaluation results. Use invented strings only.
