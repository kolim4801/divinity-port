# Divinity Port agent instructions

- Keep Ada 2022 simulation, rules, Osiris, quests, campaign, co-op, legacy, and
  replay in `src_ada/`. Keep the C23 platform, SDL, renderer, audio, VFS, setup,
  networking, and app shell in `src_c/`. Public ABI headers live in `include/`
  and tests in `tests/`.
- Respect task ownership. Edit only assigned paths and coordinate ABI changes
  across the C, Ada, and test owners. Follow `CLEAN_ROOM.md` and `LEGAL.md`.
- Use no Python, C++, Free Pascal, or FFmpeg. Use C23 for tools and build C with
  `-std=c23 -Wall -Wextra -Werror`. Put temporary files in `/srv/storage/tmp`.
- Apply `gnat.adc` to Ada builds. It forbids heap allocation, the secondary
  stack, and tasking. Keep assertions and overflow checks enabled. Catch
  unexpected exceptions at the Ada FFI boundary.
- Run `tools/check-clean.sh` and use the matching CMake configure, build, and test
  presets. Use `linux-x86_64-verify` for local verification and
  `linux-x86_64-san` for C sanitizers. Release presets are `linux-x86_64-release`,
  `linux-aarch64-release`, `win64-release`, and `macos-arm64-release`.
