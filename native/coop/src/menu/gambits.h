// Pure. Mirrors member record +0 bit 2; sounds on 0x12, off 0x13, none when refused.
#pragma once

#include <stdint.h>

namespace ilc::menu {

// Native toggle result codes, so logs read the same.
enum gambit_result : int32_t {
    GB_PENDING = 0,
    GB_APPLIED = 1,
    GB_STALE_SEQUENCE = 0x10,
    GB_STALE_IDENTITY = 0x11,     // handle does not resolve to this actor
    GB_STALE_PHYSICS = 0x12,
    GB_INVALID_MEMBER = 0x13,     // not a regular character
    GB_STALE_RECORD = 0x14,       // the actor's record is not the party block's record for the member
    GB_VERIFY_FAILED = 0x15,      // the setter ran but the query disagrees
    GB_BLOCKED_STATUS = 0x16,     // KO or Stone
    GB_BUSY = 0x20,               // model-side refusal
    GB_UNKNOWN = 0x21,            // state not read yet; model-side refusal
};

struct gambit_identity {
    uint32_t member;              // 0..5
    uint32_t handle;              // registry, slot, generation
    uint64_t actor;
    uint64_t physics;
    uint64_t record;              // actor +0x698
    uint64_t party_block;         // [0x2EBF190] when sampled
};
static_assert(sizeof(gambit_identity) == 40, "gambit_identity layout (host tests build it)");

struct gambit_state {
    uint8_t known;
    uint8_t enabled;
    uint8_t in_flight;
    uint8_t desired;
    int32_t last_result;
    uint32_t sound;               // 0, or the sound for the last completed toggle
    uint32_t requests;
    uint32_t applied;
    uint32_t refused;
};
static_assert(sizeof(gambit_state) == 24, "gambit_state layout");

// The game thread repeats it with live reads before the setter. GB_APPLIED = ok.
int32_t gambit_check_identity(const gambit_identity& id);

void gambit_observe(gambit_state* g, uint8_t record_state);
// GB_PENDING = queued; anything else is the refusal.
int32_t gambit_request(gambit_state* g, const gambit_identity& id, uint32_t status);
// final_enabled: the state the game reports afterwards.
void gambit_complete(gambit_state* g, int32_t result, uint32_t final_enabled);

}
