# Troubleshooting

## Troubleshooting

- **Reporting a bug:** **Report a problem**, on the launcher's Home (Android: in its Settings) or in the game's
  Settings > About, writes a `.zip` (Android: a folder) with the logs and settings, no game data. If the game crashes
  before the settings open, run it once with `NX_REPORT=1`.
- **Windows Defender removes `acnh.exe`:** check the package's SHA-256 against the release's, then restore the file
  from Protection history; please also report it to Microsoft as incorrectly detected.
- **Tearing in full screen:** Settings > Video > VSync.
- **The game is refused as not 3.0.3:** install update 3.0.3 in your emulator and extract the ExeFS and RomFS again.
- **The build runs out of memory:** `JOBS=4 python3 tools/setup_acnh.py`.
- **The opening movie is black:** install `libvpx` and `libvorbis` and rebuild.
- **Logs:** `nx_play.log` in the data folder for the game, `logs/` for the setup stages.
