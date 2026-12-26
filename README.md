# Divinity Port

Divinity Port is an in-development native port of Divine Divinity (DD1) and
Beyond Divinity (BD). Ada 2022 provides the deterministic game core as
`libdivinity_core.a`. C23 provides the app shell, SDL integration, rendering,
audio, VFS, setup verification, and networking.

| Target | Platform or budget |
| --- | --- |
| Linux x86_64 and ARM64 | SDL2 by default |
| VIM1S | 60 FPS at 720p and 1080p, below 256 MiB for DD1 and 384 MiB for BD |
| Steam Deck | Linux x86_64 |
| Win64 | SDL3 by default |
| MSI Claw | 1920×1200 at 120 Hz |
| macOS arm64 | SDL2 by default |

Use CMake 3.25 or newer, a C compiler supporting `-std=c23`, GPRbuild, and an Ada
2022-capable GNAT toolchain and runtime for the target. Install the target SDL
development package for windowed builds. Add `-DDIV_HEADLESS_ONLY=ON` at
configuration time to build without SDL.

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

Bring your own legitimate GOG installers. Game media stays outside the
repository. See [CLEAN_ROOM.md](CLEAN_ROOM.md), [LEGAL.md](LEGAL.md), and
[ROADMAP.md](ROADMAP.md).
