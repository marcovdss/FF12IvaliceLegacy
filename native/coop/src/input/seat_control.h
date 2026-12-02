// Pure over the core's state for this tick; outcomes leave as events and the Mod Menu commits them. Pairing arms once no
// pad has A down; the first A on the target opens PROOF_WINDOW_US, and an XInput slot that is only SDL's mirror teaches
// the alias. A guest can never take P1's pad. Capture needs held controls released below 0.55 and a press reaching 0.72.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "ilc/seat_input.h"
#include "input/actions.h"
#include "input/input_core.h"

namespace ilc::input {

inline constexpr uint64_t PAIRING_TIMEOUT_US = 20000000;  // 20 s on the service side
inline constexpr uint64_t PROOF_WINDOW_US = 200000;       // 0.200 s after the first A on the target
inline constexpr uint64_t CONFIRM_WINDOW_US = 10000000;   // Player 1 change: confirm on the new pad
inline constexpr uint64_t COMMIT_WINDOW_US = 5000000;     // Player 1 change: settings after the confirm
inline constexpr uint64_t CAPTURE_TIMEOUT_US = 20000000;  // 20 s
inline constexpr uint16_t CAPTURE_REST_Q16 = 36044;       // 0.55: held at the start must be released below this
inline constexpr uint16_t CAPTURE_FIRM_Q16 = 47185;       // 0.72: a press firm enough to capture
inline constexpr uint32_t MOVE_QUEUED = 0x100;            // COMMAND_RESULT b flag: the move waits for the session

struct command_msg {
    uint16_t command;
    uint8_t seat;
    uint8_t reserved;
    uint32_t request_id;
    uint32_t arg0;
    uint32_t arg1;
};

struct control_event {
    uint16_t kind;
    uint8_t seat;
    uint8_t reserved;
    uint32_t generation;  // request id
    int32_t code;
    uint32_t a;
    uint32_t b;
};

enum pairing_stage : uint8_t {
    PAIR_IDLE = 0,
    PAIR_WAIT_RELEASE = 1,   // some pad has A down
    PAIR_ARMED = 2,          // waiting for A on the target
    PAIR_PROOF = 3,          // the 0.200 s window
    PAIR_CONFIRM_RELEASE = 4,  // Player 1 change: waiting for A up on the new pad
    PAIR_CONFIRM_PRESS = 5,    // Player 1 change: waiting for a fresh A on the new pad
    PAIR_COMMIT_WAIT = 6,      // Player 1 change confirmed: waiting for the settings
};

struct pairing_session {
    uint8_t stage;
    uint8_t seat;   // 1..4
    uint8_t ever_armed;
    uint8_t learned_slot;  // 0xFF none
    uint32_t request_id;
    uint32_t proof_entry;
    uint32_t answered;  // bit per core node with A down during the proof window
    uint64_t started_us;
    uint64_t stage_us;
};

struct capture_session {
    uint8_t active;
    uint8_t seat;    // 1..4, or 0 = the co-op on/off key
    uint8_t action;  // ilc_action, or ILC_CAPTURE_KILL_SWITCH_ACTION for seat 0
    uint8_t slot;
    uint8_t baseline_pending;
    uint8_t kbm_seat;  // seat 0: the keyboard's seat as last seen, to absorb the captured key
    uint8_t reserved[2];
    uint32_t request_id;
    uint32_t pad_baseline;  // controls held at the start, cleared as they are released
    uint64_t started_us;
    key_state key_baseline;
};

struct control_state {
    pairing_session pairing;
    capture_session capture;
    uint8_t override_active;  // Player 1 provisional pad
    uint8_t reserved[3];
    seat_config override_device;
    int8_t live_park[SEATS];          // -1 follow settings, else 0/1 from a PARK command
    uint8_t reseed_now[SEATS];        // one-shot discontinuities for the action layer
    uint32_t move_request[SEATS];     // request id of the last seat move, 0 none
    uint8_t move_character[SEATS];
    uint32_t events_dropped;          // outbox overflow
};

class event_sink {
public:
    virtual void emit(const control_event& e) = 0;

protected:
    ~event_sink() = default;
};

void control_reset(control_state& st);

// Park overrides and Player 1's change react to it.
void control_on_settings(control_state& st, const core& c, const config& old_cfg, const config& new_cfg,
                         event_sink& out);

// session = the current inventory session.
void control_command(control_state& st, const core& c, const command_msg& m, uint32_t session, uint8_t kbm_seat,
                     uint64_t now, event_sink& out);

// After core_step. keys: all keys while a capture runs for the kbm seat.
void control_step(control_state& st, const core& c, const key_state& keys, bool focused, uint8_t kbm_seat,
                  uint64_t now, event_sink& out);

// Every session ends as CANCELLED and Player 1's provisional pad is dropped.
void control_shutdown(control_state& st, event_sink& out);

// Settings plus park overrides and Player 1's provisional pad.
void control_effective(const control_state& st, const config& settings, config* out);

// Pairing or capture; the keyboard's seat during a seat-0 capture.
void control_suppressed(const control_state& st, uint8_t kbm_seat, uint8_t out[SEATS]);
bool control_wants_all_keys(const control_state& st, uint8_t kbm_seat);

bool control_kill_capture(const control_state& st);

}
