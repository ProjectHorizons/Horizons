// The SDL3 half of the Windows, Linux, macOS and iOS hosts (platform_sdl.cpp): the window and its Vulkan surface, input,
// audio, the settings screen's hooks and the main thread's event loop.
#pragma once

union SDL_Event;

namespace nx::plat {

struct PadState;

bool sdl_start();  // on the main thread, before the game's thread starts: SDL_Init, the main thread
// The game on a thread of its own (on_game_thread runs there first) and the main thread's event loop, for the rest of
// the process. Returns, with main()'s exit code, only when the game cannot be loaded.
int sdl_run_game(void (*on_game_thread)() = nullptr);
void* sdl_native_window();          // the window's HWND once it exists, null before; from any thread
void display_changed();             // display_generation() changes: the window's display is another, or in another mode
void window_in_background();        // as if minimised, before the event loop comes to the event (iOS)

#if NX_IOS
void ios_touch_event(const SDL_Event& e);  // platform_ios_touch.cpp
void ios_touch_pad(PadState& p);
#endif

}  // namespace nx::plat
