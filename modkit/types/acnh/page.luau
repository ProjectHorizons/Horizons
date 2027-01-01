-- acnh/ui.luau's pages and lists, for editors
local types = require("./types")

type Control = types.Control
type Button = types.AppUniteBtnCtrl

--- A scroll list of a page, from `page:list(path)`. Use it after the page's `onReady`.
export type List = {
    --- The game's own list.
    view: types.ScrollBtnListCtrl,
    --- How many buttons the list has.
    slots: (self: List) -> number,
    --- The button of a slot, nil when there is none.
    button: (self: List, slot: number) -> Button?,
    --- All the buttons, by slot.
    buttons: (self: List) -> { [number]: Button },
    --- How many items the list has, and which is selected.
    setItems: (self: List, count: number, selected: number) -> (),
    --- Turns the list's buttons on or off. `mode` is the list's `pauseButtonMode`.
    setEnabled: (self: List, on: boolean, mode: number) -> (),
    --- Makes the links from `button:link` again, for when the game wrote its own.
    relink: (self: List) -> (),
    --- Called for each slot that changes: `"render"` shows `item` in `slot`, `"move"` brings it there from the slot `from`, and `"clear"` empties it.
    onItem: (self: List, f: (op: "render" | "move" | "clear", slot: number, item: number?, from: number?) -> ()) -> (),
    --- Called with the item the cursor goes to.
    onFocus: (self: List, f: (item: number) -> ()) -> (),
    --- Called with the item that was chosen.
    onDecide: (self: List, f: (item: number) -> ()) -> (),
    --- Called when the cursor leaves the list up or down. Return the control it goes to.
    onLeave: (self: List, f: (direction: "up" | "down", line: number?) -> any) -> (),
}

--- One of the game's pages, given to `ui.pages.<Class>.onBuilt`.
export type Page = {
    --- The name of its class.
    class: string,
    --- The sequence that runs the page, after `onReady`.
    sequence: any,
    --- Its root control.
    root: (self: any) -> any,
    --- The control at a path such as `"/L_BtnOk_00"`, as its own class.
    pane: (self: any, path: string) -> any,
    --- A scroll list the page's layout has and the game does not use.
    list: (self: any, path: string) -> List,
    --- What a button the page does not use does, such as `"zr"`. `hint` is its text in the bar at the bottom.
    key: (self: any, button: string, hint: string | ((sequence: any) -> string?), f: (sequence: any, player: number) -> ()) -> (),
    --- The same, and again while the button is held. The right stick up is `26` and down is `27`.
    repeatKey: (self: any, button: string | number, hint: (string | ((sequence: any) -> string?))?, f: (sequence: any, player: number) -> ()) -> (),
    --- Takes a button from the page when it opens, when there is a hint for it.
    takeKey: (self: any, button: string, hint: string | ((sequence: any) -> string?), f: (sequence: any, player: number) -> ()) -> (),
    --- Plays one of the page's sounds by its event, such as `"KEY_B"`. Returns false when the page has no such event.
    sound: (self: any, event: string) -> boolean,
    --- Called with the control the cursor goes to.
    onFocus: (self: any, f: (control: any) -> ()) -> (),
    --- Called with the control that was pressed.
    onDecide: (self: any, f: (control: any) -> ()) -> (),
    --- Called once the page's sequence is made. Its lists can be used from here.
    onReady: (self: any, f: (sequence: any) -> ()) -> (),
    --- Called each time the page updates.
    onUpdate: (self: any, f: (sequence: any) -> ()) -> (),
}

return nil
