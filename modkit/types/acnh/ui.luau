-- acnh/ui.luau, for editors
local pages = require("./pages")
local types = require("./types")

--- A layout of the game as it is made, given to `ui.onLayout`.
export type Layout = {
    name: string,
    --- A copy of a pane, drawn just before it or before the pane `before`. With `part`, a copy of one that is another layout's.
    copy: (self: Layout, name: string, newName: string, part: string?, before: string?) -> types.LayoutParts & types.LayoutText,
    --- A pane that is there, to change.
    pane: (self: Layout, name: string) -> types.LayoutPane & types.LayoutText,
    --- Takes away a pane's user data, which fits it to its text.
    plain: (self: Layout, name: string) -> (),
    --- One of its materials.
    material: (self: Layout, name: string) -> types.LayoutMaterial,
}

--- A mark on the island's map: a `position`, and a `texture` or a pin of a `color`.
export type Mark = { position: vector, texture: types.TextureInfo?, size: number?, color: { number }? }

--- The commands a menu is about to show for an item, in order.
export type Commands = { types.Command } & {
    --- The first command that has one of these names, and where it is.
    find: (self: any, ...string) -> (types.Command?, number?),
    --- Takes out the commands with these names.
    remove: (self: any, ...string) -> (),
}

type OnCommands = (menu: any, commands: Commands) -> types.Command | false | nil

return (nil :: any) :: {
    --- Where a place in the world is on the screen, as the `x` and `y` of a screen's parts: 0, 0 is the middle, and up is more. Past the edges when it is out of sight to a side, nil when it is behind the camera.
    --- ```lua
    --- local x, y = ui.toScreen(acnh.player().body.position)
    --- ```
    toScreen: (position: vector) -> (number?, number?),
    --- The marks to have on the island's map while it shows. `corner` is true for the small map, false for the phone's.
    --- ```lua
    --- local npcs = acnh.watch("NpcActor")
    ---
    --- ui.onMap(function(corner)
    ---     local marks = {}
    ---     for _, npc in npcs() do
    ---         table.insert(marks, { position = npc.body.position, color = { 58, 123, 213 } })
    ---     end
    ---     return marks
    --- end)
    --- ```
    onMap: (f: (corner: boolean) -> { Mark }) -> (),
    --- The texture in `Model/<name>.Nin_NX_NVN.zs`, for `pane:show`. nil while it loads, so ask again. It stays loaded.
    texture: (name: string) -> types.TextureInfo?,
    --- The same, until you call `:drop()`. `:info()` is the texture.
    borrow: (name: string) -> { info: (self: any) -> types.TextureInfo?, drop: (self: any) -> () },
    --- Changes a layout of the game before it is first made. With `within`, only where it is a part of that layout.
    --- ```lua
    --- ui.onLayout("LMapMini", function(layout)
    ---     local pin = layout:copy("L_MapIconPlayer_00", "L_MyPin_00")
    ---     pin.visible = false
    --- end)
    --- ```
    onLayout: (name: string, f: (layout: Layout) -> (), within: string?) -> (),
    --- The game's pages, by class: `ui.pages.PocketMenuPage.onBuilt(f)`, while the mod loads. What `f` gets also has `view`, the page as its own class, and `panes`, its controls by name.
    pages: pages.Pages,
    --- The page of a sequence.
    pageOf: (sequence: any) -> any,
    --- The name of a button's sound event: `"KEY_B"` for `"b"`.
    keyEvent: (button: string) -> string,
    --- Called with each menu or window that opens, and its name.
    onSequence: (f: (sequence: types.SequenceBase, name: string) -> ()) -> (),
    --- Called before a menu shows its commands for an item. Return the one to do at once, `false` for none, or nil to show what is left in `commands`. With a class, only for that menu.
    onCommands: (class: string | OnCommands, f: OnCommands?) -> (),
    --- A command that does what `like` does and says `text`.
    command: (like: types.Command, text: string) -> types.Command,
    --- The command chosen last in a popup.
    chosenCommand: (popup: types.CommandSelectSeq) -> types.Command?,
    --- A text bubble over a player's head, seen only here. Returns false when the player already says something.
    bubble: (player: number, text: string, frames: number?) -> boolean,
    --- Opens the pockets over a page, then calls `f` once they close. Returns false when they can't open.
    openPockets: (page: any, f: (sequence: any) -> ()) -> boolean,
    --- Does one of the commands of an item in the pockets, as if it was chosen. Returns false when it can't be done now.
    useItem: (pocket: types.PocketMenuSeq, slot: number, choose: (commands: Commands) -> types.Command?) -> boolean,
}
