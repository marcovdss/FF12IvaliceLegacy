// Seat-coloured target lines and diamonds, drawn by the game. Line CLUT = 0x2713B0(node +0x840 type); later uses read the
// register written at 0x3F54D2 (TG-06; r15 = node, +0x810 = source). The leader arrow binds [+0x330] + 2 * [+0x32C] at
// 0x3F71A0 (TG-05). The strip's vertex colour is fixed 0xFE grey, so a seat colour must be one of targetline_p's palettes.
// WM-01 wraps overhead pass 0x2C62B0 (from 0x28EDAD); its pool holds 128 objects of 0x100, reset per frame, so ours go last.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"
#include "patch/patch_engine.h"

namespace ilc::hud::world_marks {

constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t SITE_LINE_CLUT = 0x3F54D2;      // TG-06: `mov r14d, eax; xor r8d, r8d` (eax = CLUT)
constexpr uint64_t SITE_ARROW_CLUT = 0x3F719C;     // TG-05: `mov edx, edi; mov ecx, ebx; lea r9d, [rax + r9*2]`
constexpr uint64_t SITE_OVERHEAD_CALL = 0x28EDAD;  // WM-01: `call 0x2c62b0`
constexpr uint64_t FN_OVERHEAD_PASS = 0x2C62B0;
constexpr uint64_t FN_OBJECT_ALLOC = 0x3F0040;     // obj* (pool*): null when count >= capacity
constexpr uint64_t FN_SPRITE_FRAME = 0x3F12E0;     // frame* (obj*, texture entry*, page << 8 | sheet, cell)
constexpr uint64_t FN_LIST_APPEND = 0x3F1290;      // void (list*, obj*)
constexpr uint64_t UI_ATLASES = 0x209AC30;         // VA: pointer; +0x360 = partytop_4_c's texture entry
constexpr uint32_t ATLAS_PARTYTOP = 0x360;

constexpr uint32_t LINE_SOURCE = 0x810;            // line node: u32 source actor handle
constexpr uint32_t LINE_TYPE = 0x840;              // u16 line type (1/2 foe, 3/4 party)
constexpr uint32_t ARROW_SOURCE = 0x2D0;           // arrow node: u32 source actor handle
constexpr uint8_t TYPE_PARTY = 3;
constexpr uint8_t TYPE_PARTY_SUPPORT = 4;          // action flag 0x800
// 0x2713B0 maps line type to palette: 1 -> 1 red, 2 -> 5 purple, 3 -> 0 blue, 4 -> 3 green, else 0.
constexpr uint8_t CLUT_PARTY = 0;
constexpr uint8_t CLUT_PARTY_SUPPORT = 3;
// Arrow (0x3F787C..0x3F78BF): +0x330 = 0x30BEF0(src) > 0 ? 4 : 1, +0x32C = 0. 4 gold = in range, 1 red = out of range.
constexpr uint8_t ARROW_ON = 4;
constexpr uint8_t ARROW_WARN = 1;
constexpr uint8_t CLUT_GAMBIT = 6;                 // white/silver: a party member no seat holds
constexpr uint8_t CLUT_COUNT = 7;
constexpr uint8_t CLUT_NONE = 0xFF;

constexpr uint32_t OVERHEAD_RECORDS = 0x1D70;      // manager: first overhead record
constexpr uint32_t OVERHEAD_NEXT = 0x18;           // record: next
constexpr uint32_t OVERHEAD_HANDLE = 0x10;         // record: u32 actor handle
constexpr uint32_t OVERHEAD_ANCHOR = 0x00;         // record: vec4 world anchor
constexpr uint32_t OVERHEAD_WALK_MAX = 64;         // records per frame (one per actor)
constexpr uint32_t OBJ_ANCHOR = 0x00;              // vec4 anchor (w = -1.0 as the leader marker writes)
constexpr uint32_t OBJ_COLOUR = 0x40;              // R, G, B, A as u32 (0x80 = 1.0), then the quad x0, y0, x1, y1
constexpr uint32_t OBJ_LIFT = 0x70;                // f32 screen lift (negative = up), then f32 1.0
constexpr uint32_t POOL_CAPACITY = 0x08;           // pool {u64 base, s32 capacity, s32 count}
constexpr uint32_t POOL_COUNT = 0x0C;
constexpr uint32_t FRAME_SIZE = 0x04;              // sprite frame: u32 w:12 | h:12 | palette:8
constexpr uint32_t GEM_SHEET = 0x0105;             // partytop_4_c page 1 sheet 5: gems (40 x 70)
constexpr uint32_t DIGIT_SHEET = 0x0002;           // partytop_4_c page 0 sheet 2: digits 0-9 (28 x 38)
constexpr uint8_t GEM_NONE = 0;

constexpr uint64_t DIAMOND_FADE_IN_MS = 150;
constexpr uint64_t DIAMOND_HOLD_MS = 2500;
constexpr uint64_t DIAMOND_FADE_OUT_MS = 700;
constexpr uint64_t ENGAGE_QUIET_MS = 3000;         // out of stance this long before a new stance counts as a fight start
constexpr uint32_t GEM_SCALE_PCT = 50;             // percent of the cell
constexpr uint32_t DIGIT_SCALE_PCT = 50;
constexpr int32_t DIAMOND_LIFT = -48;              // px above the overhead anchor
constexpr uint32_t ALPHA_FULL = 0x80;

constexpr uint32_t SEATS = 4;
constexpr uint32_t LINE_ENTRIES = 8;               // four seats + four party rows

enum mark_kind : uint8_t {
    MARK_NONE = 0,
    MARK_SEAT = 1,
    MARK_GAMBIT = 2,
};

struct line_entry {
    uint32_t handle;    // 0 = unused
    uint8_t kind;
    uint8_t seat;
    uint8_t clut;
    uint8_t reserved;
};
static_assert(sizeof(line_entry) == 8, "line_entry layout (host tests build it)");

struct lines_record {
    patch::record_head head;
    uint8_t enabled;
    uint8_t count;
    uint8_t reserved[6];
    line_entry entries[LINE_ENTRIES];
};
static_assert(sizeof(lines_record) == 88, "lines_record layout (host tests build it)");

// `native` unless the source is in the record, the type is a party line and `native` is still that type's party
// palette. Every other value (4 included) is preserved.
uint32_t party_clut_of_type(uint32_t type);   // CLUT_NONE for a non-party line
uint32_t line_clut(const lines_record& r, uint32_t source, uint32_t type, uint32_t native);
// ARROW_WARN is always kept; ARROW_ON and party palettes 0 and 3 take the source's palette (6 for a gambit ally).
uint32_t arrow_clut(const lines_record& r, uint32_t source, uint32_t native);
// Exact palette, else nearest (pink purple, bronze gold); never 6.
uint8_t clut_of_colour(uint8_t colour);
// Exact palettes first, then pink and bronze take the nearest palette no other seat holds.
void line_cluts(const uint8_t colours[SEATS], uint8_t out[SEATS]);
// Any thread. CLUT_NONE: none.
uint8_t seat_clut(uint32_t seat);
// 1 blue, 2 green, 3 purple, 4 red, 6 gold; pink and bronze use the grey gem 7, tinted.
uint8_t gem_cell(uint8_t colour);
// White for seats with their own gem; pink and bronze get the seat colour brightened to a 0xFF peak.
bool gem_tint(uint8_t colour, uint32_t rgb[3]);

// Alpha 0..0x80; shown_ms 0 = not shown.
uint32_t diamond_alpha(uint64_t shown_ms, uint64_t now_ms);

struct seat_input {
    uint8_t held;              // in session, a member, an actor handle
    uint8_t stance_known;
    uint8_t stance;            // actor +0x02 bit 7
    uint8_t reserved;
    uint16_t member;
    uint16_t reserved2;
    uint32_t handle;
};
static_assert(sizeof(seat_input) == 12, "seat_input layout (host tests build it)");

struct seat_track {
    uint16_t member;
    uint8_t held;
    uint8_t reserved;
    uint32_t handle;
    uint64_t shown_ms;         // 0 = not shown
};
static_assert(sizeof(seat_track) == 16, "seat_track layout");

struct trigger_state {
    uint32_t epoch;            // 0 = none yet
    uint8_t engaged;
    uint8_t reserved[3];
    uint64_t quiet_since;      // 0 = never engaged in this world
    seat_track seats[SEATS];
};
static_assert(sizeof(trigger_state) == 80, "trigger_state layout (host tests read it)");

enum trigger_bit : uint32_t {
    TRIG_FIGHT = 0x1,
    TRIG_SWAP = 0x2,
    TRIG_DROP_IN = 0x4,
    TRIG_IDENTIFY = 0x8,
};
// 4 bits per seat (seat s at bits 4s..4s+3). A new epoch's first beat is the baseline.
uint32_t trigger_step(trigger_state& st, uint32_t epoch, const seat_input in[SEATS], uint32_t identify_mask,
                      uint64_t now_ms);
void persist_step(trigger_state& st, const seat_input in[SEATS], uint64_t now_ms);

struct diamond {
    uint32_t handle;           // 0 = none
    uint8_t seat;              // 1..4
    uint8_t gem;
    uint8_t colour;            // ilc_colour, 0xFF none
    uint8_t reserved;
    uint64_t shown_ms;         // 0 = not shown
};
static_assert(sizeof(diamond) == 16, "diamond layout (host tests build it)");

struct diamonds_record {
    patch::record_head head;
    uint64_t sampled_ms;
    uint8_t enabled;
    uint8_t reserved[7];
    diamond seats[SEATS];
};
static_assert(sizeof(diamonds_record) == 96, "diamonds_record layout (host tests build it)");

struct game_fns {
    uint64_t (*alloc)(uint64_t pool);
    uint64_t (*frame)(uint64_t obj, uint64_t texture, uint32_t sheet, uint32_t cell);
    void (*append)(uint64_t list, uint64_t obj);
};

bool attach(uintptr_t image_base);                    // TG-06, TG-05 and WM-01, each row on its own
void configure_from_settings(const ilc_settings& s);
void step(uint64_t now_ms);                           // co-op thread, after the snapshot
void stop();
// On by default.
void set_lines_enabled(bool on);
void set_diamonds_enabled(bool on);
bool lines_enabled();
bool diamonds_enabled();
// Seat 0..3, shown at the next beat. Any thread.
void identify(uint32_t seat);

int32_t line_call(patch::ctx* c, uint32_t epoch);      // r15 = line node, eax = CLUT
int32_t arrow_call(patch::ctx* c, uint32_t epoch);     // rsi = arrow node, eax + 2 * r9d = CLUT
int32_t overhead_call(patch::ctx* c, uint32_t epoch);  // before the pass (rcx manager, rdx/r8 lists, r9 pool)
void overhead_after(patch::ctx* c, uint32_t epoch);    // after the pass: appends the seat objects

struct counters {
    volatile uint64_t samples;
    volatile uint64_t lines_recoloured; // given a seat or gambit CLUT
    volatile uint64_t arrows_recoloured;
    volatile uint64_t lines_unread;     // left stock
    volatile uint64_t passes_wrapped;
    volatile uint64_t objects;          // gems and numerals
    volatile uint64_t pool_full;        // pool ran out before ours were done
    volatile uint64_t no_anchor;        // visible diamonds without an overhead record
    volatile uint64_t triggers;
};
const counters* stats();

struct status_view {
    uint8_t attached;                   // bit 0 TG-06, bit 1 TG-05, bit 2 WM-01
    uint8_t lines;
    uint8_t diamonds;
    uint8_t reserved;
};
status_view status();

constexpr uint32_t OBJECTS_PER_SEAT = 2;   // a gem and its numeral

void test_reset();
void test_publish_lines(const lines_record& r);
void test_publish_diamonds(const diamonds_record& r);
bool test_read_lines(lines_record* out);
bool test_read_diamonds(diamonds_record* out);
void test_set_image_base(uintptr_t base);
void test_set_fns(const game_fns* fns);   // nullptr = the game's own
void test_set_attached(uint32_t mask);
const trigger_state* test_triggers();
int32_t test_row(uint32_t which);         // 0 TG-06, 1 TG-05, 2 WM-01
uint32_t test_identify_pending();         // bit = seat 0..3

}
