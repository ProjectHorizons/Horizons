# Languages and mods

## Languages and mods

The game's 14 languages are available, chosen from the system on *Automatic*. **Brazilian Portuguese** is a community
fan translation, not part of this repository: releases copy it in at the first start; from a source build, install it
with `python3 tools/setup_acnh.py --mod ptbr=<package>.zip`.

- **RomFS mods** (LayeredFS): a folder or zip with a `romfs/` tree; the first enabled mod with a file at a path wins.
- **NookKit JSON patch mods**: Message, Bcsv and Pack patches applied in memory when the game mounts its RomFS.
- **Luau mods** ([modkit](../modkit/README.md)): a folder or zip with a `main.luau`. A script can do anything the game
  can, so it stays off until you turn it on.

Import, enable, order and delete mods from the launcher's **Mods** pill; the choice is stored as `game.mods`. A mod
needs no ResourceSizeTable: file sizes are worked out from the files themselves (`games/acnh/resource_sizes.cpp`).
