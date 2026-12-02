// Small per-seat pad copy for game-thread detours, which must not copy the multi-kilobyte snapshot. Readers never wait.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "ilc/seat_input.h"

namespace ilc::pads {

struct pad_view {
    uint32_t seq;          // 0 = never written
    uint32_t generation;   // source connection generation
    uint8_t source;
    uint8_t xinput_slot;   // 0..3 when source is XINPUT, else 0xFF
    uint8_t flags;
    uint8_t reserved;
    uint32_t act_held;
    ilc_xinput_gamepad pad;  // raw; zero when not connected
    uint8_t reserved2[4];
};
static_assert(sizeof(pad_view) == 32, "pad_view layout (host tests read it)");

// Writer: the input service thread, once per tick.
void record(const ilc_seat_input_frame* frames, const ilc_seat_action_frame* actions);
void reset();
// Any thread, wait-free; false if never written or torn.
bool read(uint32_t seat, pad_view* out);
void test_write(uint32_t seat, const pad_view& v);
void test_hold(uint32_t seat, bool odd);  // leave the sequence odd so reads fail

}
