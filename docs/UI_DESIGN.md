# UI design: the Horizons look

Every menu Project Horizons draws follows one design: the in-game settings screen (F1), the launcher's main menu and
setup pages, their popups and overlays. A new menu, page, popup or control uses the parts below as they are, with the
values given here, so it looks and behaves like the screens already there. When something new is truly needed, it is
built from these parts and added to this document.

The look follows the game's own menus (the catalogue, the DIY workbench, the key guides) in our colours: a rounded
card with a blue header holding the page tabs and the "Horizons" wordmark, a cream page of catalogue rows, and blue
key guides at the bottom. The approved reference pictures were rendered from the game's layouts by script and live in
`private/ui_reference` (never committed: they contain game data). The values here are taken from them.

The F1 screen and the launcher are built on these parts. The launcher keeps its old colour names in `launcher/rows.h`, mapped onto the `kHz*` colours there; a widget it
reworks takes the parts below.

## Principles

1. **Our own drawing, never the game's files.** Shapes are drawn in code, the solid icons are our own pictures
   (`assets/ui_icons`); the fonts are the bundled open ones. No texture, font or picture from the game is committed or shipped.
2. **Every colour means something.** Blue: the header, the open tab, key guides. Teal: a page's main button. Beige: the other
   buttons. Red: what deletes. Cream: the page and the tab
   strip. Orange stripes: the focused row. Bark brown: explanations. Pale grey: a setting that is off.
3. **One list per page.** Settings are catalogue rows in one centred column; a page never splits into panels.
4. **Everything clickable answers.** The pointing hand cursor on hover; the striped bar under the row under the
   pointer or the controller's focus; a key guide brightens under the pointer.
5. **The key guides say what the buttons do.** Each guide shows the key of the player's own controller (or keyboard)
   and is also clickable.
6. **Same sizes everywhere.** Sizes are design pixels for a 1280x720 window times the screen's scale (`theme_scale`),
   so a screen reads the same on a laptop, a 4K monitor or a phone. The reference was drawn at 1920x1080: its pixels
   times 2/3 are the design pixels below.

## Colour

Defined once in `runtime/src/ui/theme.h` (`kHz*`). Use the names, not new values.

| Token | RGB | Use |
|---|---|---|
| `kHzHeader` | 21, 145, 209 | The header band, key guide pills |
| `kHzCapsule` | 56, 160, 215 | The pale capsules in the header |
| `kHzPage` | 245, 247, 225 | The page, popups |
| `kHzStrip` | 253, 253, 229 | The tab strip, the wordmark, key marks and text on blue |
| `kHzTabSel` | 0, 109, 166 | The open tab's icon and name pill, headings, focus edges |
| `kHzTabText` | 242, 246, 247 | Text on `kHzTabSel` |
| `kHzTabOff` | 185, 197, 194 | The other tabs' icons |
| `kHzShoulder` | 138, 121, 101 | The L / R key caps beside the tabs |
| `kHzBarA`, `kHzBarB` | 251, 195, 112 / 249, 208, 118 | The focus bar and its stripes; selected list items |
| `kHzText` | 21, 22, 24 | Row names and values, all text on the page |
| `kHzSubtext` | 151, 117, 67 | The footer's explanation, taglines |
| `kHzDim` | 186, 188, 171 | A value that is off |
| `kHzDash` | 251, 195, 112 | The dashes under section headings, edges of fields: `kHzBarA`, the focus bar's orange |
| `kHzBalloon` | 253, 236, 159 | The choice balloon (a value's list) |
| `kHzChoiceText` | 124, 104, 69 | The choices in the balloon |
| `kHzDanger` | 198, 13, 27 | Warnings and errors, and the destructive button's face (teal's opposite) |
| `kHzTeal` | 13, 198, 184 | The button's face: marks for what is done, found, on or in use (text stays `kHzText`) |
| `kHzChoiceMark` | 255, 206, 0 | The mark under the choice pointed at |

Derived colours, never new ones:

- **Hovered**: a tab's icon mixes 45 % toward `kHzTabSel`; a key guide brightens by `theme_shade(kHzHeader, 1.12)`
  and darkens to 0.9 while pressed.
- **The card's rim** is lit from the top left: in the header (62, 183, 239) on top, (71, 194, 248) at the left,
  (17, 137, 197) at the right; on the page (245, 246, 242) at the left, (196, 201, 179) at the right,
  (212, 216, 201) at the bottom; blended with cos² weights around the corners (`hz_card`).
- **"Applies after a restart"** is `theme_shade(kThemeBell, 0.78)`.
- **Behind the card in the game**, the game is dimmed with `rgb(20, 40, 60, 140)`; in the launcher the window is
  that colour, opaque (the renderer's clear colour, `launcher/main.cpp`).

## Type

Sizes are ImGui's, which sizes a font by its line (ascent to descent), not its em: Nunito's line is 1.364 em,
Fredoka's 1.21. `large` at 42 gives Nunito the cap height of the reference's 27 px rows.

| Role | Font | Size (design px) |
|---|---|---|
| Row names | Nunito Bold (`ThemeFonts::large`) | 42 |
| Row values, section headings (`kHzTabSel`) | Nunito Bold | 42 × 0.94 |
| Key guide labels | Nunito Bold | 42 × 0.882 |
| The footer's explanation | Nunito Bold | 42 × 0.784 |
| The open tab's name | Nunito Bold | 42 × 0.706 |
| Key marks | Nunito Bold | the page's text size × 0.85 |
| "Applies after a restart" | Nunito Bold | the page's text size × 0.8 |
| The wordmark | Fredoka SemiBold (`wordmark`) | 77, slanted 0.2, tracking 2.7, drawn three times 0.67 px apart |
| F1's About title ("Project Horizons" by the emblem) | Fredoka SemiBold (`title`) | 30 |
| The launcher's rows and headings | Nunito Bold (`large`) | as F1's: names 42, headings 42 × 0.94 |
| The launcher's card names | Nunito Bold (`large`) | Fredoka's old em: 33.8 of 42 (× the old factor) |
| The launcher's body text | Nunito Bold (`body`) | 20 |

Both fonts are compiled in (`assets/fonts/`, SIL OFL); the game's own font is never used. The system's fonts are
merged under them for other scripts and CJK; a player's own `fonts/ui.ttf` replaces the text font in the game. Every
string is an i18n key (`runtime/src/ui/i18n*.inc`), never literal text, except proper names and "Horizons".

## Icons

Page icons are our own pictures, `assets/ui_icons/<name>.png`: 256 px square, the icon in alpha (the colour is
ignored), saved as 8-bit grey + alpha or RGBA, not interlaced (the build refuses others), compiled in as the files' bytes by the build (`nx_ui_icons` in `CMakeLists.txt`), decoded with zlib when the
fonts are built and baked into the font atlas at the sizes drawn. A build without zlib draws the line icons instead
(the launcher: Lucide's glyphs first). `hz_icon` draws one in a square of the tab's size (the open tab's 49 px in `kHzTabSel`, the others 43 px
in `kHzTabOff`); inner details are holes. Each picture places its icon in the square as the reference places the
game's icon for that page (largest extent and centre, measured in its 128 px cells: Game 98, Video 105, Audio 110,
Controls 107, Online 109, Mods 102, About 105); the launcher's own take 110 (the category textures' largest), centred.
So the icons read the same size on every page.

| Page | Icon |
|---|---|
| Game (with Saves and amiibo) | `kIconLeaf`: our logo's leaf (tools/generate/make_emblem.py) |
| Video | `kIconScreen`: a television, its screen filled |
| Audio | `kIconNote`: an eighth note |
| Controls | `kIconController`: a pad with its d-pad and buttons cut out |
| Online | `kIconSignal`: a dot with two waves |
| Mods (only when mods are loaded; also the launcher's Mods row and window) | `kIconPuzzle`: a jigsaw piece |
| About | `kIconInfo`: a disc with an i cut out |
| The launcher's Home | `kIconHouse`: a house, its door cut out |
| The launcher's Settings | `kIconGear`: a gear, its hub cut out |
| The launcher's Online, Credits | `kIconSignal`, `kIconInfo` |
| The setup's steps | `kIconFolder` (files), `kIconBox` (install), `kIconHammer` (build, prepare), `kIconPlay` (play) |
| The launcher's rows, cards and marks | `kIconHouse`, `kIconBox`, `kIconMonitorDown`, `kIconFolder`, `kIconLeaf`, `kIconRefresh`, `kIconKey`, `kIconCheck`, `kIconCross`, `kIconWarning`, `kIconTrash` |
| A direction in text (the d-pad's keys on Controls) | `kIconArrow`: an arrow pointing up, turned by `hz_icon`'s `turns`; as tall as the text's capitals, centred on them, a space after the word |

A new solid icon is a new picture in the same style (filled, readable at 43 px, placed by the rule above) and an entry
in `ThemeIcon` and `kUiIcons` (`theme.cpp`). To change an icon, change its picture and build again.
Text never relies on a system font: a symbol Nunito lacks (an arrow) is one of these pictures. `theme_icon` (the
launcher's icons in circles, chips and status marks) draws these pictures too; Lucide is only its fallback for an icon
with no picture.

## The card

`hz_card(dl, a, b, header_h, scale, framed)`:

- **Card**: in the game, 12 px from the screen's edges, at most 16:9, centred; corner radius 31.3, an 8 px rim
  coloured by the direction it faces (see Colour), its colour changing where the header's wave meets each side. Both
  rim edges are antialiased, and the page and header reach under it, so no seam shows. The launcher's card is its
  whole window without the frame (`framed` false): no rim, square corners, nothing around it. Its inner area is
  returned.
- **Header**: `kHzHeader` from the inner top down to 160 px, its bottom edge a sine wave 3.3 px each way with one
  period per 853 px, one shape with the top's rounding. Six `kHzCapsule` capsules 40.7 px tall sit in it at the
  reference's places (as fractions of the card's width), leaving out any that would reach the wave. They drift right
  at `kHzCloudSpeed` (8 px a second), the pattern repeating every half width so the whole header has them; a screen
  showing the card redraws every frame.
- **Page**: `kHzPage` below the header.

## Header parts

**Tabs** (`hz_tabs`): one per page, left-aligned, the strip's left end 24 px from the card's inner edge and its centre
73.3 px below the inner top.

- The strip: a `kHzStrip` bump of radius 41.3 per tab, 65.3 px apart, over a band 57.3 px tall from the first tab to
  the last.
- The open tab's icon 49 px in `kHzTabSel`; the others 43 px in `kHzTabOff`. Its name in a `kHzTabSel` pill 29.7 px
  tall and the name + 40 px wide, centred 46.7 px above the strip's centre, text `kHzTabText`.
- L / R key caps 48.7 px outside the end tabs and 23.3 px below the strip's centre: `kHzShoulder`, 29.3 px tall (wider
  for longer names), radius 7, a 2.7 px `kHzStrip` rim, the key's name in `kHzStrip`. The names follow the player's
  controller: L / R, LB / RB, L1 / R1, or PgUp / PgDn without one.
- A click on a tab opens it; on L / R the one before or after, going round. The shoulder buttons (and PgUp / PgDn)
  change the tab from anywhere.

**Steps** (the launcher's setup): the same strip without L / R and without clicks (`hz_tabs` with `l`, `r` null), one
bump per step, the current one large with its name in the pill; the pill stays right of the strip's left end.

**The launcher's header**: the tabs Home, Game, Video, Audio, Controls, Online and Credits once there is a game folder to
play; the steps on the setup's and the preparation's pages; nothing on the first page. A page opened from another (a mod,
the saves) keeps its tab. L / R (PgUp / PgDn) change the tab.

**Wordmark** (`hz_wordmark`): "Horizons" in `kHzStrip`, its right edge 20 px from the card's inner edge, centred
66.7 px below the inner top. Left out when it would come within 24 px of the tabs.

## The page

**Column**: the rows in one column at most 853 px wide, centred, at least 80 px from the card's sides. It starts 14 px under the header and scrolls above the footer; the first row's centre is 52 px below the
header's edge. The launcher's pages use the same column and spacing (its first heading as far under the header, its row
bars reach 26.7 px past the text, as F1's).

**The launcher's pages** (`launcher/pages.h`):

- Everything is a page: a list opens the page of what was chosen, and Back returns to the row it was opened from. Popups
  only ask a question (`ask`), one at a time, with the answer that changes nothing focused.
- **Home**: the emblem, the island and Play at the left, rows at the right, over the whole width; one column in portrait.
- **A row** (`row`): the name, a value in `kHzSubtext` before an arrow when it opens a page, its explanation in the
  footer. An arrow only where another page opens. A long path keeps its end.
- **A page's buttons** are at the end of what they act on, one of them teal at most.
- **A page's title** is a section heading. A settings page starts with its tab's name, or with its first
  section's heading (Video); on a phone the header has the name.
- **A long job** (`job_page`: the preparation, a checkout's build): what is running and the percent over a 22 px bar, then
  Stop and Show details, which holds the log and the time. When it fails: what went wrong, the log's end and its path, and
  Try again as the teal button.

**The launcher on a phone** (`kPhone` in `launcher/touch.h`; the frame in `launcher/phone.cpp`): the same pages, 480 px
across upright and 480 px high sideways.

- Four tabs, Home, Mods, Saves and Settings, at the bottom upright and at the left sideways, clear of the gesture bar
  and the camera; the open one's icon in a `kHzStrip` pill. A page opened from another has its name and an arrow back in
  the header, and Settings lists the pages that are tabs on a computer. The preparation's pages have no tabs.
- The header and the tabs are the same blue with the same waved edge, one the other turned over. The header's wave
  drifts right and the tabs' left, 16 px a second. Only the header has the pale capsules (`hz_clouds`), as far apart as
  on a computer.
- No footer and no key guides: a row's explanation opens from a tap on its "?". No focus bar follows a finger.
- A page scrolls by dragging anywhere, and a press that became a drag presses nothing; a field being typed in stays
  above the keyboard.

**Row** (`row` in `settings.cpp`; the catalogue's row): 53.3 px apart.

- The name at the left, 26.7 px in, `kHzText`, wrapped when it is long.
- In the launcher a "?" follows the name of a row with an explanation: a beige disc, 0.37 of the text's size in
  radius. The mouse over it shows the explanation in a balloon (`kHzBalloon`) under the name, over it near the window's
  end; the footer has it only while the keys drive. A result (a test's, an error) is a line under its row instead.
- No explanation for a setting whose name and choices already say what it does.
- The control at the right, 26.7 px in, in 45 % of the width (at most 360 px); under the name when the column is
  narrower than 560 px. In the launcher the name has what a switch or a short value leaves, and a long value what the
  name leaves.
- "Applies after a restart" under the name, only while the setting waits for one and its value differs from the one
  the game started with (changed and changed back: no note).
- The name (with its note) and the control are each centred on the row's height, which grows for a wrapped name or
  the note.
- No divider between rows; dashes only under section headings.
- Hovered or focused: the focus bar under it and its explanation in the footer.

**Focus bar** (`hz_focus_bar`): 49.3 px tall, the full width of the column, corners of radius 21.3 with a squarer
curve (exponent 3), `kHzBarA` with `kHzBarB` stripes half of a 42.7 px period wide, rising to the right, fixed to the
screen.

**Dashes** (`hz_dashes`, under section headings): dashes 8.7 px long every 17 px, 2 px thick with round ends, `kHzDash`, centred in the width.

**Values** (the row's control):

- **A choice**: its value right-aligned in `kHzText`; while the row is hovered or focused, chevrons either side. A
  chevron, or left / right, steps through the choices; a click or A on the value opens the choice balloon under it. A value wider than its room ends in "…" with the full
  text on hover. The console's own choice is tagged "· console original" in the balloon only, not in the row's value.
- **The choice balloon** (`hz_choice_list`, the game's MsgWinSelWin): a `kHzBalloon` balloon under the value's row,
  its right edge at the card's content edge (the key guides', in both), moved to stay on the
  screen. No outline on the focused choice: its mark shows it. Its shape follows the number of choices, as the game's BtnNum
  animation picks it: a pill for 1, one oval for 2-3, two stacked ovals for 4-5, three for 6-7, the waists between them
  12 px (two) or 10 px (three) in from the sides. Sizes (game px at 1920; design px are 2/3):

  | Choices | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
  |---|---|---|---|---|---|---|---|
  | Width × height | 444 × 176 | 554 × 300 | 594 × 360 | 610 × 398 | 610 × 502 | 610 × 576 | 610 × 646 |

  (Measured from the game's render of each BtnNum frame. 8 and more: the 7's balloon, at most 7 shown, the rest
  scroll inside it.) Wider when a choice needs it. The choices in
  `kHzChoiceText` at the rows' size, 84 px in, 54.7 px apart (50.7 from 6 on), centred in the balloon; under the
  choice hovered or focused (the current one when it opens) a `kHzChoiceMark` mark 23.9 px tall, 10 px below the
  text's centre, 5 px past the text each side. No cursor. The choices sit in a band of exactly the shown slots: a
  longer list scrolls inside it a whole choice at a time, never into the balloon's curved top and bottom.
- **On / off** (`hz_switch`): a switch at the control's right, 60 × 32 px: a pill track, the button's teal
  `rgb(13, 198, 184)` when on and `kHzDim` when off, a `kHzStrip` knob 3 px in, sliding across (eased like hover).
  A click or A flips it, left / right set it.
- **A number** (`hz_slider`): a 10 px track, teal up to the value and `kHzDim` after, a 26 px knob (`kHzStrip` in a
  3 px teal ring) on it, the value at the control's right in the page's text. Dragging or a click sets it, left /
  right step it.
- **A text field, a small list**: ImGui's, in the screen's colours (fields `kHzStrip`), a `kHzTabSel` edge under
  keyboard or controller focus.
- **A button** (`hz_button_face`, the game's LCmnDialogBtn): straight top and bottom between superellipse ends 0.92 ×
  the height wide and half of it tall (exponent 2.4). Colours from its materials, linear in the layout, shown as sRGB:
  - Normal: the face `rgb(13, 198, 184)` at 95 % of the button's size, text `rgb(222, 255, 245)`.
  - Selected (hovered, focused or pressed): the whole size; a `rgb(77, 226, 214)` rim, 6.5 % of the height, round a
    window of diagonal stripes 42.7 px apart, rising to the right and drifting right at 2 periods a second; window and
    stripes pulse darker and back over 1 s.
  - Disabled: `rgb(204, 198, 187)`, text `rgb(143, 141, 136)`.
  - A destructive one: the same colours with the hue turned halfway round, teal's opposite red: face
    `rgb(198, 13, 27)`.

  - The launcher's other buttons: a beige `rgb(229, 230, 204)` face, text `kHzText`.

  Every button is one: the launcher's `button`, F1's `theme_button` (red when `danger`).

**Sub-heading** (`hz_subheading`): a group inside a section (Players, Backups, the amiibo figure): `kHzTabSel` at the
page's text size, 6 px of space above, no dashes. **A list's line** (`list_line`): its text at the left, a dimmed
note after it, a button at the right, the text centred on it.

**Section heading** (`section`; the launcher's `heading` / `section_line`): 14 px of space, the heading 26.7 px in, then
dashes. A page that gathers what used to be several (Game: its settings, then Saves and amiibo; Online: its servers,
Local Play, then Discord's Rich Presence) starts with a heading of its own name and separates the rest with headings;
so do Controls and About. In the launcher a heading has 26 px of space, none at the page's top,
and can hold a short text or a button at its right, over the dashes: Rustendo Online the sign-in or the account, a
save's page the last save (on a phone its Backups heading), Launcher the version. A text that doesn't fit goes under the dashes. **A folding heading** (`hz_fold_heading`: one per mod on F1's Mods page, the mod's name; a mod window's
`overlay.section`): the same,
with a filled triangle before the name, as tall as its capitals, pointing down while open and right while folded; a
click or A flips it, and it lights as a row does. Folded stays folded for the session.

## The footer

Its centre 33.3 px above the card's inner bottom.

- **Key guides** (`hz_key_guide`), from the right edge 26.7 px in, 6 px apart: what A does (the word after "A" in
  `nav.hint`), Back (B), Quit game (the controller's minus: −, View or Share; no key on the keyboard); on a phone
  without a controller only Back and Quit, without key marks, and Restart now while a restart waits. B with a
  choice's list open closes only the list; on the Online page's Friends and Fix Save Linked Account views, B and Back
  go back to the page.
- A guide: a `kHzHeader` pill 42 px tall; the key's mark 9 px from its left (a `kHzStrip` disc 30 px wide with the key
  in `kHzHeader`, or a key cap as wide as a longer name); the label 20 px after the mark in `kHzStrip`, 12 px before
  the pill's end. A guide without a key has 18 px either side of its label.
- **The explanation** at the left, 26.7 px in, `kHzSubtext`, wrapped before the guides: the hovered or focused row's,
  else a notice (in `kHzTabSel`), else nothing (a setting waiting for a restart says so on its own row). Two lines fit; a longer one gets
  smaller until it fits them, down to 20 px, and past that grows up while the page ends above it.
- **The launcher's**: the same, Back only where B leads somewhere (not on Home, nor on the first page before a game
  folder is known; "Stop" while a setup or preparation runs), Quit closes the launcher (asking only while one runs), 20 px apart from the others.
  The key names from the first pad's kind (PlayStation, Xbox, else Nintendo's), the keyboard's without one. Inside a
  popup, over the footer, a row's explanation stays under its name.

## Popups

A `kHzPage` window with `kHzDash` edges over the screen dimmed by `rgb(20, 40, 60, 110)`, text `kHzText`, buttons at
the bottom (Yes on a quit question red, No teal). Escape or the controller's B closes it.

## Motion

| What | How |
|---|---|
| Hover | Eased toward 1 or 0 at 18 per second (about 0.1 s), per item (`theme_hover`) |
| The screen opening in the game | The card slides 18 px up into place, decelerating (cubic) |

## Interaction

- **The pointing hand cursor** over everything clickable; never over plain text.
- **Focus** shows only for the keyboard or a controller. **One thing lit**: while a keyboard or controller drives
  (`hz_nav_driving`, ImGui's rule until the mouse moves or clicks), the focused row or choice, not the hovered one;
  else the one under the pointer. Moves of our own end with `ImGui::SetNavCursorVisibleAfterMove()`.
- **Controllers**: up / down move through the page's items in reading order, down from the last reaches Quit;
  left / right (d-pad or stick) move to an item beside the focused one in the same row, else change the value
  (`hz_value_step`); A activates; B or Escape closes the screen (or the popup on top, or the Online page's view); L / R change the tab.

## Layout

- Sizes are design pixels × `theme_scale` (1280 × 720 base; the shorter side decides; a portrait window is laid out on
  its width).
- Below a column width of 560 px a row's control goes under its name.
- A page starts at the top of its area; a short one is not centred.
- The wordmark gives way to the tabs; the capsules to the header's height.

## In code

`runtime/src/ui/theme.h`:

| | |
|---|---|
| `kHz*` | Colours |
| `ThemeFonts::large`, `ThemeFonts::wordmark` | The rows' size of the text face, the wordmark's letters |
| `hz_card` | The card, its rim, header band and capsules |
| `hz_tabs`, `hz_tabs_width` | The page tabs with L / R |
| `hz_wordmark` | "Horizons" |
| `hz_focus_bar`, `hz_dashes` | The focused row, the dashes under headings |
| `hz_value` | A row's value with its chevrons |
| `hz_choice_list` | A value's list: the choice balloon |
| `hz_switch`, `hz_slider` | On / off, a number (an int, or any value in steps with its own text) |
| `hz_subheading` | A group's title inside a section |
| `hz_fold_heading` | A section heading that folds what is under it |
| `theme_apply_style` | ImGui's own widgets and windows (fields, the mods' windows) in the `kHz*` colours |
| `hz_value_step`, `hz_nav_driving` | Left / right on a value; whether the focused item is the lit one |
| `hz_button_face` | A button's face in its state; returns the text colour |
| `hz_icon` | The solid page icons |
| `hz_key_guide`, `hz_key_guide_width` | The footer's key guides |
| `theme_hover`, `theme_nav_focused`, `theme_button`, `theme_icon` | States, buttons and line icons (shared) |

The F1 screen's rows, values and pages are in `runtime/src/ui/settings.cpp`; the launcher's rows (`setting_line`,
`choice_value`, `on_off_row`, `choice_row`, `button_row`), buttons and marks, for every page and popup, in
`launcher/rows.cpp`, its header (`card_header`) and `field_row` in `launcher/pages.cpp`; the mods' windows (`overlay.*`) in
`runtime/src/ui/ui.cpp`. A part used in more than one place moves to `theme.h`.

## Checklist for a new screen or control

- [ ] Only `kHz*` colours (and the derived ones above); text `kHzText`, explanations `kHzSubtext`.
- [ ] Nunito at the sizes above, Fredoka only for the wordmark and About's title; every string translated.
- [ ] Inside `hz_card`; tabs from `hz_tabs` with solid `hz_icon` icons; no game files.
- [ ] One centred column of catalogue rows, dashes only under headings; the focus bar on the hovered or focused row;
      its explanation in the footer; values centred on their row.
- [ ] Values as text with chevrons; buttons `hz_button_face`.
- [ ] Key guides for what the buttons do, with the player's own key names, each also clickable.
- [ ] Works with a controller (reading order, A, B, L / R) and closes with Escape / B.
- [ ] Fits at 1280 × 720 and in portrait.
