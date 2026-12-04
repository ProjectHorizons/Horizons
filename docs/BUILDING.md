# Building from source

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

## Repository layout

| Path | Contents |
|---|---|
| `prepare/` | The game folder's preparation: the recompiler (`prepare/recomp/`, C++), the game's library built with zig ([prepare/README.md](../prepare/README.md)) |
| `runtime/` | The shared runtime: Horizon kernel, services, `nn::*` HLE, NVN to Vulkan, settings UI, platform layers |
| `games/acnh/` | ACNH-specific code: engine hooks for 3.0.3 (`hooks.txt`), `versions.txt` |
| `launcher/` | The launcher: preparation, file checks, setup pipeline, home page |
| `android/` | The Android app (Java) |
| `modkit/` | The Luau modding kit ([modkit/README.md](../modkit/README.md)) |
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

More: [docs/ACNH.md](ACNH.md) (the game's modules, RomFS and shaders).
