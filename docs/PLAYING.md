# Playing and settings

## Playing

From a build of the repository: `tools/acnh_linux.sh [quality|balanced|intel|lightest]` or
`tools/acnh_mac.sh [quality|balanced|performance]`. The light presets render at 720p and turn the CPU-heavy audio
reverb off.

Open the settings screen with **F1** (controller: **Minus + Plus**). Changes go to `config.ini` in the data folder,
which can be edited by hand; environment variables override it.

| `config.ini` key | Values | Variable |
|---|---|---|
| `game.language` | `auto`, `en-US`, `en-GB`, `es`, `es-419`, `fr`, `fr-CA`, `de`, `it`, `nl`, `ru`, `ja`, `ko`, `zh-CN`, `zh-TW`, `pt-BR` | `NX_LANGUAGE` |
| `game.mods` | Comma-separated mod names | `NX_MODS` |
| `video.preset` | `custom`, `quality`, `balanced`, `low` | |
| `video.fullscreen` | `0`, `1` (F11 or Alt+Enter toggles it) | `NX_FULLSCREEN` |
| `video.mode` | `docked` (1080p), `handheld` (720p) | `NX_HANDHELD` |
| `video.resolution` | `native`, `360` to `2160`, `window` | `NX_RENDER_HEIGHT` |
| `video.upscaler` | `linear`, `fsr` | `NX_FSR` |
| `video.antialiasing` | `off`, `fxaa`, `smaa`, `ssaa15`, `ssaa2` | `NX_AA` |
| `video.shadows` | `on`, `low`, `off` | `NX_SHADOWS` |
| `video.aspect` | `16:9`, `auto`, `16:10`, `4:3`, `21:9`, `32:9`, any `W:H` | `NX_ULTRAWIDE` |
| `video.gpu` | `auto`, `discrete`, `integrated` | `NX_GPU` |
| `video.frame_rate` | `30`, `60` (60 needs a folder prepared with *Native 60 FPS*) | `NX_PRESENT_INTERVAL` |
| `video.frame_gen` | `off`, `builtin`, `lsfg` | `NX_FRAMEGEN` |
| `audio.reverb` | `0`, `1` | `NX_AUDIO_REVERB` |
| `input.layout` | `console`, `xbox` | |
| `input.key.<action>` | An SDL key name | |
| `discord.join` | `private`, `invite`, `public` | |
| `online.auto_open` | `0`, `1` | |
| `online.show_dodo` | `0`, `1` | |

Default keyboard: left stick W A S D, camera I J K L, D-pad arrows, A / B Space / Left Shift, X / Y X / F, L / R Q / E,
ZL / ZR Z / C, Plus / Minus Enter / Escape. A letter, digit or Space set to a button has to be held a moment, so that
typing a name presses no buttons.

## Joining from Discord

With Rich Presence on, while your gate is open to anyone with the Dodo Code, your Discord profile shows your island
as a party. **Who can join** (Settings > Online, under Discord) decides who gets a Join button: nobody (Private, the
default), friends you invite (Invite only) or your friends (Public). A friend who clicks Join flies to your island
straight away: from their island once nothing else is going on (outdoors, no menu or talk open), or from the title
screen with Continue, without loading their own island first. If their game is closed, Discord starts it through the
launcher. Both of you need the same online service (Rustendo, or the same custom Rustendo server) and to be
signed in; otherwise the game says why.

**Open my island automatically** (Settings > Online) opens your gate to anyone with the Dodo Code once your island has
loaded, once per start of the game, as Orville would. **Show my Dodo Code** shows the code in the top right corner
while your gate is open to anyone with it.
