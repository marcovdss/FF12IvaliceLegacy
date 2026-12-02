// Pure. Keyboard and mouse bindings count only for the kbm_seat in the foreground; a guest without the keyboard still
// reads the KEY bindings of its own TOGGLE_CONTROL. A control held at a discontinuity makes no edge until re-pressed.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "ilc/seat_input.h"
#include "input/input_core.h"

namespace ilc::input {

inline constexpr uint64_t REPEAT_FIRST_US = 250000;  // 0.250 s
inline constexpr uint64_t REPEAT_NEXT_US = 100000;   // 0.100 s
inline constexpr uint64_t FAST_FIRST_US = 100000;    // 0.100 s
inline constexpr uint64_t FAST_NEXT_US = 35000;      // 0.035 s
inline constexpr uint32_t ALL_ACTIONS = (1u << ILC_ACTIONS) - 1u;
inline constexpr uint32_t REPEAT_ACTIONS = (1u << ILC_ACTION_MENU_UP) | (1u << ILC_ACTION_MENU_DOWN) |
                                           (1u << ILC_ACTION_MENU_LEFT) | (1u << ILC_ACTION_MENU_RIGHT);
inline constexpr uint32_t DECIDE_ACTIONS = (1u << ILC_ACTION_CONFIRM) | (1u << ILC_ACTION_CANCEL);

// Bit (vk & 31) of down[vk >> 5]. VK 1 and 2 are the left and right mouse buttons.
struct key_state {
    uint32_t down[8];
};

inline bool key_is_down(const key_state& k, uint32_t vk)
{
    return vk < 256 && (k.down[vk >> 5] & (1u << (vk & 31u))) != 0;
}

inline void key_set(key_state& k, uint32_t vk)
{
    if (vk < 256) {
        k.down[vk >> 5] |= 1u << (vk & 31u);
    }
}

struct action_inputs {
    const config* cfg;                    // bindings, kbm_seat
    const ilc_seat_input_frame* frames;   // [SEATS]
    key_state keys;                       // ignored while not focused
    uint8_t focused;
    uint8_t decide_swap;                  // the game confirms with Circle: pad A/B swap for CONFIRM/CANCEL
    uint8_t fast[SEATS];
    uint8_t suppress[SEATS];              // pairing/capture owns the seat: neutral frame
    uint8_t reseed[SEATS];                // explicit discontinuity this tick
    uint8_t hot_off;                      // a capture reads the whole keyboard: drop-in/out keys read released
};

struct seat_action_state {
    uint32_t prev_held;     // absorbed included
    uint32_t prev_edge;     // held by a part that may make edges
    uint32_t prev_pad;      // pad part only
    uint32_t prev_key;      // keyboard part only
    uint32_t pad_absorbed;  // bit per ilc_pad_control - 1
    key_state key_absorbed;
    uint8_t prompt_device;
    uint8_t suppressed;
    uint8_t fast;
    uint8_t reserved;
    uint64_t repeat_due_us[ILC_ACTIONS];
    uint8_t pulsed[ILC_ACTIONS];  // a repeat already came since the press
    uint8_t reserved2[1];
    ilc_binding bindings[ILC_SEAT_BINDINGS];  // the table the absorption state belongs to
};

struct action_layer {
    uint8_t started;
    uint8_t last_focused;
    uint8_t last_kbm;
    uint8_t last_swap;
    uint8_t last_hot_off;
    uint8_t reserved[3];
    seat_action_state seats[SEATS];
};

void actions_reset(action_layer& st);
void actions_step(action_layer& st, const action_inputs& in, uint64_t now_us, uint32_t seq,
                  ilc_seat_action_frame out[SEATS]);

// The kbm seat's keys and mouse buttons, and the other guests' drop-in/out keys.
void actions_wanted_keys(const config& cfg, key_state* out);

// Seat 0-based.
bool hot_seat(const config& cfg, uint32_t seat);
bool hot_binding(uint32_t action, const ilc_binding& b);

// After the decide swap.
ilc_binding effective_binding(const ilc_binding& b, uint32_t action, bool decide_swap);

}
