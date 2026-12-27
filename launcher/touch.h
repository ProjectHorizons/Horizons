// The phone's edges and its keyboard over the launcher's pages, in pixels.
#pragma once

namespace launcher {

#if defined(__ANDROID__) || defined(NX_LAUNCHER_PHONE)  // or its pages on a computer, to look at
inline constexpr bool kPhone = true;
#else
inline constexpr bool kPhone = false;
#endif

struct Insets {
    float top = 0, bottom = 0, left = 0, right = 0;  // status bar, gesture bar, camera
    float keyboard = 0;                              // from the bottom edge; 0 while it is away
};
Insets insets();

// How far to scroll so [item_top, item_bottom] shows in [top, bottom]; 0 when it does. One taller than that keeps its top.
inline float scroll_into_view(float item_top, float item_bottom, float top, float bottom) {
    if (item_top < top || item_bottom - item_top > bottom - top) return item_top - top;
    return item_bottom > bottom ? item_bottom - bottom : 0;
}

}  // namespace launcher
