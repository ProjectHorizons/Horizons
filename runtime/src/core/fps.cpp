// The update rate's state (nx/fps.h). The game's loop (acnh/fps.cpp) sets k and counts the updates.
#include <nx/fps.h>

#include "platform/platform.h"

namespace nx::fps {

namespace {
State g_own;
}  // namespace

NX_GAME_API State* g_state = &g_own;

}  // namespace nx::fps
