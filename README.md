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

<p align="center">
  <a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>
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
- [Quick start](#quick-start)
- [Documentation](#documentation)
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
- **Online:** Nextendo Online for Dodo Codes ([docs/NEXTENDO.md](docs/NEXTENDO.md)), the self-hostable Rustendo
  server ([docs/RUSTENDO.md](docs/RUSTENDO.md)) and local play with PCs or a Switch running ldn_mitm
  ([docs/LOCAL_PLAY.md](docs/LOCAL_PLAY.md)).
- **amiibo** through a virtual reader, **DLC** from the game folder's `aoc/`, the island clock from the computer's.

**Online services compared:**

| Service | Rustendo | Nextendo Online |
| --- | :---: | :---: |
| Account sign-in | ✅ | ✅ |
| Dodo & Friend visits | ✅ | ✅ |
| Design uploads & browsing | ✅ User uploads plus 18,000+ imported designs¹ | ✅ User uploads only |
| Dream visits & uploading | ✅ | ✅ |
| Slumber islands | ✅ | ❌ Not offered by Nextendo² |
| Cloud saving | ✅ | ❌ Not offered by Nextendo² |
| Friend postcards | ✅ | ✅ |
| Happy Home Network sharing and visiting | ✅ | ✅ |

¹ Imported from the ACNH Pattern Dump Index and, in collaboration with ACPatterns, from ACPatterns.

² The Nextendo Online servers do not provide these services; Project Horizons supports them and they work with
Rustendo.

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

## Quick start

1. Extract the ExeFS and RomFS of your own copy with update 3.0.3 using your emulator
   ([how](docs/INSTALL.md#your-game-files)).
2. Download the package for your system from the
   [releases](https://github.com/ProjectHorizons/Horizons/releases) and unpack it
   ([details](docs/INSTALL.md#release-packages)).
3. Start the launcher and choose **Prepare the game from your extracted files**. The game starts when it is done.

Press **F1** (controller: **Minus + Plus**) in game for the settings screen.

## Documentation

**Players**

| Guide | What it covers |
|---|---|
| [Installing](docs/INSTALL.md) | Requirements, your game files, release packages, setup from the repository |
| [Playing and settings](docs/PLAYING.md) | Launch presets, the settings screen, `config.ini`, the default keyboard |
| [Saves](docs/SAVES.md) | Importing, exporting, save profiles and backups |
| [Languages and mods](docs/MODS.md) | Game languages, the pt-BR fan translation, RomFS, NookKit and Luau mods |
| [Nextendo Online](docs/NEXTENDO.md) | Dodo Codes and Search for a friend |
| [Rustendo](docs/RUSTENDO.md) | A self-hostable online server, as an alternative to Nextendo |
| [Local play](docs/LOCAL_PLAY.md) | Visits over the local network with PCs or a Switch running ldn_mitm |
| [Android](docs/ANDROID.md) | The Android app |
| [Troubleshooting](docs/TROUBLESHOOTING.md) | Bug reports, Windows Defender, common errors, logs |

**Developers**

| Guide | What it covers |
|---|---|
| [Building from source](docs/BUILDING.md) | Build notes, the shader translator, repository layout, how it works |
| [The game](docs/ACNH.md) | The game's modules, RomFS and shaders |
| [Native 60 Hz](docs/NATIVE60.md) | The game's logic at 60 per second |
| [Native Metal](docs/NATIVE_METAL.md) | Metal on Apple, Vulkan elsewhere |
| [Parallel replay](docs/PARALLEL_REPLAY.md) | `NX_PARALLEL_REPLAY` |
| [UI design](docs/UI_DESIGN.md) | The design every menu follows |
| [Credits](docs/CREDITS.md) | Contributors and projects used or learned from |

## License

Project Horizons is released under the [MIT License](LICENSE). Code inherited from SuperMarioWonderRecomp keeps its
original copyright notice. Third-party code and data keep their own licenses: Capstone (`third_party/capstone/`,
BSD-3-Clause and LLVM's), Ryubing's DLLs (`third_party/ryubing/`, MIT: `third_party/licenses/LICENSE-Ryubing.txt`,
`LICENSE-Spv.Generator.txt`), tmouh's SpeedFix (`prepare/recomp/acnh/speedfix-3.0.3.pchtxt`, CC BY-NC 4.0:
`prepare/recomp/acnh/SPEEDFIX.md`), and the menus' fonts in `assets/fonts/` (SIL OFL 1.1, ISC; `IconsLucide.h` zlib).

This license covers the project's own source code only. It grants no rights to *Animal Crossing: New Horizons*,
which is the property of Nintendo.
