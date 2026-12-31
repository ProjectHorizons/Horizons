# AGENTS.md

Project Horizons runs Animal Crossing: New Horizons natively: `prepare/recomp` recompiles the game's AArch64 code to C++, `runtime/` provides the Switch services and the NVN-to-Vulkan/Metal renderer, `acnh/` holds the game-specific hooks. Read `README.md` and `docs/ACNH.md` before larger changes.

## Evidence over guesswork

- Every offset, struct layout, constant and call order comes from a confirmed source: the game binary, the game's files, or a runtime dump. Never tune a value until the output looks right.
- If the evidence does not explain a mismatch, keep investigating, or stop and report what is unexplained. Do not ship a workaround that hides it.

## Generated code is a contract

- Never edit generated output (`gen/`); change the recompiler in `prepare/recomp` instead.
- Any change to what the recompiler writes needs a new ID in `prepare/recomp/SOURCE`, or prepared folders keep stale code.
- Generated function names (`main_<offset>`) and guest addresses are what hooks and mods bind to: keep them stable.
- `runtime/include/nx/cpu.h`, `module.h` and `fps.h`, `runtime/src/core/game_abi.cpp`, and `acnh/hooks*.txt`, define the game library ABI (`NX_GAME_ABI`). Any edit except to comments forces every player to rebuild the game, so touch them only when the change needs it. Code under `NX_IOS` alone goes between `// ios-only {` and `// ios-only }` lines: only iOS's ABI counts those.
- Generated code relies on C++ exceptions (guest `longjmp`) and exact floating point (`-ffp-contract=off`, no fast-math). Do not change those flags.

## Code

- Write comments for what the code cannot say: why, a source (`main+0x1b77544`), a non-obvious constraint. Do not restate the code; a clear function needs no comment.
- Model game memory with structs mirroring the game's layout, checked with `static_assert` on `offsetof`/`sizeof`, instead of raw `base + 0x418` arithmetic.
- Match the surrounding code's style and layout (120 columns). Keep a change to the files its task needs; no drive-by refactors.
- No new dependencies without discussion. `third_party/` is vendored as is; the Ryubing DLLs are prebuilt.
- Never commit game data, keys, dumps or anything under `private/`.

## Verify

- Build and run through `tools/setup_acnh.py`; run the tests with `ctest -j` in the build directory (in parallel: ~20 s instead of ~100 s) and report which tests ran and which need a game dump.
- For runtime or rendering changes, check the affected scene in game and say how you checked it.

## Commits and pull requests

- Commit subjects and PR titles follow Conventional Commits
- One concern per PR. The description says what changed, why, and how it was verified; no file-by-file walkthroughs or boilerplate.
- No AI attribution in commits or PRs.
