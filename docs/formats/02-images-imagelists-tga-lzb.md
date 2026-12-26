<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Images, image lists, TGA screens, and compressed tiles

## Provenance / Observation Scope

The empirical observations below are supplied for user-owned GOG builds DD1 v2.0.0.21 EN and BD v1.4.9 EN. They are reported observations, not measurements performed for this document. No external game directories or binaries were scanned. Open fields require empirical verification during implementation with user-owned installations and original synthetic fixtures; keep extracted assets out of the repository.

## Color and world packed image banks

DD1 reportedly has 13 `CPackedi.*c` / `CPackedb.*c` pairs and BD `Static` has at least 14 packs. The index consists of 56-byte little-endian records:

| Field | Storage |
| --- | --- |
| offset, width, height, flags | Four 32-bit words |
| x_min, y_min, x_max, y_max | Four 32-bit words |
| packed_pivot | One 32-bit word |
| reserved | Five 32-bit words |

Verify the signedness of bounding coordinates and the bit semantics of flags and packed pivot empirically. Do not infer meanings from unknown bits or reserved words. Check record alignment, counts, dimensions, coordinate relationships and offsets before use.

At each index offset, the blob has a little-endian frame: unsigned 32-bit total size; unsigned 8-bit tag `0x1f`; unsigned 32-bit payload size; unsigned 32-bit header field; six unsigned 16-bit geometry fields `w`, `h`, `x0`, `y0`, `w2`, `h2`; and an RLE-encoded pixel stream. The precise size-field inclusion rules, header meaning, geometry relationships, pixel format and palette remain open. Validate both size fields against the verified framing, file extent and minimum header; check all arithmetic for overflow. Cap dimensions and decoded size, then ensure each RLE run fits the remaining `w * h` output pixels and its encoded input. Reject truncated, overlong and otherwise malformed runs. Use bounded decode scratch buffers and verify pixel and palette interpretation before rendering.

## Alpha and hero banks

`APackedi.*` / `APackedb.*` use 16-byte index records referencing blob entries used for alpha masks, UI elements and animation lists. Exact field layout and pixel and alpha encoding remain open. Validate record alignment, references, lengths and decode limits once framing is verified.

Hero `*.idc` / `*.bic` files form separate character index/blob sprite pairs for player and hero frames. Record stride and frame framing require empirical verification. Apply the same checked offset, size and bounded decode principles without assuming they match the color banks.

## Collision and roof data

`Collide.*` contains collision bounds or mask data aligned with sprite or tile indices. Verify its layout and index association; validate coordinates, non-negative extents and arithmetic before use. Evaluate collision with deterministic integer operations in the Ada core.

`roofs.dat` / `roofs.000` are reported at approximately 209 MB for DD1 and 61 MB for BD Act3. Load sectors or tiles strictly on demand and stream them; never load a whole roof file into RAM. Verify sector framing, offsets and decoded limits with synthetic fixtures.

## TGA screens

`back*.tga` and `load_screen_*.tga` use Truevision TGA. Support uncompressed or RLE true-color and indexed variants as encountered. Strictly validate header fields, image type, color-map ranges, pixel depths, dimensions, offsets and input extent; cap dimensions and checked decoded allocation sizes. Honor the origin descriptor for bottom-up and top-down images and any horizontal orientation supported by the descriptor. Decode alpha safely according to the verified pixel depth and attribute bits, and avoid treating absent alpha as unintended transparency. Reject RLE packets that exceed the remaining pixels or input. Use a small bounded decoder without a heavy external image library.

## Compressed automap tiles

`automap_*.lzi` indexes offsets into compressed tile-map blobs in corresponding `.lzb` files. Exact index entries, compression and tile framing remain open. Validate offsets and sizes against the blob file with overflow checks; cap compressed input, decompressed tile size and work per tile to resist decompression bombs. Stream and decode individual tiles for minimap and world-map rendering rather than loading the full map.

## Rendering and budgets

Pack decoded sprites into GLES2 texture atlases subject to device texture limits, with bounded atlas dimensions and a bounded LRU sprite cache sized for Mali-G31 MP2. Account for atlas padding, texture memory, staging and decode scratch space. The overall VIM1S targets are under 256 MiB for DD1 and under 384 MiB for BD; eviction and streaming must keep all subsystems within the applicable budget.

## Synthetic fixture checklist

Use original synthetic fixtures only. Verify index strides, frame size conventions, geometry, flags, pivot, palette and alpha encodings, collision association, roof sectors, and automap compression and tile framing before treating them as established. Exercise truncated records and frames, out-of-range offsets, integer overflow, inconsistent dimensions, invalid coordinates, malformed or excessive RLE runs, both TGA vertical origins and alpha cases, oversized decompression, cache eviction and streamed tile access. Keep real assets out of the repository.
