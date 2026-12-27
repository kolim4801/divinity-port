# Divinity Port v2.0.0

Divinity Port v2.0.0 reaches full L3 clean-room retail parity for
*Divine Divinity* (DD1 v2.0.0.21) and *Beyond Divinity* (BD v1.4.9), plus an
isolated Museum Mode for *The Lady, The Mage, and The Knight* (LMK).

[Website](https://goodoldgames.dev/en/page/divinity) ·
[Public Source Code](https://github.com/kolim4801/divinity-port) ·
[Releases (v2.0.0)](https://github.com/kolim4801/divinity-port/releases/tag/v2.0.0)

## v2.0.0

Highlights of the v2.0.0 L3 retail-parity release:

- **World & 3D Creatures:** Multi-map world streaming (`--map`), retail save
  import (`--import-retail-save`), DDA line-of-sight, DD1 8-directional
  character animation, and BD LRU 3D `.GR2` creature rendering.
- **Osiris Story VM & Dialogs:** Exact structural `story.000` parser and live
  Osiris VM, all 490 DD1 dialog trees (`dialogids.dat`, `dialogtxt.dat`,
  `dialogs.div`) with `4 + "More options..."` pagination, and recursive BD
  Act 1–5 quests.
- **Retail UI & RPG Systems:** Full retail Title / Chargen / Load / Options /
  Inventory (10 slots) / Skills / Trade screens (`--start-menu`, `--ui-screen`),
  crafting/alchemy/enchanting, pickpocketing/barter, Poison/Freeze/Stun/Burn
  status FX, BD Summoning Doll, and `DIVS1` v1/v2→v3 save migration.
- **Zero-FFmpeg Cutscenes & Retail Audio:** Clean-room ISO/IEC 11172-2 MPEG-1
  I/P/B video + MP2 audio decoder, clean-room Bink 1 (`BIKi`/`BIKf`) video +
  both RDFT (`0xE000`) and DCT (`0x7000`) audio decoders, `--decode-cutscene`
  (with `--frame N`), live `--play-cutscene` player, and retail `music.dat`
  crossfading, `reverbs.dat`/`reverbregions.dat` EAX presets, and streaming
  `voice.cmp` NPC voice playback.
- **Live Co-op, Scripting & Portable Linux:** 2-player non-blocking UDP
  lockstep co-op (`--host [PORT]` / `--join IP[:PORT]`) with 60-tick SHA-256
  checkpoint verification, deterministic `--input-script FILE` automation, and
  portable Linux `DIV_PORTABLE_LINUX_DLOPEN` builds (`dlopen` for SDL2, X11
  software fallback, and ALSA PCM with zero extra `DT_NEEDED`).
- **4-Way Deterministic Parity:** Exact `--abi-probe` and `--replay` SHA-256
  parity across `linux-x86_64`, `linux-aarch64` (VIM1S), `win64` (Wine/SDL3),
  and `macos-arm64`, verified across 20 synthetic CTests (release + ASan/UBSan).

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
