-- acnh/screen.luau, for editors
--- Red, green and blue, 0 to 255: `{ 255, 250, 230 }`.
export type Color = { number }
--- A value, or a function that is asked for it each frame.
export type Value<T> = T | () -> T
--- How a `tween` moves.
export type Ease = "linear" | "in" | "out" | "inOut" | "back"

--- What every node has. `x` and `y` are from the middle of what it is in, and up is more. `alpha` is 0 to 1, `rotate` is in degrees.
export type Props = {
    x: Value<number>?, y: Value<number>?, width: Value<number>?, height: Value<number>?, scale: Value<number>?,
    rotate: Value<number>?, alpha: Value<number>?, visible: Value<boolean>?, color: Value<Color>?, grow: number?,
}
--- For `panel`: `radius` is how round its corners are.
export type PanelProps = Props & { radius: number? }
--- For `image`: `texture` is a name as `ui.texture` takes it.
export type ImageProps = Props & { texture: Value<string>? }
--- For `text`. `wrap` breaks it in lines, and `room` is how many letters one that changes can have.
export type TextProps = Props & { size: number?, align: ("left" | "center" | "right")?, wrap: boolean?, room: number? }
--- For `button`. `up`, `down`, `left` and `right` are where the D-pad goes, instead of the nearest button. `onLeft` and `onRight` are called there instead.
export type ButtonProps = Props & {
    text: Value<string>?, value: Value<string>?, size: number?, enabled: Value<boolean>?,
    onPress: (() -> ())?, onFocus: (() -> ())?, onBlur: (() -> ())?,
    up: (Node | false)?, down: (Node | false)?, left: (Node | false)?, right: (Node | false)?,
    onLeft: (() -> ())?, onRight: (() -> ())?, valueWidth: number?,
}
--- For `column`, `row` and `scroll`. `align` is across.
export type ContainerProps = Props & { gap: number?, padding: number?, align: ("start" | "center" | "end")? }
--- For `grid`.
export type GridProps = ContainerProps & { columns: number? }
--- For `toggle` and `choice`. `name(value)` is what the button says for a value.
export type ChoiceProps<T> = ButtonProps & { name: ((value: T) -> string)? }
--- For `input`. With `max` it asks for a number, on the number pad.
export type InputProps = ButtonProps & { letters: number?, max: number?, unit: string? }
--- For `tabs`.
export type TabsProps = ButtonProps & { gap: number? }
--- For `progress`. `back` is the color of what is not filled, and `vertical` fills it from the bottom up.
export type ProgressProps = Props & { back: Color?, vertical: boolean? }
--- For `list`. `cell` builds one, and `around` is how many lines are kept past those seen.
export type ListProps = Props & {
    count: Value<number>, columns: number?, rowHeight: number?, gap: number?, padding: number?, around: number?, size: number?,
    cell: ((cell: Node, index: () -> number) -> ())?, text: ((index: number) -> string)?, value: ((index: number) -> string)?,
    onPress: ((index: number) -> ())?, onFocus: ((index: number) -> ())?,
}
--- For `number` and `slider`.
export type NumberProps = ChoiceProps<number> & { min: number?, max: number?, step: number?, gap: number? }

--- Something a screen has. Each of its functions adds another node in it.
export type Node = {
    --- The screen it is in.
    owner: Screen, props: { [string]: any }, control: any,
    --- Nothing of its own, only what is put in it.
    group: (self: Node, props: Props?) -> Node,
    --- A filled rectangle.
    rect: (self: Node, props: Props?) -> Node,
    --- A rectangle with round corners.
    panel: (self: Node, props: PanelProps?) -> Node,
    --- One of the game's textures, or the mod's.
    image: (self: Node, props: ImageProps?) -> Node,
    --- A text, or a function for one that changes.
    text: (self: Node, text: Value<string>, props: TextProps?) -> Node,
    --- A layout of the game's, such as `"LCmnDialogBtn"`. `onFrame` is called each frame to change what is in it.
    part: (self: Node, layout: string, props: (Props & { onFrame: ((control: any, node: Node) -> ())? })?) -> Node,
    --- A button. With `text` it looks as the game's. Without, it is only what you put in it.
    button: (self: Node, props: ButtonProps?) -> Node,
    --- A button that turns something on and off.
    toggle: (self: Node, text: Value<string>, get: () -> boolean, set: (on: boolean) -> (), props: ChoiceProps<boolean>?) -> Node,
    --- A button for one value of a list.
    choice: <T>(self: Node, text: Value<string>, values: { T }, get: () -> T, set: (value: T) -> (), props: ChoiceProps<T>?) -> Node,
    --- A number with a minus and a plus.
    number: (self: Node, text: Value<string>, get: () -> number, set: (value: number) -> (), props: NumberProps?) -> Node,
    --- A number that left and right change.
    slider: (self: Node, text: Value<string>, get: () -> number, set: (value: number) -> (), props: (NumberProps & { icon: string? })?) -> Node,
    --- A text the player types on the game's keyboard, or a number when it has a `max`.
    input: (self: Node, text: Value<string>, get: () -> any, set: (value: any) -> (), props: InputProps?) -> Node, -- a number with `max`
    --- Tabs, which L and R change too.
    tabs: (self: Node, tabs: { string } | { { name: string, icon: string } }, get: () -> string, set: (name: string) -> (), props: TabsProps?) -> Node,
    --- A bar, filled from 0 to 1.
    progress: (self: Node, get: () -> number, props: ProgressProps?) -> Node,
    --- A scroll of any length. Only the cells that are seen exist, so what is in one is functions of `index()`.
    --- ```lua
    --- column:list({
    ---     width = 1240, height = 560, columns = 8, rowHeight = 130,
    ---     count = function() return #found end,
    ---     cell = function(cell, index)
    ---         cell:image({ width = 110, texture = function() return found[index()]:icon() end })
    ---     end,
    --- })
    --- ```
    list: (self: Node, props: ListProps) -> Node,
    --- What is in it goes one below the other.
    column: (self: Node, props: ContainerProps?) -> Node,
    --- What is in it goes side by side.
    row: (self: Node, props: ContainerProps?) -> Node,
    --- What is in it goes in columns.
    grid: (self: Node, props: GridProps?) -> Node,
    --- A column cut to its height, which follows the cursor and the right stick.
    scroll: (self: Node, props: ContainerProps?) -> Node,
    --- An empty space in a container.
    space: (self: Node, size: number?) -> Node,
    --- How far down a `scroll` or a `list` is, 0 to 1.
    scrolled: (self: Node) -> number,
    --- Shows the name of an item over a button, as the pockets do. For a `part` of a name balloon, such as `"LPocketBalloon"`.
    showName: (self: Node, button: Node, item: any) -> (),
    --- Changes its props.
    set: (self: Node, props: { [string]: any }) -> Node,
    --- Takes it out of the screen.
    remove: (self: Node) -> (),
    --- Takes out everything in it.
    clear: (self: Node) -> Node,
    --- Moves numbers or colors to other values over some seconds, then calls `done`.
    tween: (self: Node, props: { [string]: number | Color }, seconds: number, ease: Ease?, done: (() -> ())?) -> Node,
    [string]: any,
}

--- A screen of your own, from `screen.new`.
export type Screen = {
    isOpen: boolean, title: string?,
    --- Opens it over the game, or over a page. Without a page it does not open while the player is busy.
    open: (self: Screen, over: any?, player: number?) -> (),
    --- Closes it.
    close: (self: Screen) -> (),
    --- Builds it again, with what it has now.
    rebuild: (self: Screen) -> (),
    --- Shows something else in it. B comes back.
    go: (self: Screen, build: Build, title: string?) -> (),
    --- Goes back, as B does.
    back: (self: Screen) -> (),
    --- Puts the cursor on a button, or on an item of a list.
    focus: (self: Screen, button: Node, index: number?) -> (),
    --- What a button of the pad does. `text` is in the bar at the bottom, or `false` for one that is not. Without `text`, the button does nothing.
    key: (self: Screen, key: string, text: (string | false)?, f: (() -> ())?, options: { repeats: boolean?, sound: string? }?) -> (),
    --- Plays one of the screen's sounds by its event. Returns false when it has none.
    sound: (self: Screen, event: string) -> boolean,
    --- Whether a button is held, such as `"zl"`.
    held: (self: Screen, key: string) -> boolean,
    --- How far right and up a stick is, -1 to 1.
    stick: (self: Screen, name: "left" | "right") -> (number, number),
}

--- Builds what a screen shows. `root` is 1920 by 1080, with 0, 0 in its middle.
export type Build = (root: Node, screen: Screen) -> ()

--- What a screen is made with. `hold = false` lets the player move while it is open. `passive = true` is only there to see, and takes no buttons. `sounds` names the layout of the game whose sounds it has.
export type Options = {
    build: Build, frame: ((root: Node) -> Node)?, color: Color?, title: string?,
    onOpen: (() -> ())?, onClose: (() -> ())?, onUpdate: ((seconds: number) -> ())?, onBack: (() -> ())?,
    keys: { [string]: { any } }?, guides: boolean?, hold: boolean?, fade: number?, passive: boolean?, comesOut: boolean?,
    sounds: (string | false)?,
}

return (nil :: any) :: {
    --- Makes a screen. `build` is called each time it opens.
    --- ```lua
    --- local mine = screen.new({
    ---     build = function(root)
    ---         local panel = root:panel({ width = 900, height = 600, radius = 48, color = { 255, 250, 230 } })
    ---         panel:text("Hello", { size = 64 })
    ---     end,
    --- })
    --- mine:open()
    --- ```
    new: (options: Options) -> Screen,
    --- Asks for a text on the game's keyboard, or for a number when it has a `max`. `done(nil)` when the player does not answer.
    prompt: (
        options: { text: string?, letters: number?, max: number?, title: string?, unit: string? },
        done: (said: any) -> () -- a text, or a number with `max`; nil when not said
    ) -> (),
    --- Asks a question with choices of your own. `done(nil)` when the player does not answer.
    choose: (options: { text: string, choices: { string }, color: Color? }, done: (index: number?) -> ()) -> (),
    --- Asks a yes or no question.
    confirm: (options: { text: string, yes: string?, no: string?, color: Color? }, done: (yes: boolean) -> ()) -> (),
    --- Says something at the top for some seconds, whatever the player does. 3 without `seconds`.
    toast: (text: string, seconds: number?) -> (),
    --- Whether a screen is open over a page.
    isOver: (page: any) -> boolean,
    --- Closes the screen over a page.
    closeOver: (page: any) -> (),
}
