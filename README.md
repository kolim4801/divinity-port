# Divinity Port v1.2.0

Divinity Port v1.2.0 is the stable public release of a unified native port for
*Divine Divinity* (DD1 v2.0.0.21) and *Beyond Divinity* (BD v1.4.9). It includes
an isolated Museum Mode for *The Lady, The Mage, and The Knight* (LMK).

[Website](https://goodoldgames.dev/en/page/divinity) ·
[Public Source Code](https://github.com/kolim4801/divinity-port) ·
[Releases (v1.2.0)](https://github.com/kolim4801/divinity-port/releases/tag/v1.2.0)

## v1.2.0

The complete playable clean-room engine includes:

- An interactive 60 Hz SDL2/SDL3 windowed loop with WASD and 8-directional
  A* click-to-move, combat, spells, pyramids, barrelmancy, tactical pause,
  smooth indoor/outdoor roof fade, and `DIVS1` binary save/load via
  `--save-file`. Branching NPC dialogs and quests use real `story.000`,
  `text.cmp`, `.qst`, and `.dlg` data and the Ada Osiris VM.
- Pixel-accurate sprite drawing and sorting, layer-0 floor decals, BD Act 2
  colossal temple gate culling, aligned Bank 8 HUD bars and button slots,
  clamped De Boor B-spline Granny2 `.GR2` skeletal animation and cast shadows,
  and clean bitmap font glyphs.
- Live PCM WAV and `libvorbisfile` OGG streaming audio with OpenAL/EAX 3.0.
- A zero-FFmpeg ISO/IEC 11172-2 MPEG-1 cutscene decoder:
  `--decode-cutscene INPUT.mpg OUTPUT.png`.
- Exact 4-way SHA-256 parity across `linux-x86_64`, `linux-aarch64` (VIM1S),
  `win64` (SDL3), and `macos-arm64` (Cocoa SDL2).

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
- `linux-x86_64`, `linux-aarch64` (including VIM1S), `win64`, and `macos-arm64`,
  with cross-platform SHA-256 parity for deterministic verification.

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
