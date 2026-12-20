# Animal Crossing: New Horizons: what we know about the game

Project Horizons targets update **3.0.3** (main build id `FF1D1C05670DB6021C85B624A710B963`). The sizes and counts
below were measured on the 3.0.2 dump (SDK 20.5.17), whose main 3.0.3 repeats with small shifts; the hook addresses
are 3.0.3's. Derived files stay in `private/acnh/` (gitignored).

## Title

| | |
|---|---|
| Program id | `01006F8002326000` (update `01006F8002326800`) |
| Version targeted | **3.0.3** (base + update). The update's ExeFS is complete; its RomFS is a BKTR patch over the base's |
| main.npdm | main thread priority 44, core 0, stack 1 MiB, **no system resource** (META +0x14 = 0) |
| Engine | Nintendo EPD's in-house engine, called **Park** in file names (`Park_UBER_All`, `Park_Idr`) |

## Modules

| Module | Size | Imports / exports | What | Base used |
|---|---|---|---|---|
| `main` | 0x4b57930 (75 MiB) | 1,015 / 52 | the game, Havok Animation + Cloth 2019.1, NEX 4.6.11, Pia 5.31.5, NintendoWare Atk/Font/G3d/Ui2d 9.3.1 and Vfx2 20.5.4, iWnn 1.9.0 (Omron's IME), libcurl, zlib | `0x40_0000_0000` |
| `sdk` | 0xb834e8 | 8 / 23,025 | nnSdk 20.5.4 with NVN 20.5.4 | `0x40_1000_0000` |
| `subsdk0` | 0x552b88 | 663 / 9,446 | `NintendoSDK_movie` 20.5.4 (`nn::movie`) | `0x40_1800_0000` |

`subsdk0`: main imports `nn::movie` from it, so it is recompiled as a third module
(`NX_HAS_SUBSDK0`, `runtime/src/main.cpp`). The three bases fit the runtime's 512 MiB module reservation.

Imports of main + subsdk0 per service: libc 389, c++ 375, nn::audio 186, nn::os 103, nn::hid 60, nn::socket 38,
nn::util 33, nn::fs 32, nn::time 25, nn::ldn 25, nn::fontll 24, nn::prepo 23, nn::account 23, nn::oe 22,
nn::crypto 22, nn::friends 16, nn::bcat 16, nn::sf 13, nn::image 12, nn::nfp 12 (amiibo), nn::nifm 11, ...

## Recompilation (`acnh_recomp`, prepare/recomp)

| Module | Functions | Jump tables | Instructions | Time | Generated |
|---|---|---|---|---|---|
| main | 178,127 | 4,190 | 16,445,201 | ~7 min, ~3 GB RAM | 1,321 files, 1.4 GB |
| sdk | 40,491 | 610 | 1,674,143 | 40 s | 138 files |
| subsdk0 | 13,954 | 334 | 900,179 | 20 s | 73 files |

All with **0 unhandled instructions**. Instructions added for SDK 20 / ACNH (`prepare/recomp/emit_sdk20.cpp`), each checked
against Unicorn when it was added:

- `sqshl` (vector immediate, scalar and vector register), `sqrshl`, `uqshl`, `sqabs`, `sqneg`, `saddlv`
- `sli`, `sri` (shift and insert), `pmull`/`pmull2` on bytes (8B to 8H), `tbx` (table lookup that keeps lanes)
- `bfc`, `umnegl`, `smnegl`
- `csdb` (speculation barrier) and MTE's `stg` as no-ops

Analysis fix found on ACNH (it applies to every game): functions that share a tail share its jump tables, and a
table can reach back before a later entry (`main` 0x3aeaf14 runs into `br` 0x3aeb000, whose case 0 is 0x3aeaf0c,
in the function before). Those targets are now promoted to entries and tail-called (`prepare/recomp/analysis.cpp`,
`prepare/recomp/emit.cpp` `i_br`). Without it the C++ did not compile (`goto` to a label of another function); the `sdk`
had 6 such targets too.

A jump table target the recompiler does not know ends the game with `call into the middle of a function`. That may be
what happens at main+62140c when K.K. plays ([#107](https://github.com/Nycolazs/ACNHRecomp/issues/107)), but it has not
been confirmed against the game's binary. `prepare/recomp/jumptables.cpp` follows
the table's address over the function's branches (through a loop's calls, past an epilogue in the middle of the
function) and takes every target it can have; what it cannot know is in the recompiler's output and in `report.txt`
("br with a jump table not fully known"), and so in a player's `prepare.log`. `recomp_test` checks it on made-up
modules.

## RomFS

103,400 files, 242 folders, 10.5 GB. Compression is **zstd** (`.zs`, 61k files) and **Yaz0** (`.szs`):
`tools/maxwell/yaz0.py` (with a small C decoder built on first use) handles Yaz0, including Yaz0 members nested in
SARC archives.

## Shaders (`tools/shader_tool`, `spirv_harness --prepare`)

| Where | Container chain | Notes |
|---|---|---|
| `Shader/Park_UBER_All.Nin_NX_NVN.szs` | Yaz0 → SARC → FSHA → BNSH | 6,520 programs, the main material shader |
| `Shader/Park_Proc.Nin_NX_NVN.release.szs` | Yaz0 → SARC → BAHS (agl) | |
| `Shader/apkg.Nin_NX_NVN.release.szs` | Yaz0 → SARC → BNSH | |
| `Effect/Park_{Idr,Static}.Nin_NX_NVN.szs` | Yaz0 → SARC → VFXB (`0x26`) → **GRSN / GRSC → FSHA** → BNSH | VFXB sections hold a shader *archive* here, not a bare BNSH |
| `System/GSys/gsys_resource.Nin_NX_NVN.release.szs` | Yaz0 → SARC → BAHS | |
| `Swkbd/shader/*_Nx.arc.szs` | Yaz0 → SARC → BNSH | the game's own software keyboard |
| `Layout/*.Nin_NX_NVN.zs` | zstd → SARC → BNSH (`bgsh`) | 934 of 960 layouts |
| `main` | raw blocks (`tools/shader_tool/extract/Extractor.cs`) | 35 |

**SDK 20 compute shaders have no NVN header**: the code block starts straight with Maxwell code (the control
section's program start, +0x708, is 0), where SDK 16 had the `0x12345679` header and a start of 0x100. The
container check and `spirv_harness` recognise both. A few **geometry** stages exist (16 stages, 4 blocks).

Result of `spirv_harness --batch`: **6,200 distinct blocks (23,455 stages), 6,172 ok, 28 ok-retry, 0 invalid,
0 exceptions**, validated with `spirv-val` (vulkan1.2), in about 70 s on 6 jobs.

## Game-specific notes

- **Keyboard:** ACNH ships its own software keyboard (`Swkbd/`: iWnn dictionaries `NJDC`/`NJAD`, layouts, shaders),
  so naming the island and the player does not go through the system's swkbd applet.
- **Clock:** the game's day and season come from `nn::time` (the user system clock). The runtime answers it from the
  host clock (`runtime/src/svc_time.cpp`), so the island follows the computer's date and time.
- **Loads:** much of a load is counted in frames, not in work, so while a scene loads behind the closed wipe the frames run
  without waiting for the next 1/30 s (`acnh/fast_load.cpp`; never in an online session; `NX_FAST_LOADS=0` turns it
  off). Frame numbers (`NX_INPUT` scripts, dumps) are therefore not a measure of time across a load.
  `NX_TRACE_LOAD=1` logs each stage, scene and wipe change with its time, frames and longest frame.
- **Online:** online mode can enable nifm/sockets/DNS redirects and account tokens for Dodo / Search
  ([docs/RUSTENDO.md](RUSTENDO.md)). Local mode keeps NEX/Pia/friends offline and uses LDN peer play
  ([docs/LOCAL_PLAY.md](LOCAL_PLAY.md)). Nintendo servers are never contacted.
- **Touch / mouse:** the left mouse button over the picture is the touch screen (`runtime/src/hle_hid.cpp`; at another
  aspect its 1280x720 are the 16:9 UI in the middle, and positions beside it go past them), and a click is answered by
  the game's two UI systems (`acnh/pointer.cpp`):
  - `guiTouchManager::update()` (main+31c3b60), the game's own touch support, reads `GetTouchScreenStates<16>`: a
    touch grabs the registered button under it (hit test over two layers, the second one for windows)
    and presses it when the touch ends with a sample carrying the End attribute (a touch that just disappears
    cancels). It moves every touch 15 up (fingertip), which `kTouchYBias` (`hle_hid.cpp`) undoes; the bulletin board's
    handwriting reads the same function and does not, so it gets touches as they are. The design editor's canvas
    shares that code but never gets its touch buffer: it has no touch of its own. Registered: the software keyboard
    and the buttons of windows such as "Are you OK with ...?", which the game leaves out of reach (their window's
    content node is disabled unless it scrolls); a hook before its hit tests (main+31c3fa8) enables them.
  - The layout framework's focus managers (main+3c48c70, one per page with a cursor: dialogue choices, the birthday
    and character screens, menus) know no touch. A hook on their input (main+3c48c70) hit-tests the click against
    their items' rectangles (target+0x14a0 centre, +0x14a8 size, layout units of 1920x1080 around the centre),
    cut to the ScissorPanes above their pane (the phone's other pages stay enabled, clipped out of sight), moves the
    cursor there as the game does (main+31017e0, main+3c48b78) and presses A for three frames. A page
    whose cursor is not shown yet (all items disabled, the intro's style choice) gets an A first to show it. Clicks
    the touch tree took are left alone. Moving the mouse (button up) over an item moves the cursor there without
    A; a mouse that does not move leaves the cursor to the pad.
  - The message window: its page turner (class main+0x49fc8f0) has button handlers (main+3c4b20c; A and B) that
    are on only while a page is fully shown and waits (the ▼). A click then, one no list item took, presses A
    (hook on main+3c4b20c). With no message waiting, a click in the world does nothing.
  - The design editor's canvas (MyDesignEditCanvasCtrl): the same hook, on the A handler of the
    editor's page, moves the pen to the mouse as the touch reader would and sets the flag holding A
    sets while a press that began on the canvas lasts, from its second frame on. The tool decides
    whether its pen moves (its vtable slot 12).
  - The lists that scroll (`game::UISys::ScrollBtnListCtrl`: recipes, shopping, storage, Critterpedia, ...): the wheel
    scrolls the one under the mouse, a row a notch. The same hook, on the list's up handler (on only while the page
    takes input), writes the request the list's own keys write (`acnh/wheel.h`) and its update (main+375fd8c) runs it,
    with the game's animation, scroll bar and sound; the cursor keeps its place on the screen. Other pages that turn
    (the phone's, the reactions) and the category tabs do not follow the wheel.
  - Decorating the house (`acnh/edit_mouse.cpp`), as the Switch 2 Edition does it with a Joy-Con 2 as a mouse: the
    floor, wall and ceiling cursor goes where the pointer is, and the left button is held as A (pick up, drag, put
    down). The Switch 2's cursor move casts a ray from the pointer through the main 3D layer's camera to the floor (y 0)
    or the ceiling (y 40), undoes the world's bend and moves the cursor there through the game's own clamp; a detour on
    3.0.3's clamp (main+13ce4e0, from the cursor move) does the same. The mouse takes over when it moves and the stick
    when it is pushed. A move of 10 units or more in a frame counts as the stick pushed (action 4, as the Switch 2's
    input fill sets it; a detour on 3.0.3's fill, main+13f6c90), so pressing and moving grabs an item at once instead of
    after the hold time. Detours, not instruction hooks: main needs no recompiling. NX_TRACE_EDIT=1 logs the editor's
    mode and state changes. On a wall the ray meets the plane of the wall the camera faces (through main+143ecc4's
    origin) and main+143e900 gives the hit in the wall's terms; pushing the mouse on past a wall's end for more than 10
    frames sets the stick's turn actions (0x10/0x11), as the Switch 2's edge push does. The point under the pointer is
    kept inside the bounds the cursor clamp allows (main+13ce4e0, which pushes a held item back for a point far past the
    room), as the Switch 2 keeps its pointer there; the pointer itself stays free. The right button is R (selecting
    several items), as the Switch 2's input fill makes it. Placing fences and laying ground, which step one cell at a
    time, follow the pointer along the axis the mouse moved more, as the Switch 2's cursor move does.
  The controller's own touch pointer (its input record +0x24/+0x28) is never read, and the layout framework's
  pointer handler exists but nothing registers one. NX_TRACE_TOUCH=1 logs
  touches, the items clicked or hovered and the ones a click missed; NX_INPUT `<frame>:M<x>x<y>` moves the mouse,
  `<frame>:W<notches>` turns its wheel (up positive).
