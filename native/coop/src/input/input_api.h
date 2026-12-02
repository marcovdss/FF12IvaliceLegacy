// Device APIs as plain data, so live, recorded and scripted devices run the same code.
#pragma once

#include <stdint.h>

#include "ilc/seat_input.h"

namespace ilc::input {

inline constexpr uint32_t XINPUT_OK = 0;                     // ERROR_SUCCESS
inline constexpr uint32_t XINPUT_NOT_CONNECTED = 1167;       // ERROR_DEVICE_NOT_CONNECTED
inline constexpr uint32_t SDL_PATH_MAX = 260;
inline constexpr uint32_t SDL_NAME_MAX = 128;

struct xinput_reading {
    uint32_t packet;
    ilc_xinput_gamepad pad;
};

class xinput_api {
public:
    // User index 0..3; returns the Win32 result code.
    virtual uint32_t get_state(uint32_t slot, xinput_reading* out) = 0;

protected:
    ~xinput_api() = default;
};

// SDL_GameControllerButton/Axis numbering.
enum sdl_button : uint32_t {
    SDLB_A = 0, SDLB_B, SDLB_X, SDLB_Y, SDLB_BACK, SDLB_GUIDE, SDLB_START, SDLB_LEFTSTICK, SDLB_RIGHTSTICK,
    SDLB_LEFTSHOULDER, SDLB_RIGHTSHOULDER, SDLB_DPAD_UP, SDLB_DPAD_DOWN, SDLB_DPAD_LEFT, SDLB_DPAD_RIGHT,
    SDLB_COUNT_USED,
};
enum sdl_axis : uint32_t {
    SDLA_LEFTX = 0, SDLA_LEFTY, SDLA_RIGHTX, SDLA_RIGHTY, SDLA_TRIGGERLEFT, SDLA_TRIGGERRIGHT, SDLA_COUNT,
};

struct sdl_device_info {
    int32_t instance_id;
    uint8_t guid[16];
    uint8_t is_controller;      // SDL has a game controller mapping for it
    uint8_t reserved[3];
    char path[SDL_PATH_MAX];    // OS device path, "" when SDL has none
    char name[SDL_NAME_MAX];    // external text: sanitized before use
};

struct sdl_reading {
    uint32_t buttons;           // bit n = sdl_button n
    int16_t axes[SDLA_COUNT];   // raw: sticks -32768..32767 (y down positive), triggers 0..32767
};

class sdl_api {
public:
    virtual bool pump() = 0;                                         // false: the global update failed
    virtual int32_t count() = 0;                                     // < 0 failure
    virtual bool device_info(int32_t index, sdl_device_info* out) = 0;  // before opening; false = unreadable
    virtual uint64_t open(int32_t index) = 0;                        // 0 = failed
    virtual bool handle_info(uint64_t handle, sdl_device_info* out) = 0;  // what was actually opened
    virtual bool attached(uint64_t handle) = 0;
    virtual bool read(uint64_t handle, sdl_reading* out) = 0;        // false = this controller's read failed
    virtual void close(uint64_t handle) = 0;

protected:
    ~sdl_api() = default;
};

}
