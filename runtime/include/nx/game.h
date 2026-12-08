// What the runtime asks of ACNH, which acnh/game.cpp answers; everything that only makes sense for the game lives in
// acnh/.
#pragma once

#include <cstdint>

namespace nx::game {

struct Info {
    const char* id;               // lowercase: CMake target, library, executable, log tag
    const char* title;            // for the player: window title, Android data folder
    uint64_t program_id;          // svcGetInfo(ProgramId)
};
extern const Info kInfo;

// After the modules' static constructors, right before nnMain: patch globals, add virtual files.
void after_init();

}  // namespace nx::game
