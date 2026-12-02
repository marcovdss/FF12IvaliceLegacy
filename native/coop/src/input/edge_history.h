// The service ticks at 125 Hz and keeps HISTORY ticks (about 2 s); since() ORs every tick after the cursor, so each
// consumer sees a press exactly once. A fresh cursor seeds at the newest tick with no edges. One writer; readers wait-free.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "ilc/seat_input.h"

namespace ilc::edges {

constexpr uint32_t HISTORY = 256;  // power of two
constexpr uint32_t SEATS = ILC_SEATS;

struct edge_cursor {
    uint32_t run;      // 0 = never used
    uint32_t seq[SEATS];  // last tick consumed, per seat
};

struct edge_delta {
    uint32_t from_seq;       // 0 when none
    uint32_t to_seq;         // = the cursor afterwards
    uint32_t ticks;
    uint32_t pad_pressed;
    uint32_t pad_released;
    uint32_t pad_held;       // newest tick
    uint32_t act_pressed;
    uint32_t act_released;
    uint32_t act_repeated;
    uint32_t act_held;       // newest tick
    uint8_t overrun;         // more than HISTORY ticks behind
    uint8_t reseeded;        // first use or a new service run: no edges
    uint8_t reserved[2];
};
static_assert(sizeof(edge_delta) == 44, "edge_delta layout (host tests read it)");

void reset(uint32_t run);  // run != 0
// SEATS seat frames and action frames about to be published.
void record(uint32_t seq, const ilc_seat_input_frame* frames, const ilc_seat_action_frame* actions);

// Any thread. False before the first record or for a bad seat; the cursor is unchanged.
bool since(edge_cursor& cursor, uint32_t seat, edge_delta* out);
uint32_t newest_seq();
uint32_t current_run();

void test_reset();

}
