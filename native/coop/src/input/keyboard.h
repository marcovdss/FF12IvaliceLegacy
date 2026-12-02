// Reads async key state of single virtual keys while the process owns the foreground; no hook, no raw input.
#pragma once

#include <stdint.h>

namespace ilc::input {

class keyboard_api {
public:
    virtual bool focused() = 0;          // this process owns the foreground window
    virtual bool down(uint8_t vk) = 0;   // 1/2 = left/right mouse button

protected:
    ~keyboard_api() = default;
};

// Safe to call from the service thread.
keyboard_api* live_keyboard();

}
