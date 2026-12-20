# Installing Project Horizons

## Requirements

### Your game files

The **ExeFS and RomFS of your own copy with update 3.0.3**, extracted with your emulator: in Ryujinx, right-click the
game > *Extract Data* > *ExeFS*, and again > *RomFS*; in yuzu or Eden, right-click > *Dump RomFS* (Full), with *Dump
ExeFS* on in the debugging settings. Any other version is refused.

An **NX** ([nxformat](https://github.com/fab918/nxformat)) or **NUP** ([nup](https://github.com/a55uka/nup)) file
works too: both hold an already decrypted dump as plain files, and one file can hold the base game, its updates and
its add-ons. The newest update in it is applied and its add-ons are taken; it is unpacked into the game folder's
`extract/`, where its RomFS stays (no `romfs.pak` beside it). An NX that holds the NCA packages themselves is refused.

Your **NSP or XCI files** work too, with the keys dumped from your own console (Lockpick_RCM): first your `prod.keys`
and, unless each NSP carries its ticket, your `title.keys`; then the base game, update 3.0.3 and, if you have them, the
add-ons (Happy Home Paradise). They are decrypted in Project Horizons and unpacked into the game folder's `extract/`
like an NX file; the keys are only read, never copied.

The launcher's **Prepare the game from your extracted files** turns them into a game folder: it recompiles the game's
code, converts the shaders and compiles the game for this computer (and, if you tick them, for other platforms,
Android included). `acnh_prepare`, beside the launcher, does the same from the command line
([prepare/README.md](../prepare/README.md)).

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
| Android 10 or newer | Snapdragon with an Adreno 6xx or newer ([docs/ANDROID.md](ANDROID.md)) |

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
shader translator is not downloaded: its three DLLs are in `third_party/ryubing/` ([below](BUILDING.md#the-shader-translator)).

## Installation

### Release packages

The [releases](https://github.com/ProjectHorizons/Horizons/releases) hold no part of the game and need no compiler.

| File | System |
|---|---|
| `ProjectHorizons-<version>-windows-x64.zip` | Windows 10/11 x64 |
| `ProjectHorizons-<version>-macOS-arm64.zip` | macOS 15+, Apple Silicon |
| `ProjectHorizons-<version>-linux-x64.tar.gz` | Linux x86-64, glibc 2.35+ |
| `ProjectHorizons-<version>-android.apk` | Android 10+, Snapdragon ([docs/ANDROID.md](ANDROID.md)) |

1. Unpack the package into a folder of your own.
2. Start the launcher: `Project Horizons Launcher.exe` on Windows (SmartScreen: *More info* > *Run anyway*);
   `Start Project Horizons.command` the first time on macOS (the app is not signed by Apple); `./Start Project Horizons.sh` on
   Linux.
3. Choose **Prepare the game from your extracted files** (or a game folder prepared before). The game starts.
4. The home page's **Add to desktop** (Windows, Linux) or **Install in Applications** (macOS) makes a shortcut.

The first start copies the bundled pt-BR fan translation and the SpeedFix's parameter files into the game folder
(`game.mod_fetch = off` in `config.ini` turns this off). The launcher checks GitHub for a newer release when it opens
(off in its settings). To update, replace the package folder; the game folder, saves and settings are elsewhere.

The desktop packages also work with [RecompLauncher](https://recomplauncher.com) (`recomplauncher.json`). It prepares
a game folder of its own, so export your island from the old one first. Its Play opens this launcher on that folder,
for rebuilds and mods. With **Quick play** on (on by default under RecompLauncher, off otherwise; in this launcher's settings, the game's (F1) or RecompLauncher's, all
kept in the game folder's `config.ini`), Play starts the game at once, unless the game needs preparing again or a new launcher version is out.

### From the repository

```sh
git clone <this repository> Horizons && cd Horizons
tools/launcher.sh                                   # builds and opens the launcher, which runs the setup for you
python3 tools/setup_acnh.py --game ~/ACNH-game      # or the setup alone (Windows: py tools\setup_acnh.py ...)
```

`tools/setup_acnh.py` runs in stages and skips each stage whose output exists, so it can be run again after a failure.
`--out <folder>` puts everything in that folder instead of `private/acnh`.

| Stage | Output |
|---|---|
| Tools | `private/venv`, `private/third_party/*`, the shader tool |
| Game | `private/acnh/{exefs,extract/romfs,aoc}` linked to your folder, `analysis/*.bin` |
| Version | Checks that main is 3.0.3's (`tools/acnh_version.py`, `acnh/versions.txt`) |
| Recompile | `private/acnh/gen/{main,sdk,subsdk0}` (1.6 GB of C++) |
| Shaders | `private/acnh/spirv` |
| Fonts | `private/acnh/fonts` (button icons from the game's own font) |
| Build | `private/acnh/build/acnh` (1 to 2 hours the first time) |

`JOBS=<n>` sets the compile jobs, `FORCE=<stage>` redoes one stage (`game`, `recomp`, `shaders`, `harness`,
`glyphs`), `SPIRV_VAL=1` checks every converted shader with `spirv-val` (slow). For native 60 FPS, run `tools/setup_60fps.sh` once: it downloads tmouh's SpeedFix and recompiles `main`
with it.
