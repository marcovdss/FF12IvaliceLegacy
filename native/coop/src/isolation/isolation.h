// Input isolation at the pad finalize calls (IN-01 XInput, IN-02 DirectInput, IN-03 Steam) and keyboard finalize
// (IN-05), on the tick thread. P1's own XInput object (+0x458 = P1's slot) passes; with P1 on SDL one host object
// gets P1's state over its platform block +0x414..+0x44E; every other pad gets the neutral block. A disconnected
// XInput object (IN-01 edi != 0) is never the host. The keyboard budget is refilled each beat, so a stalled co-op
// thread gives the keyboard back. Independent of GATE_WORLD: guest input stays out of title screens and cutscenes.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "ilc/seat_input.h"
#include "patch/detour.h"

namespace ilc::session {
struct session_record;
}

namespace ilc::isolation {

constexpr int32_t KB_BUDGET = 240;            // refilled every co-op beat
constexpr uint32_t BLOCK_OFFSET = 0x414;      // device platform block, through +0x44E
constexpr uint32_t BLOCK_SIZE = 0x3B;

enum record_flag : uint32_t {
    ISO_GUARD = 0x01,       // a guest seat has a pad or the keyboard: mask every non-P1 pad
    ISO_SUBST = 0x02,       // P1's source is SDL: feed P1 through the host object
    ISO_KB_FILTER = 0x04,   // a guest or nobody has the keyboard, and GUARD
    ISO_FLEE = 0x08,        // tests; guests' requests come from movement::flee_seats
    ISO_BACKGROUND = 0x10,  // informational: background behaviour is the focus setting's
    ISO_RELEASE = 0x20,     // isolation stopped this beat: neutralize the previous host once
    ISO_P1_NATIVE = 0x40,   // P1's source is an XInput slot (p1_slot)
    ISO_DRIVER = 0x80,      // a guest's dialog or shop is open: driver_seat's pad goes
                            // through the host object; every other pad, P1's included, is masked
};

// Small on purpose: a mid-function body copies it.
struct iso_record {
    patch::record_head head;  // epoch = session epoch, flags = record_flag, generation = session generation
    uint8_t p1_slot;          // XInput user index of P1's live pad, 0xFF none
    uint8_t kbm_seat;         // 0 none, 1..
    uint8_t guest_seats;      // bit s: seat s+1 has a guest device or the keyboard
    uint8_t driver_seat;      // ISO_DRIVER: session seat (1..) driving the native menus, else 0
    uint16_t p1_vid;          // P1's SDL vendor/product, 0 unknown: host preference only
    uint16_t p1_pid;
    uint32_t reserved1;
};
static_assert(sizeof(iso_record) == 32, "iso_record layout (host tests read it)");

// Co-op thread.
void configure_from_settings(const ilc_settings& s);  // kbm seat, configured devices, P1 pad id
void publish(uint64_t now_ms);                         // after the session step; refills the budget
// Also moves the release counter.
iso_record compose(uint32_t epoch, uint64_t generation, const session::session_record* s);
void withdraw();                                        // detours fall back to stock
// Records carry only ISO_RELEASE: nothing masked, the host gets the neutral block once. release_settled() once no host
// remains and P1's flee byte has its real RT. The caller enforces the time cap.
void begin_release();
bool release_settled();
void end_release();

// Before arming. False if a row is missing.
bool attach();

// Sticks trunc(v/128) with Y negated, 14 buttons, LT>0, RT>0 (or flee); fields XInput never writes are zero.
// `extra` = press bits OR-ed into the buttons.
void platform_block(const ilc_xinput_gamepad& pad, uint32_t extra, bool flee, uint8_t out[BLOCK_SIZE]);

struct counters {
    volatile uint64_t passed;       // P1's own device, untouched
    volatile uint64_t substituted;
    volatile uint64_t masked;
    volatile uint64_t released;
    volatile uint64_t stock;
    volatile uint64_t wrong_class;  // vtable did not match the hook's class: stock
    volatile uint64_t probe_failed; // a probe read or write failed: stock
    volatile uint64_t kb_filtered;
    volatile uint64_t kb_expired;   // budget spent: stock
    volatile uint64_t background;   // host visits while unfocused
    volatile uint64_t focus_kept;   // always 0
    volatile uint64_t host_changes;
    volatile uint64_t feed_drains;  // a menu drive started or ended: the incoming seat's presses consumed
};
const counters* stats();

struct status_view {
    uint32_t in06_armed;    // 0 = IN-06 not hooked (no neutral pads unfocused)
    uint32_t published;
    uint64_t host;          // compare only
};
status_view status();
// Substitution or menu driver, 0 none. Any thread, one atomic load.
uint64_t host_object();
// As the last pad visit found it, 0 none. Any thread, one atomic load.
uint64_t p1_object();

patch::record_slot<iso_record>& slot();
void test_publish(const iso_record& r);
void test_reset();                     // counters, host election, cursor, budget
int32_t test_budget();
void test_set_budget(int32_t value);
enum block_variant : uint32_t { VARIANT_OK = 0, VARIANT_NO_NEGATE = 1, VARIANT_SHIFT = 2, VARIANT_NO_CLEAR = 3,
                                VARIANT_NONE = 4 };
bool test_flee_last();                 // a flee byte on P1's device still waits for its real RT
void test_block_variant(uint32_t v);   // instrument controls for the substitution test (must make it fail)
void test_flee_source(uint32_t (*source)(uint32_t epoch));  // nullptr = movement's flee word
void test_driver_source(uint32_t (*source)());               // nullptr = interaction's menu driver
int32_t in01(patch::ctx* c, uint32_t epoch);
int32_t in02(patch::ctx* c, uint32_t epoch);
int32_t in03(patch::ctx* c, uint32_t epoch);
int32_t in05(patch::ctx* c, uint32_t epoch);

}
