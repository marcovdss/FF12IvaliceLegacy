// Sampled once per beat and published via seqlock so passes never walk game pointers. Each record is read bracketed
// (masks and HP before and after) and retried up to SAMPLE_TRIES, never mixed. No game writes or calls.
#pragma once

#include <stdint.h>

#include "patch/detour.h"

namespace ilc::hud {

// Couch: one shared TV. Online: each screen shows only its player's menu and target; nothing selects it.
enum layout_mode : uint8_t {
    LAYOUT_COUCH = 0,
    LAYOUT_ONLINE = 1,
    LAYOUT_COUNT
};

constexpr uint32_t SNAP_SEATS = 4;
constexpr uint32_t SNAP_MEMBERS = 4;
constexpr uint32_t SNAP_TARGETS = 8;      // seat targets first, then party members' targets
constexpr uint32_t SNAP_STATUS_IDS = 32;
constexpr uint64_t SNAPSHOT_STALE_MS = 250;

enum snapshot_flag : uint32_t {
    SNAP_WORLD = 0x01,         // valid world, co-op on
    SNAP_PARTY = 0x02,
    SNAP_LIBRA_KNOWN = 0x04,
    SNAP_LIBRA = 0x08,
    SNAP_TICKS = 0x10,
    SNAP_BOSS_GAUGE = 0x20,    // the corner headers move down
};

enum unit_flag : uint8_t {
    UNIT_PRESENT = 0x01,       // HP, statuses, durations, level, weakness
    UNIT_ACTOR = 0x02,         // handle and target are valid
    UNIT_LEADER = 0x04,
    UNIT_ANTI_LIBRA = 0x08,    // raw: Target Info applies the rule
    UNIT_PARTY = 0x10,         // allies as targets carry it too
    UNIT_FOE_TARGETED = 0x20,  // party rows: some hostile unit aims here
};

struct hud_unit {
    uint32_t handle;           // 0 = no actor
    uint16_t member;           // MEMBER_NONE for a foe
    uint8_t flags;
    uint8_t seat;              // 1..4, 0 none
    uint32_t hp;
    uint32_t hp_max;
    uint32_t status_timed;
    uint32_t status_lasting;
    uint32_t target;           // 0 none
    uint8_t level;
    uint8_t weakness;
    uint8_t unit_type;         // low nibble of the unit block's type; 0 for party rows
    uint8_t reserved;
    int32_t duration[SNAP_STATUS_IDS];   // remaining ticks; 0 when the bit is not timed
};
static_assert(sizeof(hud_unit) == 160, "hud_unit layout");

struct seat_target {
    uint32_t handle;           // current or last pointed-at; 0 none
    uint8_t group;
    uint8_t on_page;           // on a target page pointing at it
    uint8_t native_aim;        // seat 0 only: P1's field target mode aim
    uint8_t reserved;
    uint64_t since_ms;
};
static_assert(sizeof(seat_target) == 16, "seat_target layout");

struct hud_snapshot {
    patch::record_head head;   // epoch = session epoch, flags = snapshot_flag, generation = sample counter
    uint64_t sampled_ms;
    uint8_t layout;
    uint8_t member_count;      // HUD order
    uint16_t leader;           // MEMBER_NONE
    uint32_t tick_scale;       // about 300 * tick_scale per second, 0 unknown
    hud_unit members[SNAP_MEMBERS];
    uint8_t target_count;
    uint8_t reserved[7];
    hud_unit targets[SNAP_TARGETS];
    seat_target seats[SNAP_SEATS];
};
static_assert(sizeof(hud_snapshot) == 2024, "hud_snapshot layout");

namespace snapshot {

void start(uintptr_t image_base, uint64_t now_ms);
void step(uint64_t now_ms);    // or withdraw: no world, co-op off, RENDER off
void stop();

// Target Info's card handles (0 = none), sampled after the members' own targets. Co-op thread.
void pin_targets(const uint32_t handles[SNAP_SEATS]);

// Couch in this build; online is the seam.
uint8_t layout_for_session();
// Chain in snapshot_facts.h; false when anything is unreadable.
bool boss_gauge_shown(uintptr_t image_base);

void publish(const hud_snapshot& s);
void withdraw();
// Any thread, wait-free: false if none, withdrawn or torn.
bool read(hud_snapshot& out);
// Without the copy; false if none or withdrawn.
bool meta(uint32_t* epoch, uint64_t* sampled_ms);

struct counters {
    volatile uint64_t samples;
    volatile uint64_t withdrawn;
    volatile uint64_t party_torn;     // party header moved under every try
    volatile uint64_t record_retries;
    volatile uint64_t records_torn;   // after SAMPLE_TRIES
    volatile uint64_t targets_dropped;// beyond SNAP_TARGETS
};
const counters* stats();

void test_reset();
void test_set_image_base(uintptr_t image_base);
// handle 0 = none; enable 0 = the live menus.
void test_set_seat_target(uint32_t seat, uint32_t handle, uint8_t group, uint8_t on_page);
void test_use_seat_targets(bool on);
// Runs between the halves of each bracketed read (1 party header, 2 a record) so a test can move the game.
using between_fn = void (*)(uint32_t stage, uint64_t address);
void test_set_between(between_fn fn);
// False if there is no world.
bool test_sample(uint64_t now_ms, hud_snapshot* out);

}
}
