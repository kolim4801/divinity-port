# Divinity Port v3.0.0

Divinity Port v3.0.0 completes full L3 clean-room retail parity plus a
20-round forensic audit-and-close verification sweep for *Divine Divinity*
(DD1 v2.0.0.21) and *Beyond Divinity* (BD v1.4.9), plus an isolated Museum Mode
for *The Lady, The Mage, and The Knight* (LMK).

[Website](https://goodoldgames.dev/en/page/divinity) ·
[Public Source Code](https://github.com/kolim4801/divinity-port) ·
[Releases (v3.0.0)](https://github.com/kolim4801/divinity-port/releases/tag/v3.0.0)

## v3.0.0

Highlights of the v3.0.0 release (Phase A retail parity `A1`–`A6` + 20 forensic
audit-and-close rounds `R01`–`R20`):

- **Full Osiris & World Data:** Complete `story.000` goal/action parser
  (`478/478` DD1 goals, `5,882` calls, `598` NPC dialogs, `324` traders, `390`
  quest events, `60` `ExpForLevel` XP levels; `157/157` BD goals) plus
  clean-room `props`, `telpstates`, `quest_log`, `locations`, `regions`,
  `traps`, `itemgen`, `books`, and `osiobjects` loaders with portal unsealing
  and merchant affix seeding.
- **Retail Dialogs, Portraits & Journal:** Uncapped dynamic BD `.dlg`/`.gsm`
  parser covering all 1,055 retail files with pagination and `BLOCK_*` hops,
  DD1 `DefaultDialog` & Aleroth NPC alias bindings, scrollable multi-act Quest
  Journal, beveled bronze dialog portrait badge with retail `ML_FONT_01`
  speaker header, transcript preview, and pixel-fitted choice bars.
- **Complete RPG, Battlefields & Secret Switches:** 96 skills with clickable
  `[CAST]` buttons & cooldown locks, 4-recipe alchemy, charm socketing,
  carry-weight encumbrance, item tooltip durability colors & Trade barter
  summary, BD independent Death Knight Soul-Forge vitals & shared death/respawn,
  customizable Summoning Doll classes, Battlefield rift floors with
  auto-spawned `Next Floor Rift` portal, `Cell Escape Key` drop, `Collide.8`
  hit helper, and `DIV_ENT_SWITCH` secret wall switches revealing hidden stashes.
- **Authentic Retail Graphics, Lighting & Shroud:** Clean-room `ML_FONT_01`
  bitmap font rasterizer (`fontn1.fnt`), `roofs.dat`/`roofs.000` (137 roofs),
  `automap_*_1024.lzi`/`.lzb` strip index, uniform square `4×4` circular
  fog-of-war shroud (`128×256`, explored count persisted in `DIVS1 v5`), smooth
  quadratic radial torchlight glow, day/night tint, weather particles, and 15%
  radial deadzone normalization for 4:3 touch/controller side borders.
- **Streaming Audio, MPEG-1 Cutscene Cursor & Live Co-op:** Streaming
  `sound.cmp` directory reader, live `music_vol`/`sfx_vol` scaling,
  `region.000` zone EAX lookup, stop-before-free `div_live_audio_select_track()`
  & BD `Acts/Act1..5/Voice` cue scan, stateful sequential MPEG-1 PS stream
  cursor (`div_mpeg1_stream_*`), `DIVS1 v5` save persistence (`v1`–`v4`
  backward-compatible), `--save-dir` quicksave support, and live 2-player UDP
  lockstep co-op with animated P2 walk state, BD P2 actor render, and emerald
  overhead `"P2"` nameplate.
- **5-Preset / 4-Host Parity & VIM1S Memory Headroom:** 24/24 CTests passing on
  both `linux-x86_64-release` and `linux-x86_64-san` (ASan/UBSan/LSan clean),
  live peak RSS `60.62 MB` (DD1) / `152.15 MB` (BD) well within VIM1S 2 GB RAM,
  and exact `--abi-probe` / `--replay` SHA-256 parity across `linux-x86_64`,
  `linux-aarch64` (VIM1S), `win64` (Wine/SDL3), and `macos-arm64` (portable
  `DIV_PORTABLE_LINUX_DLOPEN` `linux-x86_64` package ready for handhelds).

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
