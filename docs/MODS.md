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

A mod can add icons to the game's own, with changed tables or NookKit rows (`acnh/added_icons.cpp`):

- `ItemUnitIcon`: the model of an item on the ground, the file `Model/<ResName>.Nin_NX_NVN.zs`. `ModelName` is the
  model's name inside that file.
- `ItemMenuIcon`: its picture in menus, the file `Model/Layout_MenuIcon_<ResName>.Nin_NX_NVN.zs`.
- `ItemParam`: the item names both icons by the CRC32 of their `Label`.

A `romfs/NookKit/Bcsv/icons.json` that gives the apple new icons:

```json
[
  { "file": "ItemUnitIcon", "rows": [ {
      "Label string32": "MyMod_Lamp",
      "ResName string64": "UnitIconMyModLamp",
      "ModelName string32": "UnitIconMyModLamp",
      "ScaleOffset f32": 0.8,
      "ColorIndex s8": -1,
      "CatalogItemUniqueID u16": 65534
  } ] },
  { "file": "ItemMenuIcon", "rows": [ {
      "Label string32": "MyMod_Lamp",
      "ResName string32": "MyModLamp"
  } ] },
  { "file": "ItemParam", "rows": [ {
      "UniqueID u16": 2213,
      "ItemUnitIcon.hshCstringRef": { "crc32": "MyMod_Lamp" },
      "ItemMenu.hshCstringRef": { "crc32": "MyMod_Lamp" }
  } ] }
]
```

- Start labels with your mod's name: of two rows with the same new label only one counts.
- `Label` and `ResName` have at most 31 characters.
- Leave out an icon's `UniqueID`: with one that the table has, the row replaces that icon instead.
- Columns left out are 0, so keep the three numbers above unless the icon needs others.

The log says which icons were left out, and why.
