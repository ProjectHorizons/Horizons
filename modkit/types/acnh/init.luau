-- acnh/acnh.luau, for editors
local classes = require("@self/classes")
local events = require("@self/events")
local tables = require("@self/tables")
local types = require("@self/types")
local struct = require("@struct")

--- A resident of the island, from `acnh.me()`, `acnh.resident(index)` or `acnh.players()`. Call its functions from a hook or a frame, not while the game starts.
export type Player = {
    --- 0 to 7, the first player is 0.
    index: number,
    name: string,
    --- The player's part of the save.
    save: types.SavePlayer,
    --- The rest of it: pockets, catalog, recipes.
    other: types.SavePlayerOther,
    --- Puts items in the pockets, in stacks. Returns how many fit.
    --- ```lua
    --- local me = acnh.me()
    --- me:give("DreamGlold", 30)
    --- ```
    give: (self: any, item: types.SaveItemName | string | number, count: number?) -> number,
    --- The items in the pockets.
    pockets: (self: any) -> { types.SaveItemName },
    --- The Bells in the wallet and the pockets.
    bells: (self: any) -> number,
    --- Adds Bells, or takes them when `count` is negative. Returns how many it really was.
    addBells: (self: any, count: number) -> number,
    --- The Bells in the bank.
    savings: (self: any) -> number,
    --- Adds to the bank, or takes from it when `count` is negative. Returns how many it really was.
    addSavings: (self: any, count: number) -> number,
    --- The Nook Miles.
    miles: (self: any) -> number,
    --- Adds Nook Miles, or takes them when `count` is negative. Returns how many it really was.
    addMiles: (self: any, count: number) -> number,
    --- The hotel tickets.
    tickets: (self: any) -> number,
    --- Adds hotel tickets, or takes them when `count` is negative. Returns how many it really was.
    addTickets: (self: any, count: number) -> number,
    --- Puts items in the home's storage. Returns how many fit.
    store: (self: any, item: types.SaveItemName | string | number, count: number?) -> number,
    --- A number the game remembers of the player, by its `Key` in the table `EventFlagsPlayerParam`.
    flag: (self: any, key: string) -> number,
    --- Sets one, up to the `MaxValue` of its row.
    setFlag: (self: any, key: string, value: number) -> (),
}

--- A player's reactions, by the game's names.
export type Reaction =
    "Smiling" | "Laughing" | "HappyFlower" | "Love" | "HappyDance" | "Outraged" | "Worried" | "Sighing" | "Thinking"
    | "SadSpiral" | "Frantic" | "Crying" | "Shocked" | "Aha" | "Surprised" | "ColdChill" | "Shaking" | "Nodding"
    | "IdeaBulb" | "QuestionMark" | "BrokenHeart" | "Sleepy" | "Blushing" | "OhGeez" | "Scheming" | "Clapping"
    | "Sneezing" | "Cheering" | "Greeting" | "SmugFace" | "Grin" | "WrySmile" | "Hesitate" | "Negative" | "Oops"
    | "Dance" | "AbsentMindedness" | "Shaki" | "Sleep" | "Silent" | "Hello" | "Apologize" | "Assent" | "Pardon"
    | "AddPrank" | "AddScaring" | "AddSitDown" | "AddYoga" | "AddHereYouGo" | "AddGymnastics" | "AddTakePictures"
    | "AddSmell" | "AddPraise" | "AddWaveHands" | "AddExcited" | "AddConfetti" | "AddViva" | "AddEntice" | "AddDance"
    | "RequestWillingness" | "RequestOkay" | "AddRadioGymnastics01" | "AddRadioGymnastics02" | "AddRadioGymnastics03"
    | "AddRadioGymnastics04" | "AddRadioGymnastics05" | "AddRadioGymnastics06" | "AddRadioGymnastics07" | "AddHula"
    | "AddGreetingBothHands" | "AddListen" | "AddMusclePose" | "AddRhythm" | "AddStretch" | "AddRequestLook"
    | "AddPoseCool" | "AddPoseNaturel" | "AddKKFesUpper" | "AddKKFesRight" | "AddKKFesLeft" | "AddKKFesLower"
    | "AddKKFesPosing00" | "AddKKFesPosing01" | "AddKKFesPosing02" | "AddKKFesPosing03" | "AddKKFesPosing04"
    | "AddKKFesPosing05" | "AddKKFesPosing06"

type HasIndex = { read index: number }

--- A villager who lives on the island, from `acnh.villagers()`.
export type Villager = {
    --- 0 to 9.
    index: number,
    --- The game's name for them, such as `"cat23"`.
    id: string,
    --- Their name, in the game's language.
    name: string?,
    --- The villager's part of the save.
    save: types.SaveAnimal,
    --- Where the villager is in the world now, nil when they are nowhere near.
    actor: (self: any) -> types.NpcActor?,
    --- How much they like a player, 0 to 255. It starts at 25.
    friendship: (self: any, player: HasIndex) -> number,
    --- Changes it as a gift does. Returns how much it changed.
    addFriendship: (self: any, player: HasIndex, change: number) -> number,
    --- A number the game remembers of the villager, by its `Key` in `EventFlagsNpcSaveParam`.
    flag: (self: any, key: string) -> number,
    --- Sets one, up to the `MaxValue` of its row.
    setFlag: (self: any, key: string, value: number) -> (),
    --- A number the villager remembers of a player, by its `Key` in `EventFlagsNpcMemoryParam`.
    --- ```lua
    --- for _, villager in acnh.villagers() do
    ---     if villager:memory(acnh.me(), "TalkCountToday") == 0 then
    ---         print(`{villager.name} has not been talked to today`)
    ---     end
    --- end
    --- ```
    memory: (self: any, player: HasIndex, key: string) -> number,
    --- Sets one, up to the `MaxValue` of its row.
    setMemory: (self: any, player: HasIndex, key: string, value: number) -> (),
}

return (nil :: any) :: {
    --- The game's classes: the save, pages, controls, sequences and actors.
    types: classes.Types,
    --- Adds classes of your own, or fields and functions to one of the game's. Returns the types with yours in them.
    --- ```lua
    --- local types = require("@acnh").define({
    ---     CharaMakeSeq = { fields = { flags320 = "0x320 u8" } },
    --- })
    --- ```
    define: (classes: struct.Defs) -> any,
    --- The address of a function, vtable or global, by its name.
    address: (name: string) -> number,
    --- The CRC32 the game keeps in place of a text, for a table's `.hshCstringRef` columns.
    hash: (text: string) -> number,
    --- What the game's events do, by the game's names. Their functions take hooks.
    actions: events.Actions,
    --- What the game's events ask, by the game's names. Their `ask` takes hooks.
    queries: events.Queries,
    --- The name of the place the game is in, such as `"MarketSmall"`.
    stage: () -> string,
    --- Sets the game's clock. A later day loads the island again, from 5 AM of the new day. An earlier day keeps the island's day until it loads.
    --- ```lua
    --- acnh.setTime({ year = 2027, month = 7, day = 20, hour = 9 })
    --- ```
    setTime: (time: { year: number, month: number, day: number, hour: number?, minute: number?, second: number? }) -> (),
    --- Plays one of the game's sounds on the next frame, at a position or everywhere. Call it on the main thread. Returns false when the game's list of sounds is full.
    playSound: (name: string, position: vector?) -> boolean,
    --- How high the ground is at a position, and its row of the table `ColGroundAttributeParam`. nil where there is none: past the map, or in a room's walls. Some of a bridge has a height and no row.
    --- ```lua
    --- local height, row = acnh.groundAt(acnh.player().body.position)
    --- if row and row.WaterCheck ~= 0 then
    ---     print("in the water")
    --- end
    --- ```
    groundAt: (position: vector) -> (number?, tables.ColGroundAttributeParamRow?),
    --- Whether the ground at a position takes furniture. It does not look at what is on it, `acnh.itemAt` does.
    canPlace: (position: vector) -> boolean,
    --- Who plays here does a reaction, as if picked on the wheel, until they move. It does not have to be learned. Returns false while they do something else, such as talk, sit or swim. An error when a player has none with that name.
    --- ```lua
    --- acnh.react("Love")
    --- ```
    react: (name: Reaction) -> boolean,
    --- Puts who plays here somewhere else in the place they are in, on the ground at a position. `angle` is where they face, in degrees: 0 is the camera, 90 right, 180 away. Without it they face as before. Returns false on water, where nobody can stand, and while they do something else. It does not look at what is built there.
    --- ```lua
    --- local home = acnh.player().body.position
    --- -- later, in the same place
    --- acnh.warp(home, 0)
    --- ```
    warp: (position: vector, angle: number?) -> boolean,
    --- Drops an item that is not furniture on the ground, on the island or in a room of a house. Returns false when its space is taken or the player is elsewhere.
    dropItem: (item: types.SaveItemName | string | number, position: vector) -> boolean,
    --- Puts down furniture, on the ground or on top of a table that takes it. Returns false when it does not fit or the player is elsewhere.
    placeFurniture: (item: types.SaveItemName | string | number, position: vector) -> boolean,
    --- What is on the ground at a position, and what is on top of it. nil for none.
    itemAt: (position: vector) -> (types.SaveItemName?, types.SaveItemName?),
    --- Takes what is on the ground at a position and is not furniture: a drop, but also what grows or is built there. Returns a copy of it, nil when there is none.
    pickupItem: (position: vector) -> types.SaveItemName?,
    --- Takes the furniture at a position, what is on top first. Returns a copy of it, nil when there is none.
    removeFurniture: (position: vector) -> types.SaveItemName?,
    --- Hangs an item on a wall of the room the player is in. `along` is the cell along the wall, 0 to 19. `row` goes from 0 at the top to 7 at the floor. Returns false when its space is taken or past the walls. It does not look at windows and doorways.
    hangItem: (item: types.SaveItemName | string | number, wall: "back" | "left" | "right", along: number, row: number) -> boolean,
    --- What hangs at a cell of a wall, nil for none.
    wallItemAt: (wall: "back" | "left" | "right", along: number, row: number) -> types.SaveItemName?,
    --- Takes down what hangs at a cell of a wall. Returns a copy of it, nil for none.
    removeWallItem: (wall: "back" | "left" | "right", along: number, row: number) -> types.SaveItemName?,
    --- A text as the game's UTF-16, in memory that is not given back. Returns its address and its length, with the zero at its end.
    utf16: (text: string) -> (number, number),
    --- Whether an actor, control, page or sequence is of a class or of one made from it.
    is: (object: any, class: string) -> boolean,
    --- The same object as its own class: a `Control` becomes an `AppUniteBtnCtrl`.
    cast: (object: any) -> any,
    --- The island's part of the save, nil before one loads.
    land: () -> types.SaveLand?,
    --- The actors in the world of a class, such as `"NpcActor"`. It looks at every actor, so use `acnh.watch` for each frame.
    actors: (class: string?) -> { any },
    --- `acnh.actors` for each frame: returns a function that gives the actors still there, or what `make(actor)` returned for each.
    --- ```lua
    --- local npcs = acnh.watch("NpcActor")
    ---
    --- game.onFrame(function()
    ---     for _, npc in npcs() do
    ---         print(npc.body.position)
    ---     end
    --- end)
    --- ```
    watch: (class: string?, make: ((actor: any) -> any)?) -> () -> { any },
    --- Who plays here, in the world. nil when there is none yet.
    player: () -> types.PlayerActor?,
    --- Everyone who lives on the island.
    players: () -> { Player },
    --- A player of the save by number, 0 for the first.
    resident: (index: number) -> Player?,
    --- Who plays here, as a resident. nil before the save loads.
    me: () -> Player?,
    --- The villagers who live on the island.
    villagers: () -> { Villager },
    --- The Poki of who plays here.
    poki: () -> number,
    --- Adds Poki, or takes it when `count` is negative. Returns how much it really was.
    addPoki: (count: number) -> number,
    --- A number the game remembers of the island, by its `Key` in `EventFlagsLandParam`.
    flag: (key: string) -> number,
    --- Sets one, up to the `MaxValue` of its row.
    setFlag: (key: string, value: number) -> (),
    --- An item by its `UniqueID` or `Label` in the table `ItemParam`. nil when the game has none. It lasts as long as `mem.temp`'s memory.
    item: (id: string | number, quantity: number?) -> types.SaveItemName?,
    --- The card of an item's DIY recipe, nil when it has none.
    recipe: (id: string | number) -> types.SaveItemName?,
    --- A table with the game's objects as keys. An object that takes another's place has nothing there.
    --- ```lua
    --- local state = acnh.store()
    --- state[player] = { jumps = 0 }
    --- ```
    store: (make: ((object: any) -> any)?) -> any,
    --- What one of the game's messages says, in the game's language: `acnh.message("KeyGuide", "3915")`. nil when there is none.
    message: (file: string, label: string) -> string?,
}
