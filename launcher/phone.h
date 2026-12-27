// The phone's frame around the launcher's pages: the header or the page's name, the four tabs, a note over them.
#pragma once

#include "ui/theme.h"

namespace launcher {

bool phone_upright();
// Under the page, first: the backgrounds. Returns the page's rectangle, clear of the header, the tabs, the camera and
// the keyboard.
nx::ui::HzRect phone_frame(bool tabs);
void phone_title(const char* title);  // the open page's name: in the header, or where the page starts beside the tabs
void phone_scroll();                  // at the page's end: a finger scrolls it, and a field being typed in stays in sight
void phone_over(bool tabs);           // over the page, last

}  // namespace launcher
