// One native area ring per seat aiming an area magick or technick, never Attack (150). Rings live in [ui+0x10F40]
// (key +0x6C = target, +0x48 CLUT, +0x50 bit 0 live), made by 0x28EA20 -> 0x2911D0, released by 0x290CD0. Natively
// 0x2789F0 calls 0x27DC10(caster, target, action, flag), which asks 0x31AB80 for the area. RG-01 sets the no-ring
// flag for Attack on the stock target list.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"
#include "patch/patch_engine.h"
#include "runtime/game_thread.h"

namespace ilc::hud::rings {

constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t SITE_RING_TRIGGER = 0x2789F0;   // RG-01: `call 0x27dc10` in the stock target list
constexpr uint64_t FN_RING_TRIGGER = 0x27DC10;     // (caster, target, action, flag)
constexpr uint64_t FN_AREA_INFO = 0x31AB80;        // int (caster, target, action, info*): < 0 = no info
constexpr uint64_t FN_TARGET_LIVE = 0x273710;      // int (handle): alive, kind 1, no KO/Stone
constexpr uint64_t FN_RING_CREATE = 0x28EA20;      // node* (target, type, float radius) -> 0x2911d0
constexpr uint64_t UI_PTR = 0x209BE80;             // VA: pointer to the UI manager
constexpr uint32_t UI_AREA_LIST = 0x10F40;         // first area-ring node
constexpr uint32_t RING_CLUT = 0x48;               // u32
constexpr uint32_t RING_FLAGS = 0x50;              // u32: bit 0 live (cleared = fades and is freed)
constexpr uint32_t RING_KEY = 0x6C;                // u32 target handle, 0 once released
constexpr uint32_t RING_NEXT = 0x70;
constexpr uint32_t RING_WALK_MAX = 64;
constexpr uint32_t INFO_TYPE = 0x00;               // area info (0x18 bytes): u32 line type
constexpr uint32_t INFO_KIND = 0x08;               // u32 area kind
constexpr uint32_t INFO_RADIUS = 0x10;             // f32 radius
constexpr uint32_t INFO_BYTES = 0x40;              // it writes 0x18
constexpr uint32_t ROW_AREA = 0x06;                // action row: u8 radius
constexpr uint32_t ROW_FLAGS = 0x0C;               // bits 1, 12, 21, 24, 25 decide the area kind
constexpr uint32_t STOCK_NO_RING = 2;              // 0x27dc10's flag: set = no ring (row flag &2)

constexpr uint16_t ACTION_ATTACK = 150;
constexpr uint16_t OP_HUD_RINGS = 27;              // runtime/game_thread.h table
constexpr uint32_t JOB_TTL_MS = 250;
constexpr uint64_t REFRESH_MS = 300;               // re-asserted this often while wanted
constexpr uint32_t SEATS = 4;

enum area_kind_id : uint8_t {
    AREA_NONE = 0,
    AREA_CIRCLE = 1,     // the only kind that gets a ring
    AREA_CIRCLE_ALT = 2, // bit 21
    AREA_CONE = 3,       // bit 24 (radius, arc)
    AREA_KIND_4 = 4,     // bit 25
    AREA_KIND_5 = 5,     // no radius (or bit 12) with bit 1
};
// 0x31a990's rule.
uint8_t area_kind(uint8_t radius, uint32_t flags);

enum family_id : uint8_t {
    FAMILY_OTHER = 0,    // items, Quickenings, Summons, anything else
    FAMILY_MAGICK = 1,
    FAMILY_TECHNICK = 2,
    FAMILY_ATTACK = 3,
};
// menu::page_id.
uint8_t family_of_page(uint8_t page);
// A magick or technick, not Attack, area kind 1.
bool ring_allowed(uint16_t action, uint8_t family, uint8_t kind);
// RG-01: everything native except Attack.
bool stock_ring_allowed(uint16_t action);

struct seat_ring {
    uint32_t caster;
    uint32_t target;     // 0 = no ring wanted
    uint16_t action;
    uint8_t clut;
    uint8_t order;       // higher = aimed more recently, applied last
};
static_assert(sizeof(seat_ring) == 12, "seat_ring layout (host tests build it)");

struct rings_record {
    patch::record_head head;
    uint8_t enabled;
    uint8_t reserved[7];
    seat_ring seats[SEATS];
};
static_assert(sizeof(rings_record) == 72, "rings_record layout (host tests build it)");

struct seat_aim {
    uint8_t held;          // with an actor handle
    uint8_t mode;
    uint8_t page;          // menu::page_id
    uint8_t pending_kind;
    uint16_t action;
    uint8_t area_kind;     // AREA_NONE if unread
    uint8_t on_page;
    uint32_t caster;
    uint32_t target;
};
static_assert(sizeof(seat_aim) == 16, "seat_aim layout (host tests build it)");
// 0 = none.
uint32_t wanted_target(const seat_aim& a);

struct game_fns {
    int32_t (*area_info)(uint32_t caster, uint32_t target, uint32_t action, void* info);
    int32_t (*target_live)(uint32_t target);
    uint64_t (*create)(uint32_t target, uint32_t type, float radius);
};

bool attach(uintptr_t image_base);                    // the operation (bytes checked) and RG-01's handler
void configure_from_settings(const ilc_settings& s);
void step(uint64_t now_ms);                           // co-op thread, after the snapshot and the frontend
void stop();
void tick(bool live);                                 // UT-01: give the rings back when not wanted
void set_enabled(bool on);                            // on by default
bool enabled();

int32_t trigger_call(patch::ctx* c, uint32_t epoch);  // RG-01, at 0x27dc10's entry
// 1 = matched the record, 2 = nothing wanted (all released).
int32_t run_job(uint64_t ui_manager, uint32_t epoch);

struct counters {
    volatile uint64_t samples;
    volatile uint64_t pushed;
    volatile uint64_t push_refused;
    volatile uint64_t jobs;
    volatile uint64_t created;
    volatile uint64_t refused;         // no info, kind != 1, target not live, no node
    volatile uint64_t released;
    volatile uint64_t give_backs;
    volatile uint64_t cleave_gated;    // stock Attack hovers given the no-ring flag
};
const counters* stats();

struct applied_ring {
    uint32_t target;     // 0 = none
    uint8_t clut;
    uint8_t reserved[3];
};
struct status_view {
    uint8_t attached;    // bit 0 the operation, bit 1 RG-01
    uint8_t enabled;
    uint8_t applied;
    uint8_t reserved;
    int32_t last_job;
};
status_view status();

void test_reset();
void test_publish(const rings_record& r);
bool test_read(rings_record* out);
void test_set_image_base(uintptr_t base);
void test_set_fns(const game_fns* fns);
void test_set_attached(uint32_t mask);
void test_force_live(int32_t live);   // -1 = the real TARGETS_CARDS state
const applied_ring* test_applied();
uint32_t test_release(uint64_t ui_manager, uint32_t target);
void test_set_aims(const seat_aim* aims);   // nullptr = the live menus
int32_t test_row();

}
