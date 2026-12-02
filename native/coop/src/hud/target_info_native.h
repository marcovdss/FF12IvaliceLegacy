// Native TARGET INFO give-back and re-hide, and the field target mode's aim. Give-back: slot +0x578 = X, +0x57E =
// (w & ~6) | 1, the game's deferred create (0x2BE290 -> 0x2BEA40). Re-hide: window +0x280 |= 4. Both only while every
// TI-V row holds, co-op is on and RENDER live. Game thread only; the game takes no lock on these fields.
#pragma once

#include <stdint.h>

#include "session/reader.h"

namespace ilc::hud::target_info::giveback {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t UI_MANAGER_PTR = 0x209BE80;   // VA: UI manager pointer (TI-V9)
constexpr uint32_t UI_HUD = 0x8FA0;              // HUD window, embedded; [HUD + 0] = its handler
constexpr uint64_t HUD_HANDLER = 0x2BE490;       // VA: TI-V2
constexpr uint32_t HUD_OWNER = 0xAC0;            // TARGET INFO slot inside the HUD window (TI-V2)
constexpr uint32_t OWNER_WINDOW = 0x570;         // u64 current window or 0 (TI-V1)
constexpr uint32_t OWNER_ID = 0x578;             // u32 id the creator reads (TI-V3)
constexpr uint32_t OWNER_STATE = 0x57E;          // u16: bit 0 pending create, bit 1 extras, bit 2 handle form
constexpr uint16_t STATE_PENDING = 0x0001;
constexpr uint16_t STATE_EXTRAS = 0x0002;
constexpr uint16_t STATE_HANDLE_FORM = 0x0004;
constexpr uint32_t UI_OWNER = UI_HUD + HUD_OWNER;
constexpr uint64_t WINDOW_HANDLER = 0x2C0870;    // VA: a TARGET INFO window's handler while its slot is in use
constexpr uint32_t WINDOW_TI_FLAGS = 0x280;      // u16: bit 0 closing, bit 2 invalid -> closed (TI-V1, TI-V4, TI-V5)
constexpr uint16_t TI_CLOSING = 0x0001;
constexpr uint16_t TI_INVALID = 0x0004;
constexpr uint64_t TMODE_PTR = 0x2B47730;        // VA: field target mode window pointer (TI-V7)
constexpr uint32_t WINDOW_FLAGS = 0x40;          // u32; 0x10 = input focus (TI-V8)
constexpr uint32_t WINDOW_FOCUS = 0x10;
constexpr uint32_t TMODE_TARGET = 0xC4;          // u32 target handle (TI-V7)
constexpr uint64_t RENDER_FLAGS = 0x22C7F90;     // VA: u32; bit 3 = the game draws its UI
constexpr uint32_t RENDER_UI = 0x08;
constexpr uint64_t PAUSE_PRIMARY = 0x209AD28;    // VA: pointer, non-null while the native pause is up
constexpr uint64_t PAUSE_SECONDARY = 0x209AD30;  // VA: pointer, same
constexpr uint64_t FRONTEND_ACTIVE = 0x2092734;  // VA: u32, 1 while a frontend is open
constexpr uint32_t ENTRY_ACTOR = 0x30;           // registry entry: the actor
constexpr uint32_t ACTOR_BATTLE = 0x698;         // actor: the battle record
constexpr uint32_t HANDLE_REGISTRY_SHIFT = 16;   // registry in bits 16..19 (TI-V6)
}

constexpr uint64_t OFF_MS = 500;          // ours not live this long: give back
constexpr uint64_t REHIDE_MS = 250;       // ours live this long: close a native window under it
constexpr uint32_t GIVEUP_TICKS = 10;     // ticks without the window: withdraw the pending create
constexpr uint64_t PIN_RECHECK_MS = 5000;
constexpr uint32_t PIN_ROWS = 9;

enum pins_state : uint32_t { PINS_UNKNOWN = 0, PINS_OK = 1, PINS_OFF = 2 };

struct counters {
    volatile uint64_t opens;
    volatile uint64_t opened;
    volatile uint64_t cancels;      // withdrawn before the window appeared
    volatile uint64_t giveups;      // withdrawn after GIVEUP_TICKS
    volatile uint64_t superseded;   // cleared by the game before any window
    volatile uint64_t rehides;
    volatile uint64_t pending_cleared;
    volatile uint64_t rejected;     // once per target
    volatile uint64_t pin_checks;
    volatile uint64_t pin_off;      // found a row off
    volatile uint64_t aims;
    volatile uint64_t gated;        // gate shut (F8, RENDER off)
};
const counters* stats();

enum phase : uint8_t { PHASE_IDLE = 0, PHASE_PENDING = 1, PHASE_GIVEN = 2 };

struct status_view {
    uint32_t pins;
    int32_t pin_row;                // -1 none
    uint8_t phase;
    uint8_t live;
    uint8_t reserved[2];
    uint32_t target;                // X of the pending or given-back window
};
status_view status();

void attach(uintptr_t image_base);
// First call, then every PIN_RECHECK_MS. Co-op thread.
void sample(uint64_t now_ms);
bool pins_ok();                     // any thread

// Target mode's validated target while it holds focus, else 0. Fault-safe reader only.
uint32_t aim(session::game_reader& r);

// Game thread (UI tick).
void tick(uint64_t now_ms, uint32_t epoch);

void test_reset();
void test_set_image_base(uintptr_t image_base);
void test_force_pins(int32_t state);   // -1: compare the rows
void test_force_live(int32_t live);    // -1: TI-01's predicate
void test_force_gate(int32_t open);    // -1: co-op ON and RENDER live
bool test_gate_open();                 // honours test_force_gate
int32_t test_pin_row(uint32_t k);      // site-table index of TI-V(k+1)

}
