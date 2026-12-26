# Locked architectural decisions

## D-001 — Ada 2022 + C23 hybrid

Locked on 2026-12-26. Ada 2022 builds `libdivinity_core.a` and owns core simulation,
rules, Osiris, quests, campaign, co-op, legacy compatibility, and replay with zero
heap allocation, secondary stack, or tasking. C23 owns platform integration, SDL,
rendering, audio, VFS, setup verification, networking, and the app shell.

## D-002 — GOG reference media

Use `setup_divine_divinity_2.0.0.21.exe`, `setup_beyond_divinity_1.4.9_(23028).exe`,
its companion `setup_beyond_divinity_1.4.9_(23028)-1.bin`, and the GOG extras.
Verify reference media with SHA-256 and keep it outside version control.
The 2026-12-26 GOG intake measured 1,803,983,792 bytes for DD1 and
1,619,392 + 1,175,470,864 bytes for BD. The DD1 and BD Lady, Mage, Knight
ZIPs have identical SHA-256: `7c89c222c8767fe3337b192ba1d43c4e19b5e1bdb00d472c831cdadd6b787810`.

## D-003 — Platform and media dependencies

Use SDL2 by default on Linux `x86_64` and `aarch64`. VIM1S has SDL2 and lacks
SDL3. Use SDL3 on Win64 from `/srv/storage/tools/mingw64-deps/SDL3-3.4.22`.
Bink1 and EAX use pure C. Zero FFmpeg linkage, Python, C++, or Free Pascal.

## D-004 — Hardware targets and budgets

Target 60 FPS at 720p and 1080p on VIM1S, with memory below 256 MiB for DD1 and
384 MiB for BD. Target `1920x1200@120Hz` on MSI Claw. Support Steam Deck, Linux
`x86_64` and ARM64, Win64, and macOS `arm64`.
