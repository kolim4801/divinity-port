Divinity Port 1.0.0 — macOS arm64 (Apple Silicon)

No game assets are bundled. Supply your own legitimate GOG installers for
Divine Divinity (DD1) and/or Beyond Divinity (BD). This is a clean-room,
zero-asset project.

Run ./divinity-setup for the guided interactive wizard, or run unattended:
./divinity-setup --unattended --source DIR --target DIR --manifest FILE [--extras-manifest FILE] [--repair] [--verify-only]

Start the game with:
./divinity-port --campaign dd1|bd --data-dir DIR
Choose --vanilla-rules for original rules or --modern-balance for modern balance.

F10: Photo Mode
F11: Toggle Classic / HD-2D Ultra rendering
F12: Screenshot

If Gatekeeper blocks a downloaded executable, remove its quarantine attribute
in Terminal: xattr -d com.apple.quarantine ./divinity-setup
Use the same command with ./divinity-port if needed.
