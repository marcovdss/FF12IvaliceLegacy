// Reduced party list by live edit of the field MRP records; windows read them at creation, so the next HUD rebuild picks
// it up. Only a stock-hashing layout is written, every write is verified, and a failed check writes stock back. One caller.
#pragma once

#include <stdint.h>

namespace ilc::hud::relayout {

constexpr uint64_t SETTLE_MS = 1250;  // a stock allocation must stay unchanged this long before it is edited

enum layout_state : uint32_t {
    LAYOUT_UNKNOWN = 0,
    LAYOUT_UNLOADED = 1,       // null slot, or the magic is not the live one
    LAYOUT_INVALID = 2,        // failed the structure checks (reloading, or unknown)
    LAYOUT_SETTLING = 3,       // waiting for it to stay unchanged for SETTLE_MS
    LAYOUT_REDUCED = 4,        // written by this module into this allocation
    LAYOUT_REDUCED_OTHER = 5,  // not written by us here: left alone, never restored
    LAYOUT_FOREIGN = 6,        // another mod changed these records: never written
    LAYOUT_FAILED = 7,         // a write did not verify: stock written back; no retry on this allocation
    LAYOUT_BUSY = 8,           // only the exit path can see this
    LAYOUT_STOCK = 9,          // the edit was given back, or the game reloaded the layout in place
};

enum restore_result : int32_t {
    RESTORE_NOTHING = 0,
    RESTORE_DONE = 1,          // read back and verified
    RESTORE_GONE = 2,          // the edited allocation was replaced or reloaded stock: dropped, no write
    RESTORE_CHANGED = 3,       // changed by someone else since: dropped, no write
    RESTORE_FAILED = 4,        // the layout may be partly stock
    RESTORE_BUSY = 5,
};

struct counters {
    volatile uint64_t looks;
    volatile uint64_t quick;           // answered by the guard (still ours)
    volatile uint64_t applied;
    volatile uint64_t restored;
    volatile uint64_t dropped;         // reloaded, replaced or changed
    volatile uint64_t foreign;
    volatile uint64_t invalid;
    volatile uint64_t settling;
    volatile uint64_t raced;           // layout changed between read and write
    volatile uint64_t failed;
    volatile uint64_t busy;
};

struct status_view {
    uint32_t state;
    uint32_t fields;
    uint64_t base;            // 0 = none
    uint64_t owned_base;      // 0 = none
    uint8_t fingerprint[32];
};

// Game thread.
uint32_t ensure_reduced(uint64_t now_ms);
int32_t restore();
bool owned();

// Exit path: restore() under a bounded wait (RESTORE_BUSY after wait_ms).
int32_t restore_waiting(uint32_t wait_ms);

// Any thread.
status_view status();
const counters* stats();

void test_reset();
void test_set_slot(uint64_t va);  // 0 = the game's slot
bool test_hold(bool hold);        // take or release the state as another caller would

}
