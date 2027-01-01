-- The globals a mod has, for editors (luau-lsp: types.definitionFiles)
--- A number, `"0x..."` past 2^53, or a view.
type Pointer = any

--- The kind of a value in memory.
type Kind = "u8" | "s8" | "u16" | "s16" | "u32" | "s32" | "u64" | "s64" | "f32" | "f64" | "bool"

--- A heading, or `{ id, value }` with what it needs of `name`, `info`, `min`, `max`, `step` and `options`.
type Setting = string | { [any]: any }

--- What `game.scope()` returns. `get` is its value, nil when nothing set one. `with` sets it while `f` runs.
type Scope = { get: (self: any) -> any, with: (self: any, value: any, f: (...any) -> ...any, ...any) -> ...any }

--- The game and the mod itself.
declare game: {
    --- Where the game's main module is in memory.
    base: number,
    --- The game's version.
    version: string,
    --- The version of what mods can use. It goes up when something changes in a way a mod could notice.
    api: number,
    --- Calls `f` once per frame, on the game's main thread. A function that fails is turned off.
    onFrame: (f: () -> ()) -> (),
    --- Calls `f` before the mod is loaded again, to put back what it changed.
    onUnload: (f: () -> ()) -> (),
    --- A value that stays when the mod is loaded again. `value` is what it is the first time.
    keep: <T>(name: string, value: T) -> T,
    --- Whether the mod a function is of is still loaded as it was then.
    isLoaded: (f: (...any) -> ...any) -> boolean,
    --- Runs a function as the mod it is of: its errors are logged, and its time is that mod's.
    run: (f: (...any) -> ...any, ...any) -> ...any,
    --- Something that holds only while a function runs, and only on its thread.
    --- ```lua
    --- local paying = game.scope()
    ---
    --- types.ShopBuyTailorSeq.checkOut:during(paying, function(shop)
    ---     return true -- what paying:get() gives until checkOut is done
    --- end)
    --- ```
    scope: () -> Scope,
    --- Settings the player can change in the Mods page (F1). Read them when you need them.
    --- ```lua
    --- local settings = game.settings({
    ---     "Swimming", -- a heading
    ---     { "swim", true, name = "Swim without A", info = "The stick is enough" },
    ---     { "speed", 2, min = 1, max = 5, step = 0.5 },
    ---     { "mode", "calm", options = { "calm", "wild" } },
    --- })
    --- ```
    settings: (list: { Setting }) -> { [string]: any },
    --- The mod's own table, kept with the island. It is written when the game saves, and only then.
    --- ```lua
    --- game.data.visits = (game.data.visits or 0) + 1
    --- ```
    data: { [any]: any },
    --- Calls a function of the game by its address. The signature is `result(arguments)`, a letter each.
    call: (address: Pointer, signature: string, ...any) -> any,
    --- Calls `f(original, ...)` in place of a function of the game. Only while the mod loads.
    hook: (address: Pointer, signature: string, f: (original: (...any) -> any, ...any) -> any) -> (),
    --- An address the game can call, for a delegate or a vtable. Only while the mod loads.
    callback: (signature: string, f: (...any) -> any) -> number,
}

--- The game's memory. A mod can write any of it, so a wrong address can crash the game.
declare mem: {
    --- Reads a value.
    read: (kind: Kind, address: Pointer) -> any,
    --- Writes a value.
    write: (kind: Kind, address: Pointer, value: any) -> (),
    --- Copies bytes.
    copy: (to: Pointer, from: Pointer, size: number) -> (),
    --- Reads a text.
    string: (address: Pointer, max: number?) -> string,
    --- Reads a UTF-16 text.
    utf16: (address: Pointer, units: number) -> string,
    --- Writes a UTF-16 text, cut to `units`.
    setutf16: (address: Pointer, units: number, text: string) -> (),
    --- Memory for as long as the game runs, zeroed.
    alloc: (size: number) -> number,
    --- Memory until the hook, callback or frame function that runs is done, zeroed.
    temp: (size: number) -> number,
}

--- Windows over the game, for tools and tests. Call them each frame, from `game.onFrame`.
declare overlay: {
    --- A window, shown as long as this is called each frame. `f` draws what is in it.
    window: (title: string, f: () -> ()) -> (),
    --- A line of text.
    text: (text: string) -> (),
    --- A button. Returns true when it is pressed.
    button: (label: string) -> boolean,
    --- A checkbox. Returns what the user made it.
    checkbox: (label: string, on: boolean) -> boolean,
    --- A part that folds. `f` runs while it is open.
    section: (label: string, f: () -> ()) -> (),
    --- A number. Returns what the user made it.
    number: (label: string, value: number, step: number?) -> number,
    --- A whole number. Returns what the user made it.
    integer: (label: string, value: number) -> number,
    --- A text field. Returns what the user typed.
    input: (label: string, text: string) -> string,
    --- A color, each part 0 to 1. Returns what the user picked.
    color: (label: string, red: number, green: number, blue: number, alpha: number) -> (number, number, number, number),
}
