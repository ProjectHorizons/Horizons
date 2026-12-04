<div align="center">

<picture>
  <img src="./assets/icons/ticketLogo.png" alt="Project Horizons's logo" height="200">
</picture>

# Animal Crossing: New Horizons Recomp

**A native PC port of Animal Crossing: New Horizons, made by static recompilation.**

</div>

<p align="center">
  <a href="https://discord.gg/BfkxwynZBM">
    <img src="https://img.shields.io/badge/Discord-Join%20Community-5865F2?style=for-the-badge&logo=discord&logoColor=white" alt="Discord Community">
  </a>
</p>

Project Horizons turns the Switch code of *Animal Crossing: New Horizons* (title ID `01006F8002326000`, **update
3.0.3**) into native code for your computer. It is not an emulator: the game's AArch64 machine code is translated
ahead of time into C++ and compiled for the host, the system services the game calls are reimplemented natively, and
the game's NVN graphics calls are translated to **Vulkan**. It is built on the framework of
[SuperMarioWonderRecomp](https://github.com/BelmanteGu/SuperMarioWonderRecomp).

> [!IMPORTANT]
> **No game files are included.** This repository contains no code, assets, keys or firmware from the game, and
> neither does anything the project shares. It does not decrypt or unpack game containers: it reads the ExeFS and
> RomFS that you extracted from your own legally obtained copy and builds the port from them on your computer. Never
> distribute the resulting executable or your game folder: they contain the game.

Join the [Discord](https://discord.gg/BfkxwynZBM) for help, testing and development updates.

## Contents

- [Features](#features)
- [Status](#status)
- [Disclaimer](#disclaimer)
- [Requirements](#requirements)
- [Installation](#installation)
- [Playing](#playing)
- [Saves](#saves)
- [Languages and mods](#languages-and-mods)
- [Building from source](#building-from-source)
- [Troubleshooting](#troubleshooting)
- [Repository layout](#repository-layout)
- [How it works](#how-it-works)
- [Credits](#credits)
- [License](#license)

## Features

- **Native code, no emulation.** The `main`, `sdk` and `subsdk0` modules are recompiled to C++; game pointers are
  host pointers.
- **NVN to Vulkan**, with the game's Maxwell shaders translated offline to SPIR-V by Ryujinx's (Ryubing's) shader
  translator.
- **Native 60 FPS** at the game's normal speed (tmouh's SpeedFix, built into the game's code when it is prepared),
  wider aspect ratios (16:10, 21:9, 32:9, phone ratios), FSR 1, and on Windows FSR 3.1/4 and DLSS (DLAA).
- **In-game settings screen** (F1, or Minus + Plus on a controller) in 12 languages.
- **Controllers** (anything SDL3 recognises), remappable keyboard, the mouse as the touch screen, and **Party Play**
  (up to four controllers) on macOS and Linux.
- **Saves:** import from JKSV, Checkpoint, yuzu and its forks, Ryujinx/Ryubing or another Project Horizons; export
  for JKSV and Checkpoint; automatic backups and save profiles.
- **Mods:** RomFS (LayeredFS) mods, NookKit JSON patch mods and Luau script mods ([modkit](modkit/README.md)),
  managed in the launcher.
- **Online:** Nextendo Online for Dodo Codes ([docs/NEXTENDO.md](docs/NEXTENDO.md)) and local play with PCs or a
  Switch running ldn_mitm ([docs/LOCAL_PLAY.md](docs/LOCAL_PLAY.md)).
- **amiibo** through a virtual reader, **DLC** from the game folder's `aoc/`, the island clock from the computer's.

## Status

A work in progress. The CPU recompilation (about 19 million instructions, none unhandled) and the shaders (6,200+
blocks, none invalid) are complete, and the game plays from the opening to free roaming on the island.

**Known issues**

- Some villagers (birds) may render with part of the head black.
- At 60 FPS, shooting down a balloon can crash the game: switch to 30 FPS for balloons.
- Nintendo's online services are never used; use Nextendo Online or local play instead.

**Platforms**

| Platform | State |
|---|---|
| Linux x86-64 | Tested (clang, Intel Iris Xe / Mesa) |
| macOS (Apple Silicon, MoltenVK) | Tested (M1) |
| Windows x86-64 | Release packages; builds with `tools/setup_acnh.py` (clang-cl, SDL3) |
| Android (Snapdragon, Turnip) | Tested on a Snapdragon 865; see [docs/ANDROID.md](docs/ANDROID.md) |

## Disclaimer

Project Horizons is an unofficial fan project, not affiliated with, endorsed by or sponsored by Nintendo. *Animal
Crossing* is a trademark of Nintendo. The project does not provide, and will not help you obtain, game files, keys or
firmware. A pre-commit hook ([tools/check_no_game_data.sh](tools/check_no_game_data.sh)) refuses commits that contain
game data; everything derived from your dump stays in `private/`, which git ignores.

This project was built with AI: nearly all new code, tools and documentation were written by Claude (Anthropic, via
Claude Code), directed and tested by people. Its base, SuperMarioWonderRecomp, was also AI-assisted.

## Requirements

### Your game files

The **ExeFS and RomFS of your own copy with update 3.0.3**, extracted with your emulator: in Ryujinx, right-click the
game > *Extract Data* > *ExeFS*, and again > *RomFS*; in yuzu or Eden, right-click > *Dump RomFS* (Full), with *Dump
ExeFS* on in the debugging settings. Any other version is refused. NSP, XCI and NCA files and keys are never read.

The launcher's **Prepare the game from your extracted files** turns them into a game folder: it recompiles the game's
code, converts the shaders and compiles the game for this computer (and, if you tick them, for other platforms,
Android included). `acnh_prepare`, beside the launcher, does the same from the command line
([prepare/README.md](prepare/README.md)). Folders prepared by ACNHRecomp-Importer are accepted as they are.

| Path in the game folder | Contents |
|---|---|
| `exefs/` | `main`, `sdk`, `subsdk0` and `main.npdm` |
| `romfs.pak` or `romfs/` | The game's files with the update applied (about 10.5 GB) |
| `aoc/<index>/` | Add-on content (DLC), optional |
| `game.ini`, `.import/` | What was prepared and the record of a finished preparation |
| `game/<platform>/`, `analysis/`, `spirv.pak` | The game's code for each platform, the modules as loaded, the shaders |

### To play

| System | Needs |
|---|---|
| Windows 10 or 11, x64 | A CPU with SSE4.2 (faster with AVX2), a GPU with a Vulkan 1.3 driver |
| Linux x86-64 | The same, and glibc 2.35 or newer |
| macOS 15 or newer | Apple Silicon |
| Android 10 or newer | Snapdragon with an Adreno 6xx or newer ([docs/ANDROID.md](docs/ANDROID.md)) |

The game's files take about 10.5 GB, and preparing needs more; the launcher checks the free space first.

### To build from source

clang 18 or newer, CMake, Ninja, Python 3, the .NET 10 SDK (or let the setup fetch it), a Vulkan 1.3 driver, 16 GB of
RAM (32 GB to compile with more jobs) and about 30 GB free.

```sh
# Ubuntu / Debian
sudo apt install build-essential clang lld cmake ninja-build patch curl python3-venv spirv-tools pkg-config \
     libvulkan-dev libsdl3-dev libvpx-dev libvorbis-dev mesa-vulkan-drivers vulkan-tools
# macOS (Homebrew)
brew install llvm cmake ninja sdl3 molten-vk vulkan-loader libvpx libvorbis
```

Windows: Python 3 and the Visual Studio C++ build tools; the setup fetches LLVM (clang-cl) and SDL3 itself.
`libvpx` and `libvorbis` decode the opening movie; without them it is black.

The setup downloads the rest into `private/third_party/`: a Python virtual environment (lz4, zstandard,
fonttools, cmake, ninja, capstone for the modkit tools), Vulkan-Headers, Dear ImGui and, when the system has no .NET 10, the .NET SDK. Ryubing's
shader translator is not downloaded: its three DLLs are in `third_party/ryubing/` ([below](#the-shader-translator)).

## Installation

### Release packages

The [releases](https://github.com/ProjectHorizons/Horizons/releases) hold no part of the game and need no compiler. The
files keep the project's former name (`ACNHRecomp-<version>-...`) so older launchers find their updates.

| File | System |
|---|---|
| `ACNHRecomp-<version>-windows-x64.zip` | Windows 10/11 x64 |
| `ACNHRecomp-<version>-macOS-arm64.zip` | macOS 15+, Apple Silicon |
| `ACNHRecomp-<version>-linux-x64.tar.gz` | Linux x86-64, glibc 2.35+ |
| `ACNHRecomp-<version>-android.apk` | Android 10+, Snapdragon ([docs/ANDROID.md](docs/ANDROID.md)) |

1. Unpack the package into a folder of your own.
2. Start the launcher: `ACNHRecomp Launcher.exe` on Windows (SmartScreen: *More info* > *Run anyway*);
   `Start ACNHRecomp.command` the first time on macOS (the app is not signed by Apple); `./Start ACNHRecomp.sh` on
   Linux.
3. Choose **Prepare the game from your extracted files** (or a game folder prepared before). The game starts.
4. The home page's **Add to desktop** (Windows, Linux) or **Install in Applications** (macOS) makes a shortcut.

The first start copies the bundled pt-BR fan translation and the SpeedFix's parameter files into the game folder
(`game.mod_fetch = off` in `config.ini` turns this off). The launcher checks GitHub for a newer release when it opens
(off in its settings). To update, replace the package folder; the game folder, saves and settings are elsewhere.

The desktop packages also work with [RecompLauncher](https://recomplauncher.com) (`recomplauncher.json`). It prepares
a game folder of its own, so export your island from the old one first.

### From the repository

```sh
git clone <this repository> ACNHRecomp && cd ACNHRecomp
tools/launcher.sh                                   # builds and opens the launcher, which runs the setup for you
python3 tools/setup_acnh.py --game ~/ACNH-game      # or the setup alone (Windows: py tools\setup_acnh.py ...)
```

`tools/setup_acnh.py` runs in stages and skips each stage whose output exists, so it can be run again after a failure.
`--out <folder>` puts everything in that folder instead of `private/acnh`.

| Stage | Output |
|---|---|
| Tools | `private/venv`, `private/third_party/*`, the shader tool |
| Game | `private/acnh/{exefs,extract/romfs,aoc}` linked to your folder, `analysis/*.bin` |
| Version | Checks that main is 3.0.3's (`tools/acnh_version.py`, `games/acnh/versions.txt`) |
| Recompile | `private/acnh/gen/{main,sdk,subsdk0}` (1.6 GB of C++) |
| Shaders | `private/acnh/spirv` |
| Fonts | `private/acnh/fonts` (button icons from the game's own font) |
| Build | `private/acnh/build/acnh` (1 to 2 hours the first time) |

`JOBS=<n>` sets the compile jobs, `FORCE=<stage>` redoes one stage (`game`, `recomp`, `shaders`, `harness`,
`glyphs`), `SPIRV_VAL=1` checks every converted shader with `spirv-val` (slow). For native 60 FPS, run `tools/setup_60fps.sh` once: it downloads tmouh's SpeedFix and recompiles `main`
with it.

## Playing

From a build of the repository: `tools/acnh_linux.sh [quality|balanced|intel|lightest]` or
`tools/acnh_mac.sh [quality|balanced|performance]`. The light presets render at 720p and turn the CPU-heavy audio
reverb off.

Open the settings screen with **F1** (controller: **Minus + Plus**). Changes go to `config.ini` in the data folder,
which can be edited by hand; environment variables override it.

| `config.ini` key | Values | Variable |
|---|---|---|
| `game.language` | `auto`, `en-US`, `en-GB`, `es`, `es-419`, `fr`, `fr-CA`, `de`, `it`, `nl`, `ru`, `ja`, `ko`, `zh-CN`, `zh-TW`, `pt-BR` | `NX_LANGUAGE` |
| `game.mods` | Comma-separated mod names | `NX_MODS` |
| `video.preset` | `custom`, `quality`, `balanced`, `low` | |
| `video.fullscreen` | `0`, `1` (F11 or Alt+Enter toggles it) | `NX_FULLSCREEN` |
| `video.mode` | `docked` (1080p), `handheld` (720p) | `NX_HANDHELD` |
| `video.resolution` | `native`, `360` to `2160`, `window` | `NX_RENDER_HEIGHT` |
| `video.upscaler` | `linear`, `fsr` | `NX_FSR` |
| `video.antialiasing` | `off`, `fxaa`, `ssaa15`, `ssaa2` | `NX_AA` |
| `video.shadows` | `on`, `low`, `off` | `NX_SHADOWS` |
| `video.aspect` | `16:9`, `auto`, `16:10`, `4:3`, `21:9`, `32:9`, any `W:H` | `NX_ULTRAWIDE` |
| `video.gpu` | `auto`, `discrete`, `integrated` | `NX_GPU` |
| `video.frame_rate` | `30`, `60` (60 needs a folder prepared with *Native 60 FPS*) | `NX_PRESENT_INTERVAL` |
| `video.frame_gen` | `off`, `builtin`, `lsfg` | `NX_FRAMEGEN` |
| `audio.reverb` | `0`, `1` | `NX_AUDIO_REVERB` |
| `input.layout` | `console`, `xbox` | |
| `input.key.<action>` | An SDL key name | |

Default keyboard: left stick W A S D, camera I J K L, D-pad arrows, A / B Space / Left Shift, X / Y X / F, L / R Q / E,
ZL / ZR Z / C, Plus / Minus Enter / Escape. A letter, digit or Space set to a button has to be held a moment, so that
typing a name presses no buttons.

## Saves

The island lives in `user/device_save/` in the data folder. The launcher's **Saves** page imports from JKSV or
Checkpoint backups (folders or `.zip`, also from a mounted SD card), yuzu and its forks, Ryujinx/Ryubing (Flatpak
installs included) and other Project Horizons folders; exports in the layout JKSV and Checkpoint restore on a console;
and keeps **save profiles** (`user/profiles/`). Before every import or restore the current save is backed up to
`user/backups/`; a replaced profile copy goes to `user/replaced/`, which is never deleted automatically. Quit the game
before switching profiles, and restart it after an import.

## Languages and mods

The game's 14 languages are available, chosen from the system on *Automatic*. **Brazilian Portuguese** is a community
fan translation, not part of this repository: releases copy it in at the first start; from a source build, install it
with `python3 tools/setup_acnh.py --mod ptbr=<package>.zip`.

- **RomFS mods** (LayeredFS): a folder or zip with a `romfs/` tree; the first enabled mod with a file at a path wins.
- **NookKit JSON patch mods**: Message, Bcsv and Pack patches applied in memory when the game mounts its RomFS.
- **Luau mods** ([modkit](modkit/README.md)): a folder or zip with a `main.luau`. A script can do anything the game
  can, so it stays off until you turn it on.

Import, enable, order and delete mods from the launcher's **Mods** pill; the choice is stored as `game.mods`. A mod
needs no ResourceSizeTable: file sizes are worked out from the files themselves (`games/acnh/resource_sizes.cpp`).

## Building from source

`tools/setup_acnh.py` is the supported path. The player for prepared folders (no game code of its own) is configured
with `-DNX_GAME_FROM_FOLDER=ON` and loads `game/<platform>/` from the game folder (`runtime/src/game_folder.cpp`).

- Recompiling `main` needs about 3 GB of RAM; compiling the generated C++ is the long step, and memory usually
  limits the job count.
- Contributors: `ln -s ../../tools/check_no_game_data.sh .git/hooks/pre-commit`.

### The shader translator

The shader tool (`tools/shader_tool`, built native by `tools/build_shader_tool.py`) links three DLLs of Ryubing,
committed in `third_party/ryubing/`: `Ryujinx.Graphics.Shader.dll` (with our changes to the SPIR-V back end),
`Ryujinx.Common.dll` and `Spv.Generator.dll` (`dotnet build src/Ryujinx.Graphics.Shader -c Release` in a Ryubing
checkout). The shader output depends on those DLLs: after replacing them, prepare the game again so its shaders are
converted again.

## Troubleshooting

- **Reporting a bug:** Settings > About > **Create problem report** writes a `.zip` with the logs and settings (no
  game data). If the game crashes before the settings open, run it once with `NX_REPORT=1`.
- **Windows Defender removes `acnh.exe`:** check the package's SHA-256 against the release's, then restore the file
  from Protection history; please also report it to Microsoft as incorrectly detected.
- **Tearing in full screen:** Settings > Video > VSync.
- **The game is refused as not 3.0.3:** install update 3.0.3 in your emulator and extract the ExeFS and RomFS again.
- **The build runs out of memory:** `JOBS=4 python3 tools/setup_acnh.py`.
- **The opening movie is black:** install `libvpx` and `libvorbis` and rebuild.
- **Everything runs twice as fast:** the folder was prepared without *Native 60 FPS*; set the frame rate to 30 or
  prepare again.
- **Logs:** `nx_play.log` in the data folder for the game, `logs/` for the setup stages.

## Repository layout

| Path | Contents |
|---|---|
| `prepare/` | The game folder's preparation: the recompiler (`prepare/recomp/`, C++), the game's library built with zig ([prepare/README.md](prepare/README.md)) |
| `runtime/` | The shared runtime: Horizon kernel, services, `nn::*` HLE, NVN to Vulkan, settings UI, platform layers |
| `games/acnh/` | ACNH-specific code: engine hooks for 3.0.3 (`hooks.txt`), `versions.txt` |
| `launcher/` | The launcher: preparation, file checks, setup pipeline, home page |
| `android/` | The Android app (Java) |
| `modkit/` | The Luau modding kit ([modkit/README.md](modkit/README.md)) |
| `tools/` | Setup, packaging and generator scripts; `tools/shader_tool/` (shader extraction and translation, C#), `tools/maxwell/` (texture and container readers, Python), `tools/android/` (APK, Turnip, libvpx) |
| `third_party/` | Capstone, Ryubing's shader DLLs and the licences of bundled components |
| `assets/` | Icons, fonts and platform resources |
| `tests/` | Runtime and launcher unit tests |
| `docs/` | Notes on the game, Android, online and local play, native 60 FPS, Metal, parallel replay, UI design |
| `private/` | Your dump, generated code and builds (git-ignored) |

## How it works

```
 your game files (exefs/, romfs/, aoc/)
          |
          |-- ExeFS: main, sdk, subsdk0 --> prepare/recomp/: AArch64 -> C++ -----------------+
          |                                                                                  |--> clang / zig --> the game
          |-- RomFS: Maxwell shaders ----> tools/shader_tool + Ryubing translator -> SPIR-V -+
          |
          '-- RomFS: models, textures, audio ... read at run time by runtime/ (C++):
                                             Horizon kernel, services, nn::* HLE, NVN -> Vulkan, SDL3
```

1. **CPU.** Each AArch64 function becomes a C++ function. The modules are mapped at fixed addresses, so a game
   pointer is a host pointer. Branches become `goto`, jump tables `switch`, and indirect calls go through a lookup
   table. Guest registers live in C++ locals inside a function (`prepare/recomp/regcache.cpp`), so the host compiler keeps
   them in registers. AArch64 AES instructions map to AES-NI where the CPU has it.
2. **Hooks.** `games/acnh/hooks.txt` lists instructions of main 3.0.3 that call the runtime first (native 60 FPS,
   wide screens, the mouse, amiibo); their handlers are the `NX_HOOK`s in `games/acnh/` and `runtime/src/`.
3. **SDK and system.** `sdk` (libc, libc++, `nn::os`, `nn::fs`, ...) and `subsdk0` (`nn::movie`) are recompiled too.
   The runtime is the dynamic loader and a minimal Horizon kernel, and replaces `nn::*` functions by name: file
   system and saves in host folders, input through SDL3, audio, and libvpx for the movies.
4. **Graphics.** The runtime's NVN functions record command buffers and replay them in Vulkan. Shaders are
   translated ahead of time from Maxwell to SPIR-V, keyed by the hash of the code block. Textures are de-tiled, and
   ASTC/BCn decoded.

More: [docs/ACNH.md](docs/ACNH.md) (the game's modules, RomFS and shaders).

## Credits

- [SirOMGitsYOU](https://github.com/SirOMGitsYOU): creator and maintainer of Project Horizons: amiibo / NFC, time
  travel, auto-start, the mod manager, NookKit mods, save profiles, Discord Rich Presence, the camera app, Nextendo
  online, the ultrawide flicker fix, FidelityFX / DLSS on Windows.
- [Rafacasari](https://github.com/Rafacasari): creator and maintainer of Project Horizons: the release workflow.
- [Nycolazs](https://github.com/Nycolazs): creator of the forked recomp, Project Dodo: recompilation, runtime,
  launcher and releases.
- [erickgodev](https://github.com/erickgodev): controller navigation, vibration, launcher fullscreen.
- [vzeol](https://github.com/vzeol): online and local play, Discord Rich Presence, Windows packaging, present pacing,
  the SpeedFix for 3.0.3.
- [YaBoi69er](https://github.com/YaBoi69er): HDR output and temporal AA / upscaling (DLSS, FSR 3.1–4, frame
  generation).
- [RonyNjr](https://github.com/RonyNjr): Party Play.
- [cashcon57](https://github.com/cashcon57): recompiler fixes.

Projects used or learned from:

- [SuperMarioWonderRecomp](https://github.com/BelmanteGu/SuperMarioWonderRecomp) (MIT): the base framework.
- [Ryujinx / Ryubing](https://codeberg.org/Software_arch/Ryubing) (MIT): the Maxwell shader translator, used offline.
- [Dear ImGui](https://github.com/ocornut/imgui) (MIT): the settings screen.
- [MHGURecomp](https://github.com/morerokk/MHGURecomp) by morerokk (MIT): the design of local play between PCs.
- [ldn_mitm](https://github.com/spacemeowx2/ldn_mitm) by spacemeowx2 (GPLv2): the LAN protocol local play speaks
  (reimplemented, no code taken).
- [RenoDX](https://github.com/clshortfuse/renodx) by Carlos Lopez Jr. (MIT): HDR output and tonemapping
  (`tools/shaders/hdr`, compiled with `tools/gen_spirv_inc.py`).
- [ACNH 60 FPS + SpeedFix](https://github.com/tmouh/acnh-60fps) by tmouh (CC BY-NC 4.0): the 60 FPS game-speed
  rescaling; its patch of main 3.0.3 is in `prepare/recomp/acnh/`, unchanged.
- [NookKit](https://github.com/acnhmodding/nookkit) by acnhmodding: the JSON patch mod format.
- [SDL3](https://github.com/libsdl-org/SDL), [Capstone](https://www.capstone-engine.org/), zstd, libvpx, libvorbis,
  AMD FidelityFX FSR 1.
- The menus' fonts and icons: [Fredoka](https://github.com/hafontia/Fredoka-One) and
  [Nunito](https://github.com/googlefonts/nunito) (SIL OFL 1.1), [Lucide](https://lucide.dev) (ISC) through
  [IconFontCppHeaders](https://github.com/juliettef/IconFontCppHeaders) (zlib). See [docs/UI_DESIGN.md](docs/UI_DESIGN.md).
- [LASRecomp](https://github.com/peiikai/LASRecomp), [SwitchRecomp](https://github.com/bgyss/SwitchRecomp) and
  [uDPR](https://github.com/shatter9652/uDPR), studied before starting.
- The authors of the Brazilian Portuguese fan translation, which this project can load but does not distribute.

## License

Project Horizons is released under the [MIT License](LICENSE). Code inherited from SuperMarioWonderRecomp keeps its
original copyright notice. Third-party code and data keep their own licenses: Capstone (`third_party/capstone/`,
BSD-3-Clause and LLVM's), Ryubing's DLLs (`third_party/ryubing/`, MIT: `third_party/licenses/LICENSE-Ryubing.txt`,
`LICENSE-Spv.Generator.txt`), tmouh's SpeedFix (`prepare/recomp/acnh/speedfix-3.0.3.pchtxt`, CC BY-NC 4.0:
`prepare/recomp/acnh/SPEEDFIX.md`), and the menus' fonts in `assets/fonts/` (SIL OFL 1.1, ISC; `IconsLucide.h` zlib).

This license covers the project's own source code only. It grants no rights to *Animal Crossing: New Horizons*,
which is the property of Nintendo.
