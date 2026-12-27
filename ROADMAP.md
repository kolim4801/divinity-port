# Roadmap

| Milestone | Deliverables and exit checks |
| --- | --- |
| L0 | Establish the CMake/GPR scaffold and C/Ada ABI. Add the VFS, GOG setup verification, and a headless fixed-step tick. Verify ABI layout, fixture reads, installer hash handling, and zero allocations during a tick. |
| L1 | Add archive readers, asset decoding, and the SDL renderer. Use synthetic format fixtures and verify that representative maps and media load from local installations. |
| L2 | Implement world simulation, rules, Osiris, quests, and UI. Verify deterministic replay and complete representative gameplay and quest sequences. |
| L3 | **Complete (`v2.0.0`):** Full *Divine Divinity* and *Beyond Divinity* retail parity — multi-map streaming, retail save import, BD 3D creatures, exact `story.000` Osiris VM, 490 DD1 dialog trees, retail UI/RPG/crafting/barter/Doll, zero-FFmpeg MPEG-1 I/P/B+MP2 & Bink 1 (`BIKi`/`BIKf`) video + RDFT/DCT audio, `music.dat`/`reverbs.dat`/`reverbregions.dat`/`voice.cmp`, live UDP `--host`/`--join` co-op, `--input-script`, portable Linux `dlopen`, and 4-way SHA-256 parity across `linux-x86_64`, `linux-aarch64` (VIM1S), `win64`, and `macos-arm64`. |
