// The stock list [ui+0x10F00] keeps one live target circle (0x2917E0).
#pragma once

#include <stdint.h>

#include "runtime/game_thread.h"

namespace ilc::hud::target_circle {

constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t FN_REQUEST = 0x290370;        // void (u32 handle, u32 route, u16 kind); route 0 = the circle list
constexpr uint64_t FN_RETIRE = 0x290990;         // void (): fades every circle; no null check on the UI manager
constexpr uint64_t FN_CLEAR = 0x2909F0;          // void (): frees and rebuilds the list, null-checked
constexpr uint64_t FN_TARGETABLE = 0x273710;     // int (u32 handle)
constexpr uint64_t FN_IS_PARTY = 0x273880;       // int (u32 handle): one of the 4 active party members
constexpr uint64_t FN_LOOKUP = 0x3588B0;         // entry* (u32 handle), 0 when stale
constexpr uint64_t FN_CATEGORY = 0x263C20;       // int (entry*): byte +0xE & 0xF, 0 for null
constexpr uint64_t UI_PTR = 0x209BE80;           // VA: pointer to the UI manager
constexpr uint32_t UI_CIRCLE_NODE = 0x10EF0;     // u64 current circle node (0 none; 0x290990 clears it)
constexpr uint32_t UI_CIRCLE_HANDLE = 0x10F6C;   // u32 handle of the last 0x290370 request, anyone's
constexpr uint32_t UI_CIRCLE_KIND = 0x10F72;     // u16: the kind of that request
// Palette binds as [+0xD7C] + 2*[+0xD78] of targetline_p (0x28DA09); TEX0 qword +0xBD0 = [[+0xD00]+0x30] + (palette << 38)
// (0x271691). Create and retarget fill both from KIND_TABLE.
constexpr uint32_t NODE_TEX0 = 0xBD0;            // u64
constexpr uint32_t NODE_TEXTURE = 0xD00;         // u64: the texture resource
constexpr uint32_t TEXTURE_CLUT = 0x30;          // u64 in the texture resource
constexpr uint32_t NODE_VARIANT = 0xD50;         // u32: 0 = the circle draw 0x28D980
constexpr uint32_t NODE_PALETTE_ROW = 0xD78;     // u32: always 0 in the circle code
constexpr uint32_t NODE_PALETTE = 0xD7C;         // u32
constexpr uint32_t PALETTE_SHIFT = 38;
constexpr uint64_t KIND_TABLE = 0x916010;        // VA: s8[4] kind -> palette {4, 0, 1, 0}
constexpr uint32_t PALETTES = 7;                 // 0 blue 1 red 2 yellow 3 green 4 gold 5 purple 6 white
constexpr uint8_t PALETTE_NONE = 0xFF;
constexpr uint32_t NODE_HANDLE = 0xD2C;          // u32: the handle the current node shows
constexpr uint32_t NODE_STATE = 0xD54;           // u16: 3 and up = fading out (0x2917E0 then makes a new node)
constexpr uint16_t NODE_FADING = 3;
constexpr uint64_t CIRCLE_SITE = 0x28C5A0;       // VA: circles.h, read only here
constexpr uint32_t KIND_MAX = 3;

constexpr uint16_t OP_HUD_CIRCLE = 28;           // runtime/game_thread.h table
constexpr uint32_t JOB_TTL_MS = 250;
constexpr uint64_t REFRESH_MS = 300;             // re-asserted this often to undo a stock fade
constexpr uint32_t SEATS = 4;

struct seat_pick {
    uint32_t hovered;          // 0 none
    uint32_t confirmed;        // 0 none
    uint64_t hovered_since;
    uint64_t confirmed_ms;
    uint8_t hovered_ok;
    uint8_t confirmed_ok;      // a live foe still the seat's current target
    uint8_t reserved[6];
};
static_assert(sizeof(seat_pick) == 32, "seat_pick layout (host tests build it)");

constexpr uint32_t NO_SEAT = 0xFFFFFFFFu;   // NOTADDR
// Newest hover wins, else newest confirmed target; ties to the lower seat. 0 = no circle.
uint32_t choose(const seat_pick* picks, uint32_t count, uint32_t* seat_out);

// Stock rule of 0x2BF0E0: party 1; category 1, 2, 7 -> 2; 3 -> 0; else 1.
uint16_t kind_for(int32_t party, int32_t category);

bool foe_type(uint8_t type);

struct game_fns {
    void (*request)(uint32_t handle, uint32_t route, uint32_t kind);
    void (*retire)();
    void (*clear)();
    int32_t (*targetable)(uint32_t handle);
    int32_t (*is_party)(uint32_t handle);
    uint64_t (*lookup)(uint32_t handle);
    int32_t (*category)(uint64_t entry);
};

bool attach(uintptr_t image_base);     // before gtq::seal; registers only if every function's bytes match
bool active();
void set_enabled(bool on);
bool enabled();
void step(uint64_t now_ms);            // co-op thread, after the frontend
void stop();
void tick(bool live, uint32_t epoch);  // UT-01: fades ours once unwanted, clears it after an epoch change

enum job_code : int32_t {
    JOB_REQUESTED = 1,
    JOB_SUPERSEDED = 2,   // not wanted, or another handle is wanted now
    JOB_NO_UI = 3,
    JOB_REFUSED = 4,      // not targetable, stale, or a party member
    JOB_SHOWN = 5,        // the live circle is already ours on this handle
};
// Written by the tick only while the node is the live one our request made.
enum tint_act : uint8_t { TINT_NONE = 0, TINT_SEAT = 1, TINT_STOCK = 2 };
struct tint_in {
    uint64_t node;               // [ui+0x10EF0]
    uint64_t tinted;             // 0 none
    uint64_t texture;            // [node+0xD00]
    uint32_t target;             // [node+0xD2C]
    uint32_t applied;            // 0 none
    uint32_t variant;            // [node+0xD50]
    uint16_t state;              // [node+0xD54]
    uint8_t palette;             // PALETTE_NONE: none
    uint8_t reserved;
};
uint8_t tint_decide(const tint_in& in);
// UT-01 stale handler: a live node still in a seat palette gets its stock palette back.
void stale_tick();
// KIND_TABLE; kinds above 3 read as 3.
uint8_t stock_palette(uint16_t kind);
uint64_t tex0_of(uint64_t texture_clut, uint32_t palette);

int32_t run_job(uint64_t ui_manager, uint32_t handle, uint32_t epoch);

struct counters {
    volatile uint64_t samples;
    volatile uint64_t pushed;
    volatile uint64_t push_refused;
    volatile uint64_t jobs;
    volatile uint64_t requested;
    volatile uint64_t refused;
    volatile uint64_t retired;      // 0x290990 calls
    volatile uint64_t cleared;      // 0x2909F0 calls
};
const counters* stats();

struct status_view {
    uint8_t attached;
    uint8_t enabled;
    uint8_t site;          // circles::site_class of 0x28C5A0 at attach
    uint8_t kind;
    uint32_t wanted;       // 0 none
    uint32_t applied;      // 0 none
    uint32_t applied_epoch;
    int32_t last_job;
    uint32_t reserved;
};
static_assert(sizeof(status_view) == 24, "status_view layout (host tests read it)");
status_view status();

void test_reset();
void test_set_fns(const game_fns* fns);
void test_set_attached(bool on);
void test_force_live(int32_t live);              // -1 = the real TARGETS_CARDS state
void test_force_p1_owned(int32_t owned);         // -1 = firewall::menus_own_p1
void test_set_tint_ok(int32_t ok);               // -1 = the attach pins; 0 / 1 forced
void test_set_want(uint32_t handle, uint8_t palette);
bool test_tint_pinned(uintptr_t image_base);
// Returns the count.
uint32_t test_pins(uint64_t* va, uint32_t* length, uint32_t cap);
uint64_t test_tinted();
void test_tint(uint64_t ui);
void test_set_wanted(uint32_t handle);
void test_set_ui(uint64_t ui);                   // 0 = read the game's UI manager pointer
bool test_pinned(uintptr_t image_base);
uint64_t test_track(uint32_t seat, uint32_t hovered, uint64_t now_ms);


// 0x2917E0 uses only +0x10EF0, +0x10F00, +0x10FC0 and +0x10F68; the engine allocator keeps 32-bit pointers.
namespace multi {
constexpr uint64_t FN_REQUEST = 0x2917E0;        // void (ui*, u32 handle, u32 route, s32 kind)
constexpr uint64_t FN_UPDATE = 0x28C4C0;         // void (head)
constexpr uint64_t FN_REAP = 0x28C4B0;           // head (head): frees state-5 nodes from [ui+0x10FC0]
constexpr uint64_t FN_RETIRE = 0x28C4F0;         // void (head)
constexpr uint64_t FN_DRAW = 0x28C590;           // void (head)
constexpr uint64_t FN_FORMAT = 0x272470;         // void (arena, u32 size)
constexpr uint64_t TICK_MASK = 0x1E0C464;        // VA: u32, bit 2 = the circle tick
constexpr uint32_t TICK_CIRCLES = 0x04;          // NOTADDR
constexpr uint64_t DRAW_SITE = 0x28EBAE;         // VA: MC-08, `call 0x3F12D0`
constexpr uint64_t DRAW_CALLEE = 0x3F12D0;       // VA
constexpr uint32_t UI_LIST = 0x10F00;            // u64 head
constexpr uint32_t UI_ARENA = 0x10FC0;           // u64
constexpr uint32_t UI_REQUEST = 0x10F68;         // u32: bit 3 = request pending
constexpr uint32_t REQUEST_RETRY = 0x08;         // NOTADDR
constexpr uint32_t UI_TEXTURE = 0x10F50;         // u64: the shared targetline_p entry
constexpr uint32_t NODE_NEXT = 0xD70;            // u64
constexpr uint64_t ARENA_REGION = 0x10000;       // VirtualAlloc'd region
constexpr uint64_t ARENA_FLOOR = 0x4000000;      // NOTADDR: the low-region scan starts at 64 MiB
constexpr uint32_t ARENA_SIZE = 0x8000;          // 4 seats x 2 nodes x 0xDA0 fit
constexpr uint64_t ARENA_CEILING = 0xFFFFFFFF;   // NOTADDR: base + size must stay at or below
constexpr int32_t KIND = 1;
constexpr uint32_t WALK = 4;                     // nodes per list a walk reads (2 at most in practice)

struct list_fns {
    void (*request)(uint64_t ui, uint32_t handle, uint32_t route, int32_t kind);
    void (*update)(uint64_t head);
    uint64_t (*reap)(uint64_t head);
    void (*retire)(uint64_t head);
    void (*draw)(uint64_t head);
    void (*format)(uint64_t arena, uint32_t size);
};

struct seat_list {
    uint64_t cur;
    uint64_t list;
    uint8_t retry;
    uint8_t reserved[7];
};

// Fits the engine's 32-bit allocator.
bool arena_low(uint64_t base, uint64_t size);
// Walks at most WALK nodes.
bool on_list(uint64_t head, uint64_t cur);
// Saved before a seat's 0x2917E0 call and restored after it.
struct ui_fields {
    uint64_t cur, list, arena;
    uint32_t request;
    uint32_t reserved;
};
bool save_fields(uint64_t ui, ui_fields* out);
bool load_fields(uint64_t ui, const ui_fields& f);

struct multi_view {
    uint64_t arena;              // 0: no low region, per-seat circles off
    uint64_t draws;              // MC-08 calls that drew at least one seat list
    uint64_t hook_calls;
    uint64_t resets;
    uint64_t requests;
    uint8_t ready;               // arena, pins and MC-08 armed
    uint8_t nodes[SEATS];        // at the last tick
    uint8_t circles_off;         // 0x28C5A0 not stock (Vision or CIRCLES_OFF): seat lists hidden too
    uint8_t reserved[2];
};
multi_view status();
bool ready();
void publish(uint32_t seat, uint32_t handle, uint8_t palette);   // co-op thread; 0 none

void test_set_fns(const list_fns* fns);
void test_set_arena(uint64_t arena);
void test_force_ready(int32_t ready);            // -1 = arena, pins and MC-08 armed
void test_force_tick_mask(int32_t mask);         // -1 = [0x1E0C464]
void test_seat_want(uint32_t seat, uint32_t handle, uint8_t palette);
void test_seat(uint32_t seat, seat_list* out);
void test_tick(uint32_t epoch);
int32_t test_draw_hook(uint32_t epoch);          // MC-08's body
void test_reset();
}

}
