# Troubleshooting

## Troubleshooting

- **Reporting a bug:** Settings > About > **Create problem report** writes a `.zip` with the logs and settings (no
  game data). If the game crashes before the settings open, run it once with `NX_REPORT=1`.
- **Windows Defender removes `acnh.exe`:** check the package's SHA-256 against the release's, then restore the file
  from Protection history; please also report it to Microsoft as incorrectly detected.
- **Tearing in full screen:** Settings > Video > VSync.
- **The game is refused as not 3.0.3:** install update 3.0.3 in your emulator and extract the ExeFS and RomFS again.
- **The build runs out of memory:** `JOBS=4 python3 tools/setup_acnh.py`.
- **The opening movie is black:** install `libvpx` and `libvorbis` and rebuild.
- **Everything runs too fast:** the folder was prepared without the native frame rates; set the frame rate to 30 or
  prepare again.
- **120 FPS runs at half speed:** the screen refreshes at 60 Hz and VSync holds the game there; use a 120 Hz screen,
  turn VSync off, or pick 60.
- **Logs:** `nx_play.log` in the data folder for the game, `logs/` for the setup stages.
