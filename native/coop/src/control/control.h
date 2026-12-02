// Kill switch (ordered disarm), guest drop-in/out and capture holds. Runs before the session step, so its decisions
// reach that beat's records. The kill-switch key is host-only and read from the keyboard, never through seat frames.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "input/keyboard.h"

namespace ilc::control {

constexpr uint64_t RELEASE_CAP_MS = 250;
constexpr uint64_t OVERRIDE_HOLD_MS = 500;  // a toggle's own park bit until the input service reports it
constexpr uint64_t CAPTURE_POST_HOLD_MS = 250;   // a queued on/off key capture holds the keys at least this long
constexpr uint64_t CAPTURE_HOLD_CAP_MS = 22000;  // the capture's 20 s timeout plus margin

enum state : uint32_t {
    STATE_ON = 0,
    STATE_RELEASING = 1,  // waiting for isolation's release (at most RELEASE_CAP_MS)
    STATE_OFF = 2,
};

// Co-op thread.
void configure_from_settings(const ilc_settings& s);  // kill-switch keys
void step(uint64_t now_ms);

// Any thread.
void post_kill(bool off);  // true = co-op off now, false = back on
void note_kill_capture_posted();  // a capture that reads the keyboard (seat 0 or the kbm seat)
uint32_t current_state();
uint32_t parked_seats();   // bit s = seat s+1

// Game thread, at the settings safe point. Nothing while co-op is off; a record clearing INPUT_ISOLATION keeps the
// bit until the ordered release has run.
uint32_t mask_for_safe_point(uint32_t requested);
// Stores nothing.
uint32_t mask_for_safe_point_retry(uint32_t pending);
// After co-op comes back on: the mask to re-apply at this safe point, once.
bool take_reapply(uint32_t* mask);

struct counters {
    volatile uint64_t kill_presses;   // keys and commands
    volatile uint64_t kills;          // ordered disarms completed
    volatile uint64_t revives;
    volatile uint64_t released_by_settle;
    volatile uint64_t released_by_cap;
    volatile uint64_t toggles;
    volatile uint64_t toggles_ignored;// while off, or P1, or a seat beyond the cap
    volatile uint64_t isolation_drops;// settings that turned INPUT_ISOLATION off
    volatile uint64_t mask_busy;      // patch-layer lock busy: retried next beat
    volatile uint64_t last_release_ms;// duration of the last release wait
    volatile uint64_t drops_cancelled;// cancelled by a later record
    volatile uint64_t off_reasserted; // a non-zero mask found while off was taken back
    volatile uint64_t capture_held;   // key edges ignored while the on/off key was being captured
    volatile uint64_t capture_capped; // holds ended by CAPTURE_HOLD_CAP_MS
};
const counters* stats();

void test_reset();
void test_keyboard(input::keyboard_api* keyboard);  // nullptr = the live keyboard
void test_capture_word(int64_t word);  // < 0 = the live one
// Oldest first, at most 16.
uint32_t test_mask_log(uint32_t* out, uint32_t max);

}
