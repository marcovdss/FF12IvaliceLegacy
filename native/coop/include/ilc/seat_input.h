// Per-seat input frames: flat, little-endian, pointer-free, so a transport can send them as bytes.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

// Bit (code - 1) in the masks, element (code - 1) in strength[].
inline constexpr uint32_t ILC_PAD_CONTROL_COUNT = 24;
static_assert(ILC_ENUM_COUNT(ILC_PAD_CONTROLS) == ILC_PAD_CONTROL_COUNT, "pad control count");

inline constexpr uint32_t ilc_pad_bit(ilc_pad_control code)
{
    return 1u << (static_cast<uint32_t>(code) - 1u);
}

// 12 bytes. Button bits are XInput's: DPAD_UP 0x0001 ... Y 0x8000.
struct ilc_xinput_gamepad {
    uint16_t buttons;
    uint8_t lt;  // 0..255
    uint8_t rt;
    int16_t lx;
    int16_t ly;
    int16_t rx;
    int16_t ry;
};
static_assert(sizeof(ilc_xinput_gamepad) == 12, "ilc_xinput_gamepad");

enum ilc_frame_source : uint8_t {
    ILC_FRAME_SOURCE_NONE = 0,
    ILC_FRAME_SOURCE_XINPUT = 1,
    ILC_FRAME_SOURCE_SDL = 2,
    ILC_FRAME_SOURCE_REMOTE = 3,  // reserved for a transport
};

enum ilc_frame_flag : uint8_t {
    ILC_FRAMEF_CONNECTED = 0x01,  // clear = neutral frame
    ILC_FRAMEF_ASSIGNED = 0x02,   // configured device, possibly disconnected
    ILC_FRAMEF_BRIDGED = 0x04,    // a read failed; last good sample inside the 0.100 s grace
    ILC_FRAMEF_RESEEDED = 0x08,   // source changed; everything held was absorbed
    ILC_FRAMEF_VIA_ALIAS = 0x10,  // an alias of the configured device
};

struct ilc_seat_input_frame {
    uint32_t seq;                // monotonic per service run
    uint32_t source_generation;  // 0 = no source
    uint64_t time_us;
    uint8_t seat;                // 1..4
    uint8_t source;
    uint8_t xinput_slot;         // 0..3 when source is XINPUT, else 0xFF
    uint8_t flags;
    uint32_t held;               // strength >= 0.5
    uint32_t absorbed;           // already held when the source changed: no press
    uint32_t pressed;            // held now, not held last frame, not absorbed
    uint32_t released;           // held last frame, not now
    uint16_t strength[ILC_PAD_CONTROL_COUNT];  // 0..65535 = 0.0..1.0, sticks after the radial deadzone
    int16_t left_stick[2];       // up positive, after the radial deadzone, -32767..32767
    int16_t right_stick[2];
    ilc_xinput_gamepad pad;      // raw, no deadzone; zero when not connected
    uint8_t reserved[8];
};
static_assert(sizeof(ilc_seat_input_frame) == 112, "ilc_seat_input_frame");
static_assert(__builtin_offsetof(ilc_seat_input_frame, reserved) + 8 == sizeof(ilc_seat_input_frame),
              "ilc_seat_input_frame has no implicit padding");

// Logical actions after bindings, edges, repeat and hold absorption. Bit n is ilc_action n; strength[n] 0..65535.

enum ilc_prompt_device : uint8_t {
    ILC_PROMPT_NONE = 0,
    ILC_PROMPT_PAD = 1,       // last fresh press came from the seat's pad
    ILC_PROMPT_KEYBOARD = 2,  // last fresh press came from keyboard or mouse
};

enum ilc_action_flag : uint8_t {
    ILC_ACTF_PAD = 0x01,
    ILC_ACTF_KBM = 0x02,
    ILC_ACTF_FOCUSED = 0x04,     // game window in the foreground
    ILC_ACTF_SUPPRESSED = 0x08,  // pairing or capture owns this seat's input: all neutral
    ILC_ACTF_RESEEDED = 0x10,    // a discontinuity: everything held was absorbed
    ILC_ACTF_FAST = 0x20,
};

struct ilc_seat_action_frame {
    uint32_t seq;
    uint32_t source_generation;  // 0 = no pad
    uint64_t time_us;
    uint8_t seat;                // 1..4
    uint8_t prompt_device;
    uint8_t flags;
    uint8_t reserved0;
    uint32_t held;               // absorbed holds included
    uint32_t pressed;            // never from an absorbed hold
    uint32_t released;
    uint32_t repeated;           // held menu directions only; never on the press tick
    uint32_t absorbed;           // absorbed by a discontinuity: no edges until released
    uint16_t strength[ILC_ACTIONS];  // 0 while not held
};
static_assert(sizeof(ilc_seat_action_frame) == 80, "ilc_seat_action_frame");
static_assert(__builtin_offsetof(ilc_seat_action_frame, strength) + 2 * ILC_ACTIONS == sizeof(ilc_seat_action_frame),
              "ilc_seat_action_frame has no implicit padding");

namespace ilc {

// Seat 1..4; false until the service runs. Never blocks.
class seat_frame_source {
public:
    virtual bool latest(uint32_t seat, ilc_seat_input_frame* out) = 0;

protected:
    ~seat_frame_source() = default;
};

class seat_action_source {
public:
    virtual bool latest(uint32_t seat, ilc_seat_action_frame* out) = 0;

protected:
    ~seat_action_source() = default;
};

}
