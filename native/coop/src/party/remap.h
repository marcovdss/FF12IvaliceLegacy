// The game applies a new leader at the end of the frame, so the game thread publishes a remap in the same callback:
// each guest that changed hands steers its new body (standing still) until the co-op thread catches up. Retired once
// the session adopted the change, after REMAP_MAX_MS, or at an epoch change. Game-thread writer; readers never wait.
#pragma once

#include <stdint.h>

#include "movement/planner.h"
#include "patch/detour.h"

namespace ilc::party {

constexpr uint64_t REMAP_MAX_MS = 250;  // never confirmed: retired after this

struct remap_record {
    patch::record_head head;             // epoch and generation at the change
    uint32_t seq;                        // non-zero, grows with every publication
    uint32_t mask;                       // bit k: steering slot k is replaced by slot[k]
    uint64_t published_ms;
    movement::steer_entry slot[movement::SLOTS];
};
static_assert(sizeof(remap_record) == 32 + 48 * movement::SLOTS, "remap_record layout (host tests read it)");
static_assert(sizeof(remap_record) <= 256, "copied at mid-function detour sites (inline copy limit: movement/planner.h)");

// Game thread. Entries without ENTRY_ACTIVE steer nothing. seq matches the session adoption.
void remap_publish(uint32_t seq, uint32_t epoch, uint64_t generation, uint32_t mask,
                   const movement::steer_entry* slots, uint64_t now_ms);

// Any game thread, wait-free.
bool remap_pending();
// False when nothing applies. Any other slot naming a remapped actor stops steering (one member, one seat).
bool remap_apply(movement::steer_record& r);

// Co-op thread.
bool remap_read(remap_record* out);
void remap_retire(uint32_t seq);
uint32_t remap_retired();

void remap_test_reset();

}
