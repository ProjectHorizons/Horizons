# Native 60 Hz (the game's logic 60 times a second)

## Current path: the SpeedFix

tmouh's **ACNH 60 FPS + SpeedFix** (https://github.com/tmouh/acnh-60fps, CC BY-NC 4.0) v1.4.6 rescales every
per-update amount for 45, 60 or 120 updates a second: 8,038, 6,826 and 7,084 code and data words of `main` 3.0.3,
about 1,440 values in `romfs/Pack/StaticParam.pack` and three villager tables, each measured against the game at 30
FPS. Its patches of main and its changes to the parameter files are in `prepare/recomp/acnh/` (`SPEEDFIX.md`): the
preparation builds the three patches in when *Native frame rates* is on and writes the parameter files from the
game's own RomFS into `mods/speedfix<rate>/`; from a source build, `tools/setup_60fps.sh` does the same.

The recompiler builds each patch as a body of its own of every function it changes (`recomp --variant`, once per
patch): a function any patch changes gets the game's body, one for each patch that changes it and a dispatcher on
`nx_variant` (the patch's number, set from `NX_SPEEDFIX`). The routines the patches put in free space become
functions of their own; where two patches put different routines at one address, that function gets a body of each
and a dispatcher too. The loader writes the chosen patch's data words into the module image. One build plays at 30,
45, 60 or 120 (`video.frame_rate`; without the SpeedFix of a rate, that rate stays at 30). The hooks below are not
used in this mode.

Pacing: at 60 every frame is presented on its own 60 Hz vsync (`NX_PRESENT_INTERVAL=1`, which stands in for the
SpeedFix's SDK patch). At 45 the patch's own routine in main sets each frame's present interval to 1, 1, 2 vsyncs (3
frames per 4 refreshes of a 60 Hz screen). At 120 its routine sets 1 per frame, counted in 120 Hz ticks
(`presents_per_tick`, runtime/src/hle_vi.cpp: an emulator shows it at a 200 % refresh rate); with VSync on, a 60 Hz
screen holds it at 60 and the game at half its speed.

Measured on an M1 from a day-2 save: walking left for 3 s (90 frames at 30, 180 at 60) ends at the same spot in both
modes. The game's speed follows the frame rate, so where the computer cannot hold 60 the game slows down with it.

Integration notes: the `.pchtxt` offsets are already module offsets (`offset_shift` is what IPS adds); the patch's
routines chain into each other (one analysis pass per link: 51 passes), hence the limit of 400.

## Earlier path: instruction hooks (`NX_NATIVE60`)

**Experimental and incomplete**: `video.frame_rate = 60native` (sets `NX_NATIVE60=1` and present interval 1) halves
the step of each system whose step lives in one place, through instruction hooks (`games/acnh/native60.cpp`). The
hooks do nothing without `NX_NATIVE60=1`. `NX_NATIVE60_TRACE=1` logs what each hook sees.

The recompiler's `--hooks <file>` makes the generated code call `nx_hook(c, pc)` before each listed instruction, with
the registers up to date in the context; a handler registered with `NX_HOOK(offset, fn)` (`runtime.h`) can read and
change any of them. The list is `games/acnh/hooks.txt`. **Recompiling main without `--hooks` drops every hook**
silently.

| Hook (main 3.0.3) | What it is | Step at 30 FPS |
|---|---|---|
| `+3a1d624` | Layout animation update: step = `this->vtable[0x128]()`, then `UpdateFrame(step)` of each animator | 1 |
| `+38b2b44` | gsys model animation group: each slot's frame control advances by speed × the scene's step | 1 |
| `+3a09414` | `nn::vfx::System::Calculate` per group (64), with the group's rate | 1 |
| `+3e01f18` | Havok world step, in seconds | 1/30 |
| `+3dc32a8` | Character animation graph: each root node evaluated with the step | 1 |

| System | State |
|---|---|
| UI layout animations, effects, Havok physics, model and character animations | Half a step per frame |
| Dialogue typing, player movement, camera, frame counters, data parameters | Still per frame: they run twice as fast |

So the hooks path is not playable; the SpeedFix is the way to 60 FPS.

### How the game steps a frame

ACNH is built on sead + agl + gsys with `sead::GameFrameworkNx`: the main thread loops `procFrame_`, which runs
`procDraw_` and then `procCalc_`, and `procCalc_` calls the whole method tree once (`sead::MethodTreeNode::call`):
**all of the logic is one call per frame**. There is no central delta: each system keeps its own step, usually the
constant 1 (frames) or 1/30 (seconds).

### Leads for what is missing

The addresses here were measured on 3.0.2's main. Parts of 3.0.3's code sit 0x10 further, so check each one in
3.0.3 before using it.

- **Text typing:** about 1.4 characters per frame at both rates. It is not the `LetterAnimControl`
  (`main+3a102c0`) and does not go through the layout animators; the rate suggests speed × 1/30.
- **Constants:** 1/30 that are "seconds per frame" (an integration step) are right as 1/60 at 60 Hz; those that
  convert data times (made at 30) are not. There are 21 places with 1/30 (`movk 0x3d088889`), 7 with 1/60 and 202
  with `fmov #30.0`; each must be classified before changing it.
- **Player and NPC movement:** per-frame parameters (`mWalkSpeedMax`, `mRunSpeedMax`, `mWalkRunSpeedChaseStep`, ...):
  speeds need half, accelerations a quarter, counters double.
- **Frame counters in the data:** `ActionFrame`, `DelayMaxFrame`, `WaitFrame`, ...
- **Camera:** per-frame smoothing, not measured on its own.

### Measuring

Use the same input with the frame numbers doubled at 60 (`NX_INPUT`), and dump a dense run of frames (`dump_frames`:
`"150 2"` at 30, `"150 4"` at 60native). The period of a crop of the picture gives each motion's period in frames:
what is right doubles at 60native. Measure in frames, not wall-clock time.
