# Divinity Port v4.0.0

Divinity Port is a clean-room implementation of *Divine Divinity* (DD1) and
*Beyond Divinity* (BD), with an isolated Museum Mode for *The Lady, The Mage,
and The Knight* (LMK).

[Website](https://goodoldgames.dev/en/page/divinity) ·
[Public Source Code](https://github.com/kolim4801/divinity-port) ·
[Releases (v4.0.0)](https://github.com/kolim4801/divinity-port/releases/tag/v4.0.0)

## v4.0.0

- Populate the world from retail `data.000`, with live in-world shroud and portal resolution.
- Synchronize BD Soul-Forge instant death and default DD1's spawn to Aleroth.
- Run compiled Osiris `story.000` RETE graphs with real story callbacks.
- Stream retail roofs and fix automap, usernotes, `light.lib`, and heightmap parsers.
- Handle real UTF-8 `DIV_EVENT_TEXT_INPUT` and Backspace across backends and UI.
- Add `div_retail_ui_free`, retail TGA backdrops, and `ML_FONT_01` UI rendering;
  use retail `CPackedi.3c` portraits in Chargen and the retail font in NPC dialog.
- Add a 64-slot paginated inventory with retail icons, 10 equipment slots,
  alchemy, charms, doll class UI, and `DIVS1 v6` save persistence.
- Parse DD1 retail `books.000` (249 books) and provide a scrollable Book Reader modal.
- Embed `160x120` save preview thumbnails in `DIVS1 v7`, with nine canonical
  save slots, non-blocking probes, and strictly read-only Ada
  `div_ada_validate_snapshot` validation.
- Filter BD 3D one-bone `Bone*`/`Bip*` skeleton helper meshes during GR2 batch
  loading, eliminating stray rig boxes across 11 creatures while preserving
  legitimate one-bone rigid attachments such as `bone_armor`. The `Samuel` GR2
  `MaterialBindings` texture fallback remains a follow-up.
- 25/25 CTests passed on `linux-x86_64-release` and `linux-x86_64-san`
  (ASan/UBSan/LSan clean).

## Features

- Deterministic Ada 2022 core (`libdivinity_core.a`) with an ISO C23 shell.
- Classic and HD-2D renderers, 16:9 widescreen (`--widescreen`), and 4:3
  (`--aspect 4:3`) with Rivellon Gothic side borders. Choose
  `--borders touch|controller|art|off` for Compass Rose multi-touch, the
  controller quick-action deck, artwork, or no borders.
- Clean-room quality-of-life options include `--nightmare`, `--modern-balance`,
  and `Divinity.QoL` settings `Esc_Closes_Windows`, `Loot_All_Batch`, and
  `Camera_Pan_Speed_Pct` (50–300%).
- 1–2 player split-screen and lockstep co-op, Endless Battlefields, and the
  Dungeon Editor.
- EAX 3.0 DSP and zero-FFmpeg media decoders.
- Release presets for `linux-x86_64`, `linux-aarch64`, `win64`, and `macos-arm64`.

## Build and verification

Use CMake 3.25 or newer, a C compiler supporting `-std=c23`, GPRbuild, and an Ada
2022-capable GNAT toolchain and runtime for the target. Install the target SDL
development package for windowed builds (SDL3 on Win64, SDL2 by default on Linux
and macOS). Add `-DDIV_HEADLESS_ONLY=ON` at configuration time to build without SDL.

```sh
./tools/check-clean.sh
cmake --preset linux-x86_64-verify
cmake --build --preset linux-x86_64-verify
ctest --preset linux-x86_64-verify
```

The same commands accept `linux-x86_64-san` for C sanitizers or
`linux-x86_64-release`, `linux-aarch64-release`, `win64-release`, and
`macos-arm64-release` for releases. The ARM64 Linux and Win64 presets select
cross toolchains. Run tests on the target or supply a CMake cross-compiling
emulator.

- **Win64** — Set `-DDIV_WIN64_SDL3_ROOT=...` when configuring to override the
  target SDL3 prefix. The default comes from the `DIV_WIN64_SDL3_ROOT` environment
  variable, followed by the configured Win64 dependencies.
- **macOS arm64** — Set `GNAT_ROOT` to a GNAT installation containing `bin/gcc`.
- **Optional real-data verification** — Use `divinity-port --campaign dd1|bd|lmk
  --verify-real-data DIR` with an extracted game directory, or
  `divinity-port --verify-extras DIR` for GOG extras. For live test probes, set
  `DIV_RUN_LIVE_PROBES=1` and point `DIV_TEST_BD_DIR`, `DIV_TEST_LMK_DIR`, or
  `DIV_TEST_EXTRAS_DIR` to the corresponding local directories.

## License and game data

Divinity Port is an independent clean-room implementation licensed under
GPL-3.0-or-later. Bring your own legitimate GOG installers. The repository and
release packages contain zero copyrighted game assets. See
[CLEAN_ROOM.md](CLEAN_ROOM.md), [LEGAL.md](LEGAL.md), and [ROADMAP.md](ROADMAP.md).
