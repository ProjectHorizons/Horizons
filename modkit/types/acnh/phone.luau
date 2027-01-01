-- acnh/phone.luau, for editors
local screen = require("./screen")

--- An app of the NookPhone. Give it a `page`, or an `open`.
export type App = {
    --- Its name on the phone.
    name: string,
    --- Its icon: the name of a file in `Model/`, the game's or the mod's.
    icon: string?,
    --- The color of its buttons.
    color: screen.Color?,
    --- What it shows in the phone's own screen.
    page: screen.Build?,
    --- Called when it is opened, to show a screen of your own over the phone.
    open: ((page: any) -> ())?,
}

return (nil :: any) :: {
    --- Adds an app to the NookPhone, after the game's. One with the same name takes its place.
    --- ```lua
    --- phone.app({
    ---     name = "Counter",
    ---     icon = "Layout_Counter",
    ---     open = function(page) mine:open(page) end,
    --- })
    --- ```
    app: (app: App) -> (),
    --- Puts the phone away, from an app.
    close: () -> (),
}
