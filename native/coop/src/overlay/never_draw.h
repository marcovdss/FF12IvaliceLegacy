// The never-draw switch (DN-01): the vanilla windows the overlay replaces are skipped inside the game's window draw
// 0x245E60 while they are in a published set, so the game cannot draw them again whatever it does to their flags.
// Flags are never written: bit 0 stays the game's, so update, the 0x200 opening and input run stock.
// A set entry is an exact window pointer plus the handler it had when published (windows come from a reused pool and
// the generic handlers are shared with other menus), and a mode: OWN skips the window's own draw (messages 3, 4 and
// its node) and keeps its children; SUBTREE also skips the children and message 5. The detour runs on the game's
// main-loop thread for every gated window in both draw passes; each writer owns its slots and publishes them under a
// per-slot seqlock, so a reader never sees a torn entry and never waits (a slot mid-write reads as absent).
#pragma once

#include <stdint.h>

#include "patch/detour.h"

namespace ilc::overlay::never_draw {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t SITE = 0x24623A;             // VA: DN-01, rbx = the window
constexpr uint64_t RESUME_OWN = 0x24635C;       // VA: the child loop (what flags bit 28 reaches)
constexpr uint64_t RESUME_SUBTREE = 0x2463BE;   // VA: after message 5 (+0x38 cleared, the epilogue)
constexpr uint32_t WINDOW_FLAGS = 0x40;         // u32
constexpr uint32_t FLAG_DYING = 0x400;          // NOTADDR
constexpr uint64_t STAGE_HANDLER = 0x2CE7E0;    // VA: the stage window; its msg 4 calls the main menu's 3D callback
constexpr uint64_t STAGE_OWNER_PTR = 0x209AC30;  // VA: u64; the stage window is [owner +0x280] (0x2CD800 stores it)
constexpr uint32_t STAGE_SLOT = 0x280;
constexpr uint32_t WINDOW_PARENT = 0x10;
constexpr uint32_t PARENT_DEPTH_MAX = 16;       // NOTADDR
}  // namespace facts

enum mode : uint32_t { MODE_NONE = 0, MODE_OWN = 1, MODE_SUBTREE = 2 };

enum owner : uint32_t {
    OWNER_DIORAMA = 0,   // the main menu (render thread, the co-op thread's watch, the exit restore)
    OWNER_HUD = 1,       // the battle HUD (the UI tick, its watch and the exit restore)
    OWNER_STAGE = 2,     // the main menu's band windows (the co-op thread and the exit restore)
    OWNER_COUNT = 3,
};
constexpr uint32_t SLOTS_PER_OWNER = 8;
constexpr uint32_t SLOTS = SLOTS_PER_OWNER * OWNER_COUNT;
static_assert(SLOTS <= 32, "one bit per slot in the fast-path mask");

struct entry {
    uint64_t window;
    uint64_t handler;     // absolute, as [window] holds it
    uint32_t mode;
    uint32_t reserved;
};

// The decision for one window, given the matching entry (or none): the entry's mode when [window] still holds its
// handler, else MODE_NONE. A window being destroyed never reaches DN-01: the gate at 0x245E88 skips it and its subtree.
uint32_t decide(const entry* found, uint64_t handler_now);

// Writers. One thread at a time per owner (each caller holds its own module's ownership). `set` replaces the owner's
// whole set (n <= SLOTS_PER_OWNER; more is refused and clears the set); an unchanged slot is not rewritten. An entry
// whose handler is the stage window's, or a SUBTREE entry on the live stage window's parent chain, is refused the same
// way.
bool set(uint32_t who, const entry* entries, uint32_t n);
void clear(uint32_t who);
uint32_t count(uint32_t who);

// Reader (any thread, wait-free): the published entry for `window`; false if none or mid-write.
bool find(uint64_t window, entry* out);

// The detour is hooked and its gate open (LIVE, RENDER armed and not faulted, handler registered).
bool ready();

void attach(uintptr_t image_base);   // boot: registers and arms DN-01 (stock until a set entry matches)

struct counters {
    volatile uint64_t skipped_own;
    volatile uint64_t skipped_subtree;
    volatile uint64_t stale;          // a matching window whose handler changed: drawn
    volatile uint64_t publishes;      // slots written
};
const counters* stats();

// ---- host tests -------------------------------------------------------------------------------------------------------
void test_reset();
void test_set_base(uintptr_t image_base);
// The detour's decision for a window as the stub sees it (rbx, [rbx]): MODE_*.
uint32_t test_lookup(uint64_t window, uint64_t handler_now);
void test_poke_seq(uint32_t slot, uint32_t seq);
uint32_t test_seq(uint32_t slot);
void test_force_ready(int32_t state);   // -1 the live gate; 0 / 1 forced
// The handler itself on a saved context (rbx = window): RESUME with ctx->resume, or RUN_ORIGINAL.
int32_t test_handler(patch::ctx* c);

}  // namespace ilc::overlay::never_draw
