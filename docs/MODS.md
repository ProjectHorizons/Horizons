# Languages and mods

## Languages and mods

The game's 14 languages are available, chosen from the system on *Automatic*. **Brazilian Portuguese** is a community
fan translation by Paulo, shipped in `assets/mods/` with the author's permission: releases copy it in at the first
start, and `tools/setup_acnh.py` installs it in a source build.

- **RomFS mods** (LayeredFS): a folder or zip with a `romfs/` tree; the first enabled mod with a file at a path wins.
- **NookKit JSON patch mods**: Message, Bcsv and Pack patches applied in memory when the game mounts its RomFS.
- **Luau mods** ([modkit](../modkit/README.md)): a folder or zip with a `main.luau`. A script can do anything the game
  can, so it stays off until you turn it on.

Import, enable, order and delete mods from the **Mods** row on the launcher's Home; the choice is stored as `game.mods`. A mod
needs no ResourceSizeTable: file sizes are worked out from the files themselves (`acnh/resource_sizes.cpp`).

## New item icons

A mod can add icons to the game's own, with a changed table or NookKit rows (`acnh/added_icons.cpp`):

- `ItemUnitIcon` is the model of an item on the ground. An added row needs a new `Label`, and a `ResName` of at most 31
  characters: the file `Model/<ResName>.Nin_NX_NVN.zs`. `ModelName` is the model's name inside that file. Items name the
  icon in `ItemUnitIcon.hshCstringRef`.
- `ItemMenuIcon` is an item's picture in menus: `Model/Layout_MenuIcon_<ResName>.Nin_NX_NVN.zs`. Items name the
  icon in `ItemMenu.hshCstringRef`.

An item names an icon by the CRC32 of its `Label`: `{"crc32": "<Label>"}` in a NookKit row.

A NookKit row for a new icon also needs a `UniqueID u16` the table does not use, or it replaces the row that has it. The
log names each row it leaves out, and why.
