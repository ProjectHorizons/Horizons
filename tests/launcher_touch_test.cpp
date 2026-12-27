// Where a page scrolls to so the field being typed in stays in sight (launcher/touch.h).
#include <cstdio>

#include "touch.h"

static int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x)))

int main() {
    using launcher::scroll_into_view;
    CHECK(scroll_into_view(120, 160, 100, 500) == 0);
    CHECK(scroll_into_view(480, 520, 100, 500) == 20);    // under the keyboard: its bottom meets the edge
    CHECK(scroll_into_view(80, 120, 100, 500) == -20);    // over the top
    CHECK(scroll_into_view(300, 800, 100, 500) == 200);   // taller than the space: its top is kept
    return failures != 0;
}
