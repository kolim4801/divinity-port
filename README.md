# Divinity Port v1.1.0

Divinity Port v1.1.0 is the stable public release of a unified native port for
*Divine Divinity* (DD1 v2.0.0.21) and *Beyond Divinity* (BD v1.4.9). It includes
an isolated Museum Mode for *The Lady, The Mage, and The Knight* (LMK).

[Website](https://goodoldgames.dev/en/page/divinity) ·
[Public Source Code](https://github.com/kolim4801/divinity-port) ·
[Releases (v1.0.0)](https://github.com/kolim4801/divinity-port/releases/tag/v1.0.0)

## v1.1.0

Authentic GOG asset rendering supports LZO1X-compressed `CPackedi/b.*c` banks
0, 2, 3, 8, and 12; 1024×512 row-major `world.x0` with object sprite IDs
`(w1>>10)&0x3FFF`; and bilinear 513×1025 `shroud.x0`. Authentic Bank 8/3
HUDs and Granny2 v6 `.GR2` meshes with BGR565 textures use software Z-buffered
character compositing. Select assets and viewpoint with `--data-dir`,
`--save-dir`, and `--camera TX,TY`. The project remains 100% clean-room,
GPL-3.0-or-later, with zero bundled game assets.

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
  variable, then `$WIN64_DEPS/SDL3-3.4.22/x86_64-w64-mingw32` if `WIN64_DEPS` is
  set, or `/usr/x86_64-w64-mingw32`.
- **macOS arm64** — Set `GNAT_ROOT` to a GNAT installation containing `bin/gcc`.
  The build also checks `$HOME/tools/gnat-arm64/gnat`.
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
