// Pure rules: no memory reads, clock or thread.
#pragma once

#include <stdint.h>

namespace ilc::interaction {

// Not drawing or sheathing, no execution motion, idle or walking, action none/idle/follow (u16 at +0x714).
// A drawn weapon is fine: the game holsters it.
bool press_allowed(uint64_t actor_flags, uint32_t actor_state, uint32_t actor_action);

// The game animates P1's leader for doors, crystals and switches.
bool leader_allows(uint64_t actor_flags);

bool shop_open(uint32_t frontend_id, uint32_t frontend_active);

// Close distance, registry and index from the handle, and the four ready bytes set on top of the live ones.
void forced_descriptor(uint32_t handle, uint32_t state, uint32_t live_ready, uint32_t out[6]);
// "Nothing found yet", talk state, ready bytes set.
void reset_descriptor(uint32_t out[6]);
// A sleeping mimic is woken (state 10); otherwise the published state if usable (>= 2), else 0.
uint32_t object_state(uint32_t published_state, bool sleeping_mimic);

// The highest slot with a non-zero state, -1 for none.
int32_t current_slot(const uint32_t state[8]);

// Read immediately before the consumer call.
struct target_view {
    uint8_t present;          // the table still holds an entry at the descriptor's index
    uint8_t type;             // entry +0x18
    uint8_t script_context;   // entry +0x60
    uint8_t reserved;
    uint32_t flags;           // entry +0x1C
    uint64_t script;          // entry +0x40
    uint64_t script_table;    // entry +0x48
};

enum target_verdict : int32_t {
    TARGET_OK = 0,
    TARGET_GONE = 1,          // the consumer would dereference a null target
    TARGET_TORN = 2,          // teardown in progress
    TARGET_NO_CONTEXT = 3,    // the script request would be refused
};
// A type-1 target has no script path; any other needs +0x40, and +0x48 with a context when the state takes a script.
int32_t target_ready(const target_view& t, uint32_t descriptor_state);

// The guest who started an interaction holds the menus until its dialog or menu closes.
constexpr uint64_t HOLD_RELEASE_MS = 80;     // no dialog or menu signal this long after one was seen
constexpr uint64_t HOLD_OPEN_MS = 1000;      // nothing opened this long after the start

enum hold_end : uint32_t {
    HOLD_KEEP = 0,
    HOLD_DONE = 1,
    HOLD_NEVER_OPENED = 2,    // a door, an instant pickup
    HOLD_OWNER_GONE = 3,      // the guest left, was parked, or lost its pad
    HOLD_WORLD_CHANGED = 4,   // load, title, area change
};

struct hold_signals {
    uint8_t talking;
    uint8_t menu_queued;      // dialog -> shop
    uint8_t frontend;         // the shop among them
    uint8_t modal;            // message box, chest notice
    uint8_t owner_ok;         // the holding seat is still in session, manual, with its pad
    uint8_t world_ok;
    uint8_t reserved[2];
    uint32_t location;        // 0xFFFFFFFF unknown
};

struct hold_state {
    uint8_t active;
    uint8_t seat;             // the holding seat
    uint8_t opened;           // a signal was seen: that seat drives the native menus
    uint8_t reserved;
    uint32_t location;        // 0xFFFFFFFF unknown
    uint32_t target_handle;
    uint32_t reserved2;
    uint64_t start_ms;
    uint64_t last_signal_ms;
};

void hold_begin(hold_state& h, uint32_t seat, uint32_t target_handle, uint32_t location, uint64_t now_ms);
// HOLD_KEEP, or why the hold ended (state cleared).
uint32_t hold_step(hold_state& h, const hold_signals& s, uint64_t now_ms);
// The holding seat once its dialog or menu opened, else 0.
uint32_t hold_driver(const hold_state& h);

}
