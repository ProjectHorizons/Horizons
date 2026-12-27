// The launcher's pages and how they nest: where Back leads, and which header tab a page belongs to.
#pragma once

#include "touch.h"

namespace launcher {

enum class Page {
    Welcome, Files, Install, Build, Home, Game, Video, Audio, Controls, Online, Credits, Prepare, Preparing,
    Mods, ModOne, Saves, SaveOne, SaveImport, Backups, AddOns, SettingsList, GameFiles, Report, Count
};

// The page `p` was opened from; itself at the top. The setup's steps are not here: their Back depends on what runs.
// The phone's tabs are Home, Mods, Saves and Settings: the settings' pages open from a list there.
constexpr Page parent_of(Page p, bool phone = kPhone) {
    if (phone) switch (p) {
        case Page::Mods: case Page::Saves: return p;
        case Page::Game: case Page::Video: case Page::Audio: case Page::Controls: case Page::Online: case Page::Credits:
        case Page::GameFiles: case Page::Report: return Page::SettingsList;
        case Page::AddOns: return Page::GameFiles;
        default: break;
    }
    switch (p) {
        case Page::Mods: case Page::Saves: case Page::AddOns: case Page::Report: return Page::Home;
        case Page::ModOne: return Page::Mods;
        case Page::SaveOne: case Page::SaveImport: return Page::Saves;
        case Page::Backups: return Page::SaveOne;
        default: return p;
    }
}

constexpr bool within(Page p, Page ancestor) {
    while (p != ancestor && parent_of(p) != p) p = parent_of(p);
    return p == ancestor;
}

constexpr Page tab_of(Page p, bool phone = kPhone) {
    while (parent_of(p, phone) != p) p = parent_of(p, phone);
    return p;
}

}  // namespace launcher
