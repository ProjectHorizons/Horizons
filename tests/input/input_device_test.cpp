// The last input device rule (runtime/src/input/input_device.h). Exit code 0: every case passed.
#include <cstdio>

#include "check.h"
#include "input/input_device.h"

using nx::InputDevice;
using nx::LastDevice;

namespace {

constexpr uint64_t kA = 1, kB = 2;

}  // namespace

int main() {
    {
        LastDevice d;
        CHECK(d.update(0, false, false) == InputDevice::None);
        CHECK(d.update(0, false, true) == InputDevice::Keyboard);    // a key press
        CHECK(d.update(kA, false, true) == InputDevice::Pad);        // a new pad press wins over a held key
        CHECK(d.update(kA, false, false) == InputDevice::Pad);       // released key: no change
        CHECK(d.update(kA, false, true) == InputDevice::Keyboard);   // a held pad button does not take it back
        CHECK(d.update(kA | kB, false, true) == InputDevice::Pad);   // another pad button does
    }
    {
        LastDevice d;
        d.update(0, false, true);
        CHECK(d.update(0, false, false) == InputDevice::Keyboard);
        CHECK(d.update(0, true, false) == InputDevice::Pad);         // a stick out of its deadzone
        CHECK(d.update(0, true, true) == InputDevice::Keyboard);     // key pressed while the stick is held out
        CHECK(d.update(0, true, true) == InputDevice::Keyboard);     // the stick resting out never switches back
        CHECK(d.update(0, false, true) == InputDevice::Keyboard);
        CHECK(d.update(0, true, true) == InputDevice::Pad);          // it leaves the deadzone again
    }
    {
        LastDevice d;  // flicker: a stick hovering at the deadzone while typing
        d.update(0, false, true);
        int switches = 0;
        InputDevice last = d.device();
        for (int i = 0; i < 100; i++) {
            InputDevice now = d.update(0, false, true);
            switches += now != last;
            last = now;
        }
        CHECK(switches == 0);
    }
    std::printf(failures ? "%d failed\n" : "ok\n", failures);
    return failures ? 1 : 0;
}
