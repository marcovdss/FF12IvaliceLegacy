// Town visibility (PARTY subsystem); town_view PARTY allows every member. The co-op thread publishes the controlled
// set and asks for a debounced rebuild when bodies disagree with it. TW-01 at 0x326A34 (layout builder 0x3266C0's join
// point before its bind loop) blanks uncontrolled current/HUD slots; it touches only the builder's own block and the
// static area table, so it needs no GATE_WORLD and runs during area-entry rebuilds. OP_TOWN_REBUILD calls 0x37CA80.
#pragma once

#include <stdint.h>

#include "patch/detour.h"
#include "runtime/game_thread.h"
#include "towns/filter.h"

namespace ilc::session {
class game_reader;
}

namespace ilc::towns {

constexpr uint16_t OP_TOWN_REBUILD = 9;   // runtime/game_thread.h table
constexpr uint32_t REBUILD_TTL_MS = 200;

enum record_flag : uint32_t {
    TOWNF_ACTIVE = 0x1,  // a session runs: the filter applies in town mode
};

constexpr uint64_t ALL_MEMBERS = ~0ull;  // town_view PARTY: keeps() never hides one

struct town_record {
    patch::record_head head;  // epoch = session epoch, flags = record_flag, generation = session generation
    uint64_t allowed;         // bit m: party id m is controlled
};
static_assert(sizeof(town_record) == 24, "town_record layout");

enum rebuild_result : int32_t {
    REBUILD_APPLIED = 1,
    REBUILD_NO_WORLD = -16,     // record missing, of another epoch, or no valid world
    REBUILD_NOT_FIELD = -17,    // menu, modal, cutscene, load, or no player control
    REBUILD_NOT_TOWN = -18,
    REBUILD_UNREADABLE = -19,
    REBUILD_BUSY = -20,         // a re-materialize task is already in flight
    REBUILD_POOL_FULL = -21,    // the game's task pool was full: nothing happened
};

struct counters {
    volatile uint64_t steps;
    volatile uint64_t published;
    volatile uint64_t withdrawn;
    volatile uint64_t reads_failed;     // co-op thread
    volatile uint64_t pushed;
    volatile uint64_t push_refused;
    volatile uint64_t applied;          // game thread
    volatile uint64_t refused;          // game thread
    volatile uint64_t gave_up;          // co-op thread: steps at a key/world's cap
    volatile uint64_t degraded;         // co-op thread: in town with a stock town arm
    volatile uint64_t filtered;         // TW-01: calls that hid at least one slot
    volatile uint64_t hidden_slots;     // TW-01
    volatile uint64_t no_leader;        // TW-01: leader not in current, nothing written
    volatile uint64_t contract_failed;  // TW-01: registers or block pointer not as the builder leaves them
};

// Before gtq::seal. False if registration fails (the boot then latches PARTY faulted).
bool attach();

void start(uintptr_t image_base, uint64_t now_ms);
void step(uint64_t now_ms);
void stop();

patch::record_slot<town_record>& slot();
const counters* stats();

// town arm stock: no "Party In Towns" patch, so a rebuild cannot give a hidden member a body. roster = default slots 0..3.
struct town_state {
    uint8_t ok;          // every read succeeded
    uint8_t in_town;
    uint8_t degraded;
    uint8_t task_busy;
    uint16_t roster[SLOTS];
};
bool read_town_state(session::game_reader& r, town_state* out);

// A change of hands onto a bodiless member: the session names it only after its next step, so TW-01 and the planner
// count `member` as controlled until then, another epoch, or PENDING_MAX_MS. Game thread writes; any thread reads.
constexpr uint64_t PENDING_MAX_MS = 1000;
void allow_pending(uint32_t epoch, uint32_t member, uint64_t now_ms);
void clear_pending();
uint64_t pending_allowed(uint32_t epoch);  // 0 when none or for another epoch

int32_t tw01(patch::ctx* c, uint32_t epoch);
int32_t op_rebuild(const gtq::job& j);
int32_t row();

struct debug_view {
    planner_state planner;
    planner_inputs last_inputs;
    int32_t last_action;
    int32_t last_result;
    uint64_t allowed;
};
using rematerialize_fn = void (*)();
void test_set_rematerialize(rematerialize_fn fn);  // nullptr = the game's 0x37CA80
void test_set_image_base(uintptr_t image_base);
void test_debug(debug_view* out);
void test_reset();

}
