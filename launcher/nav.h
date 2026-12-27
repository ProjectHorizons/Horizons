// The launcher's pages and how they nest: where Back leads, and which header tab a page belongs to.
#pragma once

namespace launcher {

enum class Page {
    Welcome, Files, Install, Build, Home, Game, Video, Audio, Controls, Online, Credits, Prepare, Preparing, Source,
    Mods, ModOne, Saves, SaveOne, SaveImport, Backups, AddOns, Count
};

// The page `p` was opened from; itself at the top. The setup's steps are not here: their Back depends on what runs.
constexpr Page parent_of(Page p) {
    switch (p) {
        case Page::Mods: case Page::Saves: case Page::AddOns: return Page::Home;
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

constexpr Page tab_of(Page p) {
    while (parent_of(p) != p) p = parent_of(p);
    return p;
}

}  // namespace launcher
