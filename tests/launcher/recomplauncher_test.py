#!/usr/bin/env python3
"""recomplauncher.json against the code it names: what RecompLauncher runs, writes, and copies (also to its cloud).

usage: recomplauncher_test.py <repository>"""
import json
import os
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
failed = 0


def check(ok, what):
    global failed
    if not ok:
        failed += 1
        print("FAIL", what)


def text(path):
    with open(os.path.join(ROOT, path), encoding="utf-8") as f:
        return f.read()


m = json.loads(text("recomplauncher.json"))
check(m["format"] == 1 and "game" not in m, "format 1, the copy in inputs")
check(m["repo"] == "ProjectHorizons/Horizons" and "/repos/ProjectHorizons/Horizons/" in text("launcher/desktop.cpp"), "repo")

# The player's own copy as acnh_prepare reads it (archive.cpp, inputs.h): a .nup or .nx first, an XCI or NSP with the
# update's NSP and the keys (asked for only then), or an extracted folder. Each pick its own argument, one only
# when there is no such pick: no keys kept for every game, no files fetched.
game, update, dlc, prod, title = m["inputs"]
check([i["id"] for i in m["inputs"]] == ["game", "update", "dlc", "prod", "title"], "inputs")
check(game["formats"] == [{"type": "file", "extensions": ["nup", "nx"]},
                          {"type": "file", "extensions": ["xci", "nsp"], "requires": ["update", "prod", "title"]},
                          {"type": "folder"}], "game: .nup and .nx, XCI and NSP with keys, a folder")
check('ends(".nx") || ends(".nup")' in text("prepare/io/archive.cpp"), "acnh_prepare reads .nx and .nup")
check(update["role"] == "update" and update["formats"] == [{"type": "file", "extensions": ["nsp"]}], "update: an NSP")
check(dlc["formats"] == [{"type": "folder"}, {"type": "file", "extensions": ["nsp"], "requires": ["prod", "title"]}],
      "dlc: a folder, or an NSP with keys")
check(all(k["role"] == "key" and k["formats"] == [{"type": "file", "extensions": ["keys"]}] for k in (prod, title)) and
      title.get("optional") and not prod.get("optional"), "keys: prod.keys, and title.keys when there is no ticket")
for i in m["inputs"]:
    check("shared" not in i, f"input {i['id']}: picked for this game")
# nup_build_id would refuse an .nx; the program id (game.cpp kInfo) is read from every copy that has it.
check(game["check"] == {"ids": ["01006F8002326000"]} and "0x01006F8002326000ull" in text("acnh/game.cpp"), "check")

# RecompLauncher copies what is in "saves" and "config", to the player's account too: the saves and the player's
# identity, never the folder that holds the Rustendo account's tokens. Their order stays the same from one
# release to the next (its copies are restored by position): only add at the end.
saves = ["{data}/game/user/" + s for s in ("device_save", "device_save.size", "profiles", "save")]
saves.append("{data}/game/users.txt")
# players 2 to 8 (users.cpp user_create, user_save_dir): one folder each, and "*" names files only there
users = text("runtime/src/core/users.cpp")
first = re.search(r"kFirstLo = 0x([0-9A-F]+)ull, kFirstHi = 0x([0-9A-F]+)ull", users)
count = int(re.search(r"kMaxUsers = (\d+)", text("runtime/src/core/users.h")).group(1))
check('"save_" + hex_uid(lo, hi)' in users and '"%016llx%016llx"' in users and int(first.group(1), 16) == 1, "players")
saves += [f"{{data}}/game/user/save_{int(first.group(2), 16):016x}{k:016x}" for k in range(2, count + 1)]
check(m["saves"] == saves, "saves")
secret = text("runtime/src/net/rustendo.cpp") + users
check('"rustendo_network_account.json"' in secret and '"users.txt"' in secret,
      "where the account and the players are kept")
check([c["file"] for c in m["config"]] == [[{"path": "{data}/game/config.ini"}]], "config: config.ini alone")
check(not any(m.get(k) for k in ("mods", "looks")), "nothing that replaces files")
# The mods folder (mod_manager.cpp mods_root: the data root's mods/), opened, never cleared.
check("u8_path(data_root) / \"mods\"" in text("runtime/src/mods/mod_manager.cpp") and
      m["folders"]["mods"] == [{"path": "{data}/game/mods"}], "folders: mods")
check(m["actions"] == [{"id": "mods", "label": "Open Mods Folder", "open": "mods"}], "actions: open the mods folder")

# The programs, in every package, with the file beside them; the arguments the programs take.
packages = {p: text(f"tools/release/package_release_{p}.sh") for p in ("linux", "win", "mac")}
for name, sh in packages.items():
    check('cp recomplauncher.json "$R/recomplauncher.json"' in sh, f"package {name}: recomplauncher.json")
# Play opens the launcher (rebuilds, mods, saves), which starts the game from RecompLauncher's folder.
for part, program in (("start", "Project Horizons Launcher"), ("prepare", "acnh_prepare")):
    check(m[part]["program"] == [program + ".exe", program, "ProjectHorizons.app/Contents/MacOS/" + program], part)
    check(f'"$R/{program}.exe"' in packages["win"] and f'"$R/{program}"' in packages["linux"], f"{part}: packaged")
    check(f'"$M/{program}"' in packages["mac"], f"{part}: in the app")
# The folder as NX_DATA_ROOT, which the launcher takes when RECOMPLAUNCHER=1 (pages_init) and hands to the player.
check(m["start"] == {"program": m["start"]["program"],
                     "env": {"RECOMPLAUNCHER": "1", "NX_DATA_ROOT": "{data}/game", "NX_LOG": "{data}/game/nx_play.log"}},
      "start: the folder")
pages = text("launcher/pages.cpp")
check('SDL_getenv("NX_DATA_ROOT"); updated_elsewhere()' in pages and 'getenv("RECOMPLAUNCHER")' in text("launcher/desktop.cpp"),
      "the launcher plays RecompLauncher's folder")
check('"NX_DATA_ROOT", b.data.c_str()' in text("launcher/pipeline.cpp"), "the launcher passes the folder on")
check('getenv("NX_DATA_ROOT")' in text("runtime/src/platform/platform_sdl.cpp"), "the player reads NX_DATA_ROOT")
for system in ("linux", "mac", "win"):
    check(any(f"platform_{system}.cpp" in line and "platform_sdl.cpp" in line for line in text("CMakeLists.txt").splitlines()),
          f"{system}'s player has platform_sdl.cpp")
check(m["prepare"]["args"] == ["{input:game}", "--update={input:update}", "--dlc={input:dlc}", "--prod-keys={input:prod}",
                               "--title-keys={input:title}", "--out", "{data}/game", "--progress"], "prepare")
check(m["prepare"]["keeps_copy"] and m["folders"]["game"] == [{"path": "{data}/game"}], "prepared again from itself")
check(m["prepare"]["done"] == ["{data}/game/game.ini", "{data}/game/.import/complete"], "prepare: done")
cli = text("prepare/prepare_cli.cpp")
for arg in ('"--out"', '"--progress"', '"--dlc", "--update", "--prod-keys", "--title-keys"}'):
    check(arg in cli, f"acnh_prepare takes {arg}")

# Each setting's key and values are the game's own.
ui = text("runtime/src/ui/settings_catalog.cpp")  # the settings F1 and the launcher show
config = text("runtime/src/core/config.cpp")
platform = text("runtime/src/platform/platform.h")
desktop = re.findall(r'kDefaultResolution = "(\w+)"', platform)[-1]
own = {"video.resolution": desktop, "video.fullscreen": "0", "video.show_fps": "0",
       "video.vsync": "1" if re.search(r'toggle\("video\.vsync", [^)]*, true\)', ui) else "0"}
check('get("video.fullscreen", "0")' in ui and "bool val = false;" in config, "the game's own defaults")
for s in m["settings"]:
    keys = {k for c in s["choices"] for k in c["set"]}
    check(len(keys) == 1, f"setting {s['id']}: one key")
    key = keys.pop()
    if key == "launcher/quick_play":  # the launcher's, read from the game folder's config.ini (pages_init)
        on_here = 'g_game_ini.get("launcher.quick_play", updated_elsewhere() ? "1" : "0")' in pages
        check(on_here and s["defaults"] == {key: "1"} and sorted(c["set"][key] for c in s["choices"]) == ["0", "1"],
              "quick play: on by default here, on or off")
        continue
    dotted = key.replace("/", ".")
    values = [c["set"][key] for c in s["choices"]]
    # RecompLauncher shows the first choice when a setting says no default
    shown = s.get("defaults", {key: values[0]}).get(key)
    # choice(key, label, desc, fallback, ...)
    plain = re.search(rf'choice\("{re.escape(dotted)}", "[^"]*", (?:nullptr|"[^"]*"), "([^"]*)"', ui)
    expected = own.get(dotted, plain.group(1) if plain else None)
    check(shown == expected and shown in values, f"setting {s['id']}: shows {shown}, the game's default is {expected}")
    if f'toggle("{dotted}"' in ui:
        check(sorted(values) == ["0", "1"], f"setting {s['id']}: on or off")
        continue
    if dotted == "video.fullscreen":
        check(sorted(values) == ["0", "1"] and f'"{dotted}"' in text("runtime/src/core/config.cpp"), "fullscreen")
        continue
    at = ui.find(f'choice("{dotted}"')
    check(at >= 0, f"setting {s['id']}: {dotted} is a setting")
    # the setting's own entry: its choices end its lambda ("})," in a list, "}));" in a push_back)
    near = ui[at:min(e for e in (ui.find("}),", at), ui.find("}))", at)) if e >= 0)]
    if dotted == "video.antialiasing":  # FXAA and SMAA: the anti-aliasing choice writes them (aa_changes)
        near += ui[ui.find("Choices aa_methods("):ui.find("std::string console_text(")]
    for v in values:
        check(f'"{v}"' in near, f"setting {s['id']}: {dotted} takes {v}")

print("recomplauncher.json:", "failed" if failed else "ok")
sys.exit(1 if failed else 0)
