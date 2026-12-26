# prepare/

The game folder's preparation, inside Project Horizons: from the player's extracted ExeFS and RomFS, Project Horizons recompiles
the modules, converts the shaders, compiles the game's library with a bundled zig and writes the game folder, with no
ACNHRecomp-Importer. NSP and XCI files are read only when picked, with the player's prod.keys (and title.keys
for a file with no ticket; `io/package.cpp`); a package lying beside the extracted files is said and left alone.

```
acnh_prepare --exefs DIR --romfs DIR [--dlc DIR[:index]]... --out DIR [--platforms this|all|linux-x64,windows-x64,macos-arm64,android-arm64]
             [--in-place] [--zig PATH] [--zig-lib DIR] [--shader-tool PATH] [--cache DIR] [--jobs N]
             [--x86-level v2|v3]
acnh_prepare GAME --out DIR ...      GAME: one folder holding exefs/ and romfs/ (or an emulator's dump folder)
acnh_prepare FILE.nup|FILE.nx --out DIR ...   one NX or NUP file (io/archive.h), unpacked into DIR/extract/
acnh_prepare FILE.nsp|FILE.xci... [--dlc FILE.nsp]... --prod-keys FILE [--title-keys FILE] --out DIR ...
                                     the base game, update 3.0.3 and add-ons, decrypted and unpacked the same way
```

The launcher runs the same stages (its Prepare page, `launcher/prepare_job.cpp`): the picks probed and their findings
shown translated (the `prepare.*` keys in `runtime/src/ui/i18n_launcher.inc`), the free space against
`prep::space_needed()`, then `prep::start()` and `prep::status()` on its Preparing page; the folder then becomes the
game folder. `acnh_prepare` prints each stage and its progress; the exit code is 0 when the folder is ready, 2 when it is refused (the files,
the folder, the space, the tools), 1 when a stage failed, 4 when cancelled (Ctrl+C), 64 for a wrong command line. Run
again on the same folder, what is already right is kept: a library built from this main for this runtime, romfs.pak,
the add-ons, the shaders (another platform builds that platform only).

## The stages (`prepare.h`, `nx_prepare`)

`prep::start(Options)` runs them on a worker thread: Check and ExeFS, then two lanes side by side, Recompile and Compile
(the code) beside Shaders and Packs (which need none of it), then Finish. The first lane that fails stops the
other and gives the error; with little memory (`kBesideMb`) the stages run one after another. The stage shown is the
first not done, and the log keeps the stages' order: a later one's lines wait for its turn. `prep::status()` gives the
stage, its fraction and the whole's, the current item, the platform k of N, the log lines (each with its stage; an
empty one marks where a stage began) and, at the end, the exit code and the error; `prep::cancel()` stops it (a child
process too, with every process it started: its process group, a Job Object on Windows). Taken from
ACNHRecomp-Importer v1.0.7 (`src/nxcore_api.cpp`): its stages after the extraction.

| Stage | |
|---|---|
| Check | `io/` `probe()` of the picks (3.0.3 needed), the game folder (empty or prepared before; never inside the RomFS), the free space, zig against its `sizes.txt`, the shader tool |
| ExeFS | `exefs/main, sdk, subsdk0, main.npdm` copied; `analysis/<module>.bin`, the flat image ending where the data segment ends (the loader's size rule), and `analysis/main.npdm` |
| Recompile | `gen/<module>/` (`recomp/`), main with its hooks and frame-rate rules (`acnh/hooks.txt`) |
| Shaders | the shader tool: `spirv_harness --prepare <romfs> analysis/main.bin --out .import/shaders_extracted --spirv spirv --jobs N --no-val` (the code blocks it extracts stay in its memory); kept only when converted for this main and holding `spirv/programs.tsv` and `compute.tsv` (`.import/shaders.build_id`; a folder from before it: `game.ini`'s build id, when it was complete), else `spirv/` and `spirv.pak` are made again |
| Packs | `romfs.pak` from the player's RomFS (packages left out; not with `--in-place`; kept when packed for this main, `.import/romfs.pak.build_id`, from a RomFS of the same files), `aoc/<index>/` copies of the add-ons, `spirv.pak` (the packed `.spv` then go; `spirv/summary.txt` and `results.tsv` stay). The folder's own `romfs.pak` as the RomFS is refused when packed for another main (a change of version cut short) |
| Compile | `game/<platform>/` for each platform chosen (`gamelib/`); a library of a platform not chosen, built from another main, is removed; then `gen/` goes |
| Finish | `game.ini` (first line names Project Horizons; `title`, `version`, `build_id`), `.import/index.tsv` (the loose files: the RomFS in place, the add-ons) and `.import/complete` (a stage that replaces what a finished folder holds, an add-on, `romfs.pak`, the shaders, takes it away first) |

`--in-place` (taken on its own when the RomFS already is the game folder's `romfs/`): the RomFS stays loose where it
is, as the game folder's `romfs/` or `extract/romfs/`; `--out` defaults to the folder holding it. An add-on whose
index its folder's name does not give (`01006F8002327xxx`, `aoc/<n>`) is add-on 1000, Happy Home Paradise, with a note
(add-on 1 is read as 1000: 0.11 and 0.12.0 wrote it there, and `aoc/1` is renamed; a folder in `aoc/` that a new copy
replaces is kept as `aoc/<n>.old`);
`--dlc DIR:index` chooses. `--out DIR` alone, on a folder prepared before, prepares it again from what it holds.
`--progress` writes `progress 0.42 <stage>` lines: that is how RecompLauncher runs it (`recomplauncher.json`). `NX_PREPARE_SKIP_RECOMP=1` (tests): no recompile; the compile builds `gen/` as it is when
there is one (`tools/make_fake_gen.py`'s stand-in).

The stages overwrite and delete `gen/` and `spirv/`, so a game folder (in place or not) whose `gen/` or `spirv/` the
preparation did not make is refused: they carry its mark (`.projecthorizons_prepare`), or `gen/recomp_source.txt`, or are in
a folder a preparation finished before (`game.ini` naming Project Horizons, `.import/`). `tools/setup_acnh.py`'s data folder
(`extract/romfs/` and a `gen/` that is `NX_GEN_DIR`) is such a folder.

The launcher's `prepared_folder()` takes the folder
(`launcher/files.cpp`), the player loads `game/<platform>/` (`runtime/src/game_folder.cpp`), `analysis/` (`loader.cpp`),
`romfs.pak` or `romfs/` and `aoc/<n>/` (`hle_fs.cpp`), `spirv.pak` (`nvn_shaders.cpp`).

## gamelib/

The compiled objects are kept in the game folder (`.import/objects/<platform>/`, `objcache.h`), so a library that has to
be built again compiles only what changed, and a preparation cut short goes on with what it had compiled. An object is
found by the SHA-256 of what it is compiled from: the compiler's own bytes, the flags, the headers as that compiler
preprocesses them, and the source without its comments. It is stored with its own SHA-256 (a damaged one is deleted and
compiled again), and a whole build deletes those it did not use. About 100 MB a platform, counted by `space_needed()`;
`--drop-objects` does not keep them. One preparation at a time works in a folder (`.import/lock`).

The game's library from `gen/`, compiled and linked by zig as child processes (`posix_spawn`, `CreateProcessW`), for
windows-x64 (`acnh_game.dll`), linux-x64 and android-arm64 (`libacnh_game.so`) and macos-arm64 (`libacnh_game.dylib`):
the biggest files first, as many jobs as the memory holds, funcs.h precompiled per module and level, each file by the compiler's
own command (`-cc1`, asked of zig with `-###` once for each; `zig c++` itself when it gives none or that fails), a
response file for the link, Android's `DT_NEEDED` stubs (`libacnh.so`, `libc++_shared.so`, ...), `cpu_model.c` on
x86-64. It is compiled
against this checkout's `runtime/include/nx/cpu.h`, `module.h` and `fps.h` and `runtime/src/game_abi.cpp` (built in) with the top
`CMakeLists.txt`'s `NX_GAME_ABI` (`NX_GAME_ABI_IOS` for ios-arm64, which also counts the headers' `ios-only` lines): a
hash of these files and `acnh/hooks*.txt` without their comments. So a
library and the player of the same checkout always agree; `abi.txt`, `build.txt` and `rev.txt` beside it say what it
was built from, and one of another runtime is built again. The x86-64
ones are built for the CPU they are prepared on: x86-64-v3, or x86-64-v2 where it lacks AVX2, FMA, ... (`--x86-level`
gives another): v2 only when `cpu.txt` (`x86-64-v2`) and `rev.txt` (`<revision> x86-64-v2`) both say it
(`runtime/src/library_level.h`). A v2 library runs on both; the launcher and the player refuse one above the CPU's
level. At v2, the guest's fused multiply-adds are `soft_fma.c`'s (`soft_fma.h` sends `std::fma` there): the results of
the FMA instructions, unlike the software ones of zig's compiler-rt and glibc, except that a NaN's sign and payload can
differ from v3's when the guest negates a NaN operand, adds a NaN to infinity times zero, or has several NaN operands
(`soft_fma.c` says how). With a hot list
(`gamelib/hot/<build id>.txt`: lines of `<module> <offset>`, made by `tools/hot_functions.py` from profiles) the
recompiler puts those functions, the ones seen running, in `hot_NNN.cpp` files, which are built at -O2, and the rest is
built "cold" (`opt_flags()`), quicker to compile. A function the list misses only runs slower.
After its offset a line can carry how often each of the function's branches was taken, which clang lays the code out by
(`gamelib/branch_profile.h`): `tools/hot_profile.py` writes them from play with a library prepared with `NX_GL_COUNT=1`.
One count serves every platform; a function whose control flow a recompiler change altered is built as one without.
An indirect call that mostly goes to one function calls it by name when that is the target (`nx_likely`), and any other
through `nx::call` as before: `gamelib/calls/<build id>.txt` lists them, made by `tools/hot_calls.py` from play.
From the Importer's `src/gamelib/` (its runtime copies were identical to `runtime/`), without its package repair:
`check_toolchain()` compares the zig folder with the `sizes.txt` `tools/fetch_zig.py` writes.

## The tools it runs

- zig 0.17.0: `tools/fetch_zig.py <host> <dest>` (x86_64-linux, aarch64-linux, x86_64-windows, aarch64-macos), checked
  against ziglang.org's SHA-256 and trimmed to the four targets (about 335 MB, 12,000 files). On Windows it also builds
  the C and C++ runtime of a Windows library into `runtime/windows-x64/` (11 MB), which zig would else build from its
  sources at each preparation; the other platforms' (seconds, or none for Android) zig builds beside the game's code.
  The release carries it
  as `tools/zig/` beside the launcher and `acnh_prepare` (in ProjectHorizons.app: `Contents/Resources/tools/zig/`; Android:
  `libzig.so` in the APK's native libraries, `--android` trimming its lib folder to the phone's own platform, about
  75 MB, unpacked from the APK's `assets/zig-lib.zip` with its `sizes.txt`: `--zig-lib`).
- The shader tool: `tools/build_shader_tool.py <rid> <dest>` builds `tools/shader_tool` NativeAOT (one
  executable of about 5 MB, no .NET needed where it runs; .NET 10 SDK to build it), carried as `tools/shaders/`
  (in ProjectHorizons.app: `Contents/Resources/tools/shaders/`; Android: `linux-bionic-arm64`, `libspirv_harness.so` in the
  APK). `tools/package_release_*.sh` put both there.

## On Android (`prepare_jni.cpp`)

The app prepares the game folder on the phone itself: `libacnh_prepare.so` (`nx_prepare_jni`, apart from the
player's `libacnh.so`) gives `android/java/io/github/projecthorizons/PrepareNative.java` the probe, `prep::start`,
`status` (with the log lines numbered, so the screen and the notification both read them) and `cancel`, as UTF-8
requests and JSON answers. `Prepare.java` is the screen (the check translated, the game folder, the add-on, the
stages), `PrepareService.java` the foreground service that runs it (wake lock, notification, the tools made ready);
`tools/android/build_android.sh` builds the library and carries the tools. The log goes to `.import/prepare.log` in the game
folder once it ends.

## recomp/

The AArch64 -> C++ recompiler: ACNHRecomp-Importer's Python recompiler (`src/recomp/`, MIT, same author) ported to
C++, taken from its v1.0.7.

- `nx_recomp`: static library, C++20 with no desktop-only code (it builds for Android too). `rc::recompile()`
  (`recomp.h`); `rc::acnh_data()` (`acnh_data.h`): `acnh/versions.txt` and `acnh/hooks*.txt`, embedded at
  build time.
- `acnh_recomp`: the command line, which `tools/setup_acnh.py` runs:
  `acnh_recomp <module.nso> <out dir> --name main --base 0x4000000000 [--jobs N] [--hooks f] [--comments]`.
  `--comments` writes each instruction's assembly beside its statement, for reading; the compiler gets through the text
  faster without.
- Capstone 5.0.7, AArch64 only (`third_party/capstone/`, BSD-3-Clause). The generated code is built from Capstone's
  text, so another Capstone version can change it.

`recomp/recomp.cmake` and `prepare.cmake` build them; the top `CMakeLists.txt` includes them on desktop, except in a
build of the generated code (`NX_GEN_PROBE`), and always on Android (`libacnh_prepare.so`). `io/`, `gamelib/` and `prepare.cpp` are plain C++20 too.

## The recompiler's version

`recomp/SOURCE` names the recompiler's version: the preparation writes it as `gen/recomp_source.txt`, and code made
by another version (an ACNHRecomp-Importer folder, an earlier preparation) is only reused when it matches. Change it
whenever a change here, or a new list (`gamelib/hot/`, `gamelib/calls/`), changes the generated files.

## Tests

`-DNX_TESTS=ON`, `ctest -R "prepare|recomp"`, synthetic inputs only (no game data):

- `recomp_test`: the analysis and the frame-rate rules on made-up modules (`tests/jump_tables.txt`,
  `tests/fps_rules.txt`).
- `prepare_io_test`: the probe, the NSOs, the packs (byte for byte with `tools/pack_*.py`).
- `prepare_e2e`: the stages and `acnh_prepare` end to end on a synthetic ExeFS (`io/test_inputs.h`), RomFS, add-on
  and a package beside them, the recompile skipped and `fake_shader_tool` for the shaders; the folder checked as the
  player reads it, kept again on a second run, a cancel during the shader tool, the refusals, `--in-place`.
- `prepare_objects`: what makes the key of a kept object and what does not, entries damaged, cut short or written twice.
- `prepare_e2e_zig`: the Compile stage with a real zig (`NX_PREPARE_ZIG_DIR`, default `<build>/zig`, fetched by
  `tools/fetch_zig.py` when missing; skipped when it cannot be downloaded) on `tools/make_fake_gen.py`'s stand-in; the
  library loaded and its `nx_game_abi()` compared with the player's; a cancel while compiling (no compiler left
  running, on Linux) and the same folder then prepared to its end; a recompile of the synthetic modules failing.
- `prepare_launcher`: those folders through `launcher/files.cpp` (`check_file`, `build_contents`, and `find_build`
  with the player beside it in the build folder); a folder from another tool refused and told as one
  to prepare; the synthetic extraction checked and found as what to prepare from (`Kind::Extract`).
- The launcher's pages, by hand: `NX_LAUNCHER_PAGE=prepare|preparing|choose` with `NX_LAUNCHER_PREPARE_IN`, `_DLC`,
  `_OUT`, `NX_LAUNCHER_PICK`, `NX_LAUNCHER_SHADER_TOOL=<build>/fake_shader_tool`, `NX_PREPARE_SKIP_RECOMP=1` (a
  `tools/make_fake_gen.py` stand-in in the folder for a library), and `NX_LAUNCHER_SHOT` for a picture
  (`SDL_VIDEODRIVER=offscreen` without a display): `launcher/main.cpp`.
