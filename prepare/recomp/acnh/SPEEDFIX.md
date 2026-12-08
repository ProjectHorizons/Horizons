# speedfix45, speedfix60, speedfix120

tmouh's "ACNH 60 FPS + SpeedFix" v1.4.6 (https://github.com/tmouh/acnh-60fps, https://gamebanana.com/mods/722295),
licensed CC BY-NC 4.0 (https://creativecommons.org/licenses/by-nc/4.0/) by tmouh. One rate each:

- `speedfix<rate>.pchtxt`: its patch of main 3.0.3, unchanged (`ryujinx/mods/contents/01006F8002326000/ACNH <rate>
  FPS + SpeedFix/exefs/`: `speedfix45_main.pchtxt`, `speedfix_main.pchtxt`, `speedfix120_main.pchtxt`). The 45 FPS
  patch also sets each frame's present interval (1, 1, 2 vsyncs), the 120 FPS one 1 per frame in 120 Hz ticks; the
  60 FPS one leaves that to its SDK patch (`enabler_sdk.pchtxt`), which Project Horizons replaces with a present
  interval of 1 (`video.frame_rate = 60`, runtime/src/config.cpp).
- `speedfix<rate>.romfs`: its changes to the game's parameter files (`romfs/Pack/StaticParam.pack` from
  `pack*/StaticParam*.pack.ips`, and its three `romfs/Bcsv/` files), as text: each file's size and SHA-256 as the
  game has it, then the SpeedFix's bytes by offset. None of the game's own bytes; the preparation writes the files
  from the game's own RomFS into `mods/speedfix<rate>/` (prepare/prepare.cpp `speedfix_romfs`).

The recompiler builds each patch as a body of its own of every function it changes (`--variant`, once per patch),
which Project Horizons runs when its frame rate is set to that rate, as tools/setup_60fps.sh does.
