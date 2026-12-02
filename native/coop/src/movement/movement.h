// Guest movement: detours act only for an actor the steering record names. MV-01 0x2E4380 locomotion vector entry,
// MV-02 0x2E4797 heading store, MV-03 0x236328 facing store, MV-04 0x236323 visual facing call, MV-05 0x305D02
// follower list evaluator, MV-06 0x325E07 approach gate. OP_FOLLOW sets idle -> "follow the leader" or changes nothing.
#pragma once

#include <stdint.h>

#include "movement/planner.h"
#include "patch/detour.h"
#include "runtime/game_thread.h"

namespace ilc::movement {

constexpr uint16_t OP_FOLLOW = 8;          // runtime/game_thread.h table
constexpr uint32_t FOLLOW_TTL_MS = 100;    // one request window of the session's release intents
constexpr uint32_t EFFECT_BATCH = 32;

enum follow_result : int32_t {
    FOLLOW_APPLIED = 1,
    FOLLOW_ALREADY = 2,
    FOLLOW_STALE_IDENTITY = -16,  // the handle does not resolve to that actor
    FOLLOW_STALE_PHYSICS = -17,
    FOLLOW_NOT_READY = -18,       // not idle, targeted, not on a follower list, or no follow descriptor
    FOLLOW_ACTION_CHANGED = -19,  // action and its shadow are neither both idle nor both "follow"
    FOLLOW_UNREADABLE = -20,      // a read or the write failed
    FOLLOW_BAD_ARGS = -21,
    FOLLOW_NO_WORLD = -22,        // load, cutscene, title
};

struct counters {
    volatile uint64_t steps;
    volatile uint64_t published;
    volatile uint64_t withdrawn;
    volatile uint64_t camera_reads;
    volatile uint64_t facts_failed;
    volatile uint64_t follow_pushed;
    volatile uint64_t follow_refused;    // not live, full, bad epoch
    volatile uint64_t follow_stale;      // from an older session epoch
    volatile uint64_t follow_applied;    // game thread
    volatile uint64_t follow_rejected;   // game thread
    volatile uint64_t list_rejected;     // MV-05: empty follower list for a controlled actor
    volatile uint64_t approach_blocked;  // MV-06: no-approach exit taken
    volatile uint64_t vectors_written;   // MV-01
    volatile uint64_t root_motion_overridden;
    volatile uint64_t facings_set;       // MV-04
};

// Before gtq::seal. Gates still open only with MOVEMENT applied and LIVE.
bool attach();

void start(uintptr_t image_base, uint64_t now_ms);
void step(uint64_t now_ms);
void stop();  // also the flee request

patch::record_slot<steer_record>& slot();
bool read(steer_record* out);
// 0 unless the request was made for `epoch`.
uint32_t flee_seats(uint32_t epoch);
// -1 = the patch layer decides.
void test_force_flee_live(int32_t forced);
// The session treats Berserk as harmless for P1 only while the MV-10 gate is open and MOVEMENT may act.
bool berserk_gate_live();
const counters* stats();

int32_t mv01(patch::ctx* c, uint32_t epoch);
int32_t mv02(patch::ctx* c, uint32_t epoch);
int32_t mv03(patch::ctx* c, uint32_t epoch);
int32_t mv04(patch::ctx* c, uint32_t epoch);
int32_t mv05(patch::ctx* c, uint32_t epoch);
int32_t mv06(patch::ctx* c, uint32_t epoch);
int32_t op_follow(const gtq::job& j);
int32_t row_of(const char* id);  // -1 if absent

using input_source_fn = bool (*)(uint32_t seat, seat_input* out);  // seat 0..SEATS-1
void test_set_input_source(input_source_fn fn);  // nullptr = the live input service
void test_reset();
void test_last(plan_outputs* out);
void test_set_image_base(uintptr_t image_base);

}
