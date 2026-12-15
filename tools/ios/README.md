# iPhone and iPad

Project Horizons' player on iOS: no Mac needed, a free Apple ID is enough. The app holds nothing of the game. It is
built here (the `iOS arm64` job of `.github/workflows/build.yml`: `ProjectHorizons-<version>-iOS.ipa`); the game's code
comes from your own copy, prepared on your computer like the desktop game folder.

**Status:** played on an iPhone 16 Pro (iOS 26) with the Metal backend: 60 FPS mode at 540 rows runs 57-60 fps,
saves load, Luau mods run (their screens and phone apps included). `nx.log` in the app's folder (Files app) says what
happened.

Needs: an iPhone or iPad with 8 GB of memory (iPhone 15 Pro or newer; A17 Pro / M1 or newer) on iOS 26+ and a
computer with the prepared game folder. The touch controls are drawn over the picture (`touch_layout.cpp`, as on
Android); a paired controller works too.

## 1. The game library (on the computer)

With the Windows package of the same version (the player and the library must come from the same build), prepare the
game folder for iPhone too. In the folder the launcher prepared (mods in it, e.g. `mods/gyroid`, are compiled in as
on the PC):

```
acnh_prepare.exe <game folder> --out <game folder> --platforms ios-arm64
```

or tick `ios-arm64` in the launcher's platforms. It makes `game/ios-arm64/libacnh_game.dylib` (built for macOS by
zig and marked iOS, `prepare/gamelib/gamelib.cpp` `mark_ios`).

## 2. Into the app

```
python tools\ios\add_game.py ProjectHorizons-<version>-iOS.ipa <game folder>
```

makes `ProjectHorizons-<version>-iOS-game.ipa`: the player with your library in its `Frameworks` (as `acnh_game.framework`, unsigned: the sideloading tool signs it with the app). It holds your recompiled
game: keep it to yourself.

## 3. Install

Sideload the `-game.ipa` with Sideloadly, AltStore or SideStore. The app asks for more memory than iOS gives by default
(`com.apple.developer.kernel.increased-memory-limit`, `acnh.entitlements`): AltStore, Sideloadly and Xcode keep it with
a free Apple ID; SideStore only after GetMoreRam's *Add Increased Memory Limit* for that App ID. Without it the game
stops for lack of memory.

## 4. The game folder (on the phone)

Copy into the app's folder (Files app > On My iPhone > Horizons, or the Apple Devices app on Windows: the device >
Files > Horizons) what the player reads from the game folder: `romfs` or `romfs.pak`, `spirv.pak`, `analysis`,
`config.ini`, `mods`, and `user` for your saves. Not `game/` (the library is in the app). Then open Horizons.

The Metal backend (`[video] backend = metal`, `runtime/src/mtl/nxn_bridge.cpp`) is nxnative's NVN -> Metal layer
(`third_party/nxnative`). It reads its shader library for your game from the app's `metal/` folder (`b-<chain>.img`
and the tables in `metal/dm/`, made from your own copy like the rest: keep them to yourself); its own settings go in
`metal/dm/env.txt`, one `KEY=VALUE` a line.

Making `metal/` needs a Mac with Xcode (nxnative's shader translation runs Apple's Metal compiler), so it can't be made
on Windows or Linux. Without it, leave `[video] backend` unset: the player then draws through Vulkan on MoltenVK, which
works but is slower than the Metal backend.

## How it differs from the desktop player

- Memory (`runtime/src/memory.cpp`, `nx/cpu.h`, `nx/runtime.h`): an app signed with a free Apple ID has only a
  few GB of address space, so the guest is one block the system places at startup (5.5 GB, else 5.0 or 4.6), instead
  of fixed ranges; the modules' address (`NX_BASE`) is read at run time by the game library. The recompiler switches
  on offsets from the module (`emit.cpp` `i_br`) so its jump tables stay constants.
- Platform (`runtime/src/platform_mac.cpp`, `NX_IOS`): SDL3 on UIKit, full screen in landscape, MoltenVK from the
  app's `Frameworks` (no Vulkan loader), the data folder is the app's `Documents`, the background counts as minimized.
- No movies' pictures yet (libvpx is not built for iOS): the movies play with black frames.

## Linking with LLVM's linker instead of zig's

If iOS refuses the game library ("code signature invalid" in `nx.log`) even after `add_game.py`, the library can be
linked by LLVM's Mach-O linker instead: get an `ld.lld.exe` (for example from llvm-mingw's `bin` folder, with the
DLLs beside it), copy it as `ld64.lld.exe`, and prepare with its path in `NX_IOS_LD64`:

    set NX_IOS_LD64=C:\tools\ld64\ld64.lld.exe
    acnh_prepare --exefs ... --romfs ... --out ... --platforms ios-arm64

The log then says "linking with ... (NX_IOS_LD64)". Everything else (add_game.py, sideloading) is the same.
