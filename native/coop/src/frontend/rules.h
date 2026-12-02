// Pure rules of the co-op battle menus: no thread, clock or game memory.
#pragma once

#include <stdint.h>

#include "frontend/presenter.h"

namespace ilc::frontend {

enum command : uint32_t {
    CMD_OPEN = 0x0001,
    CMD_CLOSE = 0x0002,
    CMD_UP = 0x0004,
    CMD_DOWN = 0x0008,
    CMD_PAGE_UP = 0x0010,
    CMD_PAGE_DOWN = 0x0020,
    CMD_GROUP_PREV = 0x0040,
    CMD_GROUP_NEXT = 0x0080,
    CMD_CONFIRM = 0x0100,
    CMD_BACK = 0x0200,
    CMD_PARTY = 0x0400,
    CMD_SELECT = 0x0800,        // menu closed: UP or DOWN alone opens the seat's character selector
    CMD_REPEAT = 0x1000,        // held repeat pulse with UP or DOWN; stops at the ends instead of wrapping
};

struct seat_edges {
    uint32_t pressed;   // ilc_action bits since the last beat
    uint32_t repeated;  // held menu directions
    uint32_t held;      // at the newest tick
};
static_assert(sizeof(seat_edges) == 12, "seat_edges layout (host tests build it)");

// prompt_ready: P1's A goes to a highlighted world prompt.
uint32_t commands(bool player1, uint8_t mode, bool prompt_ready, const seat_edges& e);

// An exchange with another seat's character is offered only while the seat's own character can lead.
// The KO recovery is P1's list of free characters and cannot be dismissed.
constexpr uint32_t SELECTOR_SLOTS = 4;
constexpr uint16_t SEL_NO_MEMBER = 0xFFFF;
constexpr uint8_t SEL_NO_SEAT = 0xFF;
constexpr uint16_t SEL_REGULARS = 6;    // party ids 0..5

enum selector_kind : uint8_t {
    SEL_NONE = 0,
    SEL_LEADER = 1,
    SEL_CHARACTER = 2,
    SEL_KO = 3,
};

struct selector_member {
    uint16_t member;            // SEL_NO_MEMBER: empty slot
    uint8_t able;               // present, HP > 0, no KO or Stone
    uint8_t holder;             // session seat, SEL_NO_SEAT none
};
static_assert(sizeof(selector_member) == 4, "selector_member layout");

struct selector_in {
    selector_member slot[SELECTOR_SLOTS];  // HUD order
    uint16_t own;
    uint8_t own_able;
    uint8_t seat;               // 0 = Player 1
};
static_assert(sizeof(selector_in) == 20, "selector_in layout");

struct selector {
    uint8_t kind;
    uint8_t count;
    uint8_t index;
    uint8_t reserved;
    uint16_t member[SELECTOR_SLOTS];       // HUD order
};
static_assert(sizeof(selector) == 12, "selector layout");

enum selector_event : int32_t {
    SELE_NONE = 0,
    SELE_MOVED = 1,
    SELE_CHOSEN = 2,            // the selector closes, except the KO recovery
    SELE_CLOSED = 3,
};

// A refresh keeps the highlighted member while it is still offered.
uint32_t selector_build(selector* s, uint8_t kind, const selector_in& in);
int32_t selector_command(selector* s, uint32_t cmds, uint16_t* chosen);
void selector_close(selector* s);

constexpr uint64_t ADOPT_MS = 40;
constexpr uint64_t RESUME_MS = 200;     // closed this long with control and no modal: the co-op menus come back

enum suspend_source : uint8_t {
    SRC_NONE = 0,
    SRC_EXTERNAL = 1,   // opened by the players or a script
    SRC_PARTY = 2,
};

struct suspension {
    uint8_t suspended;
    uint8_t source;
    uint8_t observed_open;
    uint8_t reserved;
    uint32_t roles;             // who controls which character
    uint64_t since;
    uint64_t open_since;        // 0 none
    uint64_t close_since;       // 0 none
};
static_assert(sizeof(suspension) == 32, "suspension layout");

struct screen_in {
    uint8_t native_open;        // or the pause screen
    uint8_t modal;
    uint8_t control;
    uint8_t settling;           // loading, cutscene, no world
    uint8_t party_transfer;     // owns the acknowledgement
    uint8_t reserved[3];
    uint32_t roles;
    uint32_t reserved2;
};
static_assert(sizeof(screen_in) == 16, "screen_in layout");

enum suspend_event : int32_t {
    SE_NONE = 0,
    SE_SUSPENDED = 1,
    SE_RESUMED = 2,
    SE_ABORTED = 3,             // load, cutscene or role change: every co-op menu must close
};

void suspension_begin(suspension* s, uint8_t source, uint32_t roles, uint64_t now);
void suspension_clear(suspension* s);
int32_t suspension_step(suspension* s, const screen_in& in, uint64_t now);

constexpr uint64_t PARTY_TIMEOUT_MS = 1250;

enum party_state : uint8_t {
    PR_IDLE = 0,
    PR_PENDING = 1,             // waiting for Wait's release and any stock command tree to close
    PR_PULSED = 2,
};

enum party_result : uint8_t {
    PRR_NONE = 0,
    PRR_OPENED = 1,
    PRR_CANCEL_PAUSE = 2,
    PRR_CANCEL_UNEXPECTED = 3,
    PRR_CANCEL_MODAL = 4,
    PRR_CANCEL_GATE = 5,
    PRR_CANCEL_TIMEOUT = 6,
};

struct party_request {
    uint8_t state;
    uint8_t seat;               // session seat + 1
    uint8_t drain;              // wait for the stock command tree to close and no native screen
    uint8_t last;
    uint32_t reserved;
    uint64_t started;
    uint64_t deadline;
};
static_assert(sizeof(party_request) == 24, "party_request layout");

struct party_in {
    uint8_t native_open;        // pause screen excluded
    uint8_t paused;
    uint8_t modal;
    uint8_t gate_ok;            // control, no load, no cutscene
    uint8_t tree_active;
    uint8_t wait_owned;
    uint8_t reserved[2];
};
static_assert(sizeof(party_in) == 8, "party_in layout");

struct party_out {
    uint8_t result;             // PRR_NONE while in flight or idle
    uint8_t pulse;              // once per request
    uint8_t reserved[2];
};
static_assert(sizeof(party_out) == 4, "party_out layout");

bool party_begin(party_request* p, uint8_t seat, uint64_t now);   // false while one is in flight
party_out party_step(party_request* p, const party_in& in, uint64_t now);
void party_cancel(party_request* p, uint8_t reason);

// The presenter dies 250 ms into any screen that stops the HUD; HOLD keeps suspended menus alive across that.
enum presenter_mode : uint8_t {
    PM_RUN = 0,
    PM_HOLD = 1,
    PM_IDLE = 2,
};

struct presenter_in {
    uint8_t live;
    uint8_t suspended;
    uint8_t source;
    uint8_t observed_open;
    uint8_t native_open;
    uint8_t settling;
    uint8_t down;
    uint8_t party_busy;
};
static_assert(sizeof(presenter_in) == 8, "presenter_in layout");

uint8_t presenter_mode_of(const presenter_in& in);

constexpr uint64_t RECOVERY_QUIET_MS = 2000;

struct recovery {
    uint8_t latched;
    uint8_t observed;
    uint8_t reserved[6];
    uint64_t up_since;          // 0 while down
    uint64_t close_since;       // 0 while open
};
static_assert(sizeof(recovery) == 24, "recovery layout");

// True while the recovery owns the battle UI.
bool recovery_step(recovery* r, bool party_down, bool native_open, uint64_t now);

// Arming needs overlay_live for P1_ARM_MS; give-backs hold P1 on vanilla with doubling holds and latch after P1_HOLDS_MAX.
constexpr uint64_t P1_ARM_MS = 250;       // one streak
constexpr uint64_t P1_LIVE_HOLD_MS = 250; // overlay::LIVE_MS
constexpr uint64_t P1_LIVE_FRESH_MS = 100;
constexpr uint64_t P1_HOLD_MS = 5000;     // doubles each time
constexpr uint32_t P1_HOLDS_MAX = 4;
constexpr uint64_t P1_FAILED_MS = 250;    // presenter::LIVE_MS
constexpr uint64_t P1_RACE_HOLD_MS = 2000;
constexpr uint64_t P1_DECAY_MS = 600000;  // ten minutes armed forgets one give-back

struct p1_arm_in {
    uint8_t wanted;
    uint8_t live;
    uint8_t layer;
    uint8_t native_up;        // FACT_MENU or the pause screen
    uint8_t gave_back;        // window left out, or refused frame while open
    uint8_t vanilla_race;     // P1's vanilla frontend came up although the gate refused it
    uint8_t drawn_ok;         // a frame the GPU side really drew since the last refused frame
    uint8_t reserved0;
    uint64_t live_since;      // 0 = not live
    uint64_t live_last;       // 0 never
    uint64_t failed_ms;
    uint64_t reserved1;
};
static_assert(sizeof(p1_arm_in) == 40, "p1_arm_in layout");

struct p1_arm {
    uint8_t armed;
    uint8_t last_event;
    uint8_t latched;          // for the rest of the launch
    uint8_t quick;            // a native screen came up over an armed P1 with no hold, give-back or refused frame;
                              // the next arm needs no P1_ARM_MS streak
    uint8_t native_prev;
    uint8_t reserved[3];
    uint64_t armed_ms;        // 0 = disarmed
    uint64_t hold_until;
    uint32_t arms;
    uint32_t disarms;
    uint32_t holds;           // decays every P1_DECAY_MS
    uint32_t decay_base_s;    // module seconds
    uint64_t quick_until;     // 0 while the screen is still up
};
static_assert(sizeof(p1_arm) == 48, "p1_arm layout (host tests read it)");

enum p1_arm_event : uint8_t {
    PA_NONE = 0,
    PA_ARMED = 1,
    PA_DISARMED = 2,
    PA_HELD = 3,
    PA_LATCHED = 4,
};

// s->armed: P1's menu is on the overlay.
uint8_t p1_arm_step(p1_arm* s, const p1_arm_in& in, uint64_t now);

// 0 = armed.
enum p1_arm_why_bit : uint32_t {
    PW_NATIVE_UP = 0x001,
    PW_HOLD = 0x002,
    PW_LATCHED = 0x004,
    PW_NOT_DRAWN = 0x008,
    PW_STREAK = 0x010,        // and no quick re-arm
    PW_PRESENTER = 0x020,
    PW_LAYER = 0x040,
    PW_OVERLAY = 0x080,
    PW_FAILED = 0x100,
    PW_UNWANTED = 0x200,
};
uint32_t p1_arm_why(const p1_arm& s, const p1_arm_in& in, uint64_t now);

// With Vanilla HUD forced off, ids 1 and 4 are refused at FG-01/FG-02, but never past P1_BLOCK_FLOOR_MS of open field
// without a co-op menu owning P1.
constexpr uint64_t P1_BLOCK_FLOOR_MS = presenter::PRESENT_FLOOR_MS;
constexpr uint64_t P1_QUICK_MS = presenter::PRESENT_FLOOR_MS;

struct block_in {
    uint8_t forced;           // vanilla_hud == FORCED_OFF
    uint8_t arming;
    uint8_t latched;
    uint8_t overlay_ok;       // attached, RENDER live, no render fault
    uint8_t tables_ok;
    uint8_t lifted;
    uint8_t reserved[2];
};
static_assert(sizeof(block_in) == 8, "block_in layout (host tests build it)");

// Open-field time without the co-op menus owning P1, summed across breaks; reset once they own P1.
// A downed P1 counts as owned: it has no battle menu.
struct block_floor {
    uint64_t unowned_ms;
    uint64_t last_ms;         // 0 none
    uint8_t lifted;
    uint8_t reserved[7];
};
static_assert(sizeof(block_floor) == 24, "block_floor layout (host tests read it)");

// field: FG-01's pad handler can open a battle menu. owned: P1 belongs to the co-op menus or is down.
bool floor_step(block_floor* f, bool field, bool owned, uint64_t now);

bool vanilla_blocked(const block_in& in);

// A press the blocked gate consumed opens seat 0's co-op menu once seat 0 takes input, within P1_LATCH_MS.
constexpr uint64_t P1_LATCH_MS = presenter::PRESENT_FLOOR_MS;

struct latch_in {
    uint8_t blocked;
    uint8_t owned;
    uint8_t press;            // A with no world prompt, or the menu button
    uint8_t cancel;
    uint8_t closed;
    uint8_t native_up;        // stock frontend, pause screen or modal
    uint8_t reserved[2];
};
static_assert(sizeof(latch_in) == 8, "latch_in layout (host tests build it)");

struct p1_latch {
    uint64_t at;              // 0 = none
    uint32_t latched;
    uint32_t fired;
    uint32_t expired;
    uint32_t reserved;
};
static_assert(sizeof(p1_latch) == 24, "p1_latch layout (host tests read it)");

bool p1_latch_step(p1_latch* l, const latch_in& in, uint64_t now);

}
