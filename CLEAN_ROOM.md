# Divinity Port clean-room policy

DIVINITY_PORT_CLEAN_ROOM_SOURCE

Divinity Port is a native Ada 2022 and C23 implementation of Divine Divinity and
Beyond Divinity. Write original source from independently documented behavior
and lawful black-box observations of legitimate installations.

- Observe gameplay, inputs, outputs, and documented file formats. Record the
  game version, observation method, and expected behavior in reproducible notes.
- Use public format specifications and original synthetic fixtures. Record the
  provenance of any specification, dependency, or contributed test material.
- Do not decompile, disassemble, or translate the original executables. Keep
  decompiler output and proprietary source, binaries, assets, and extracted game
  data out of implementation notes, patches, fixtures, and distributions.
- Keep local installations and extracted game data outside the repository. Run
  `tools/check-clean.sh` before submitting a patch.
