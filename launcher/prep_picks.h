// What the player picked for a preparation, kept in launcher.ini until it has finished: closing the launcher, or a
// computer that turns off, doesn't lose it.
#pragma once

#include "ini.h"

#include <string>
#include <vector>

namespace launcher {

struct PrepPicks {
    std::vector<std::string> inputs;    // the game's files: an extraction (one or two folders), one NX or NUP file, or NSP and XCI files
    std::vector<std::string> dlc;       // add-on content's RomFS folders (or NSP and XCI files)
    std::string out;                    // the game folder to write
    std::string prod_keys, title_keys;  // NSP and XCI files: the player's keys
    bool in_place = false;              // the extraction folder becomes the game folder (its RomFS stays loose there)
};

void save_picks(Ini& ini, const PrepPicks& p);
bool load_picks(const Ini& ini, PrepPicks& p);  // false: none kept
void clear_picks(Ini& ini);

}  // namespace launcher
