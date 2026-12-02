// Opened on the input service thread only. xinput1_4.dll, hid.dll and cfgmgr32.dll load by full System32 path first,
// so SDL's base-name LoadLibrary calls never pick up a file in the game folder.
#pragma once

#include <stdint.h>

#include "input/input_api.h"

namespace ilc::input {

struct live_backends {
    xinput_api* xinput;  // null if XInput 1.4 did not load
    sdl_api* sdl;        // null if SDL did not initialize
};

live_backends live_open(uint32_t* issues);
void live_close();

}
