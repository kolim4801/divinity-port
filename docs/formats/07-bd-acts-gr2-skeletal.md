<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Beyond Divinity Acts, skeletal models, and Museum Mode

## Provenance / Observation Scope

The supplied black-box observations cover the user-owned GOG build BD v1.4.9 EN and the separate LMK installer identified below. The GR2 counts cover the complete reported BD corpus. Mount, loader and rendering rules describe port requirements. Verify open schemas during implementation and test them with original synthetic fixtures.

## Five-Act virtual filesystem

Each root from `Acts/Act1` through `Acts/Act5` contains `Dat/`, `Dialogs/`, `Dynamic/`, `Localizations/`, `Map/`, `Music/`, `Quests/` and `Voice/`. The shared roots `Static/` and `Common/` sit outside the Act directories.

Mount installed files read-only. For mutable state, look first in the active save's writable Act overlay, then in that Act's base mount. Direct writes only to the overlay. Keep shared paths explicit and never resolve a missing file through another Act.

Normalize separators, remove redundant separators and current-directory components, and reject absolute paths, parent traversal and mount escapes. Build case-insensitive lookup keys on every host, including POSIX, using a fixed locale-independent case mapping. Preserve original spelling for reads. Reject ambiguous keys within a mount so enumeration order cannot change resolution.

Stage and validate the incoming mount before switching. Follow the [atomic Act transition and save protocol](04-world-sectors-objects.md#atomic-act-transitions-and-saves) for outgoing state. On success advance the Act generation, invalidate old Act handles and cache entries, and discard stale asynchronous results. On failure retain the previous committed state and active mount.

## Granny 2 container observations

All 1,027 of 1,027 `.GR2` files reported container version 6, with zero bad files in the survey. This establishes container coverage only. Full model and animation decoding remains unverified.

| Section format | Observed population | Storage |
| --- | ---: | --- |
| `fmt=0` | 2,648 non-empty sections | Uncompressed, stored size equals expanded size (`size == exp`) |
| `fmt=1` | 8 sections across 2 files | Compressed |

The only files containing compressed sections were `nvidialogo.GR2` and `Artwork/Raan/Raan_Child_Armed.gr2`.

### Standalone C23 loader

Validate version 6 and the entire section table before resolving references. Check count-times-stride arithmetic, section offsets and stored lengths against the file extent. Cap individual expanded sizes and their checked cumulative sum before allocating scratch space. For `fmt=0`, require equal sizes and read directly through a bounded section view.

For `fmt=1`, limit input to the stored span and output to the validated expanded size. Require exactly that many output bytes and bound decoder work. Reject truncation, excess output and stalled decoding. For an unsupported variant, return a bounded diagnostic and use a placeholder or skip the optional asset. Never publish a partial model.

Resolve relocations as checked section indices and relative offsets. Validate the entire source slot and target object span, including alignment, before access. Never interpret file values as native pointers. Bound traversal depth and visits, reject relocation cycles and distinguish shared targets from active traversal cycles.

Open questions include section field offsets, compression variants, relocation encoding, object graph types, skeleton hierarchy, bind transforms, joint weights, animation curve interpolation and time units. Verify each before enabling dependent rendering paths.

## GLES2 joint palettes

On VIM1S with Mali-G31 MP2, query `GL_MAX_VERTEX_UNIFORM_VECTORS` at startup. For each shader variant reserve all non-joint vertex uniforms, including projection, view and lighting. Divide remaining vectors by the verified vector cost per joint, rounding down. Check shader linking and indexing limits before accepting that capacity. Never assume a fixed maximum. Keep palette buffers, duplicated vertices, staging and caches within the overall BD target of less than 384 MiB.

Evaluate joints in stable parent-before-child order at a fixed animation sample time. Combine each model-space pose with its inverse bind transform using one matrix convention. Prefer a 4×3 affine transform stored as three four-component rows when precision permits. Two four-component vectors can encode a rigid dual quaternion only after verifying transform compatibility, blending and precision. Preserve scale and shear through an affine path.

Visit triangles in source order. Collect joints with nonzero weights and close the current batch before adding a triangle that would exceed capacity. Sort each batch's joint IDs, remap vertex influences to compact local indices and duplicate boundary vertices as needed. Preserve triangle order and weights. Use CPU skinning for an oversized single triangle, unusable shader capacity or headless tests.

## Isometric foot anchor

Use the same world ground point, terrain elevation and isometric projection as a sprite actor. Align the model's authored foot anchor to that projected point. Keep animation offsets relative to the anchor so a lifted foot cannot change depth ordering. Sort by the sprite layer and projected ground Y with the same stable tie-breaker. Place shadows and selection rings at the ground point and derive collision footprints from simulation coordinates independently of animated mesh bounds.

## Isolated LMK Museum Mode

The optional legacy viewer for `setup_lmk_1.0.0.3.exe` uses dedicated read-only adapters behind a Museum Mode feature flag. Keep its mounts, lookup tables and caches separate from DD1 and BD runtime paths. The observed families have the following provisional roles.

| Family | Role |
| --- | --- |
| `APACKEDB/I` | Packed sprite and image blobs and indices |
| `COLLIDE` | Collision bounds |
| `EGGS.000` | Legacy entity and world data |
| `WORLD.000` | Legacy world map |
| `music/*.wav` | Loose PCM audio tracks |

Exact internal schemas remain unverified. Similar names alone do not establish compatibility with the main readers.

## Synthetic fixture plan

- Exercise a minimal v6 direct section and a compressed stub with exact, short and excessive output. Check invalid spans, shared targets, cycles and unsupported variants. A stub tests framing only.
- Test palette splitting below, at and above capacity, including a single oversized triangle. Compare remapped skinning with CPU results and check anchor alignment against a synthetic sprite.
- Mount mixed-case paths in two Acts, test collisions and overlay precedence, then simulate successful and interrupted switches. Verify stale handles fail after commit and Museum Mode stays isolated.

Use no game assets in fixtures.
