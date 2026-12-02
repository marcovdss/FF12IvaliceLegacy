// Guest "!" prompts drawn by the game. The overhead pass 0x2C62B0 draws P1's prompt via `call 0x2C7F90` at 0x2C6352;
// IX-21 appends one object per guest from the frame's own pool and list B (reset every frame), writing no game state.
// If another mod rewrote the call there is no guest prompt.
#pragma once

#include <stdint.h>

#include "interaction/interaction.h"
#include "patch/detour.h"

namespace ilc::interaction::prompt {

// ---- game facts (VAs at the pinned base 0x120000) ----------------------------------------------------------------
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t SITE_PROMPT_CALL = 0x2C6352;    // IX-21: `call 0x2c7f90` in the overhead pass (its only caller)
constexpr uint64_t FN_PROMPT_DRAW = 0x2C7F90;      // P1's prompt drawer (manager, widget, list B, pool, list D)
constexpr uint64_t FN_OBJECT_ALLOC = 0x3F0040;     // obj* (pool*): null when count >= capacity
constexpr uint64_t FN_LIST_APPEND = 0x3F1290;      // void (list*, obj*)
constexpr uint64_t FN_OVERHEAD_SPRITE = 0x2C69A0;  // void (record*, obj*, frame*, s16 alpha, u32 rgba, texture*)
constexpr uint64_t FN_KEY_EVAL = 0x2C6DC0;         // void (out[6], keys*, i32 count, i32 time)
constexpr uint64_t FN_VEC_SCALE = 0x2708B0;        // void (float dst[4], const float src[4], float s): xyz scaled
constexpr uint64_t FN_BATTLE_TEXTURE = 0x35D3D0;   // texture* (): [[0x209ac30] + 0x350], battle_4_p
constexpr uint64_t UI_ATLASES = 0x209AC30;         // VA: UI texture entries
constexpr uint32_t ATLAS_BATTLE = 0x350;           // battle_4_p's texture entry
constexpr uint64_t KEYS_OUTER = 0x916E10;          // .rdata: level 1 pop, 5 keys of 8 bytes
constexpr uint64_t KEYS_INNER = 0x916E40;          // .rdata: levels 2/3 bob, 10 keys
constexpr uint32_t KEYS_OUTER_COUNT = 5;
constexpr uint32_t KEYS_INNER_COUNT = 10;
constexpr uint64_t FRAME_DELTA = 0x916F00;         // .rdata: s8 per level 1..3 past the sheet's first frame (1, 0, 2)
constexpr uint64_t LIFT_TARGET = 0x1E0CF38;        // .data: s8, end of the lift and label curves (-17 in the file)
constexpr uint64_t UI_HEIGHT = 0x1E0C1DC;          // .data: i32; ui_scale = it / 448.0 (0x24aba0)
constexpr float UI_HEIGHT_REF = 448.0f;            // NOTADDR: 0x8c5b44
// Marker y = ui_scale * label.y + lift.y + pop.y; label y = ui_scale * label.y + lift.y.

// Label ("A Open"): built by setter 0x2C64C0 into a text node (text at +0x130), appended by the drawer to list D.
constexpr uint64_t FN_MESSAGE = 0x2F9860;          // char* (u32 id): system message lookup
constexpr uint32_t LABEL_MESSAGE = 0x46D8;         // NOTADDR: the label's prefix message id
constexpr uint64_t BUTTON_CONFIG = 0x1E0CED4;      // .data: u32, P1's confirm-button glyph setting
constexpr uint8_t GLYPH_CODE = 0x0F;               // button-glyph control code, then '<' and two bytes
constexpr uint8_t GLYPH_KIND = 0x3C;
constexpr uint64_t FN_TEXT_INIT = 0x2B3400;        // void (node*, text*, resource): node defaults + text + font kind
constexpr uint64_t FN_TEXT_MEASURE = 0x29CD00;     // void (text*, u64 0, float scale, i32* w, i32* h)
constexpr uint64_t FN_TEXT_APPEND = 0x3F14D0;      // void (list D*, node*)
constexpr uint64_t FN_USABLE = 0x3DF6F0;           // i32 (u32 handle): 0 -> label drawn grey
constexpr uint32_t NODE_SIZE = 0x1E0;              // the widget's size; the text node is its start
constexpr uint32_t NODE_TEXT = 0x130;              // label string, 0x80 bytes
constexpr uint32_t LABEL_MAX = 0x80;
constexpr uint32_t NODE_RGBA = 0x30;               // u8 r, g, b, a
constexpr uint32_t NODE_ANCHOR = 0xD0;             // vec4 anchor copied from the marker object, w at +0xdc
constexpr uint32_t NODE_OFFSET = 0xF0;             // s16 x, y offsets, then u16 width, height
constexpr uint32_t ARG5 = 0x28;                    // at the drawer's entry: [rsp + 0x28] = list D
constexpr uint8_t LABEL_WHITE = 0x80;
constexpr uint8_t LABEL_GREY = 0x40;
constexpr uint64_t FRAME_DIVISOR = 0x1DFE0B4;      // .data: u32, divides every per-frame time step (1 in the file)

constexpr uint32_t OVERHEAD_FADE = 0x1D78;         // s16 fade of every overhead mark (0x80 = full)
constexpr uint32_t OVERHEAD_RECORDS = 0x1D70;      // first overhead record
constexpr uint32_t OVERHEAD_NEXT = 0x18;           // record: next
constexpr uint32_t OVERHEAD_HANDLE = 0x10;         // u32 actor handle
constexpr uint32_t OVERHEAD_WALK_MAX = 64;
constexpr uint32_t TEX_RESOURCE = 0x20;            // resource; its header is resource + 0x30
constexpr uint32_t RES_HEADER = 0x30;
constexpr uint32_t HDR_FRAMES = 0x10;              // u16 offset of the frame table (8-byte frames)
constexpr uint32_t HDR_SHEETS = 0x14;              // u16 first frame per sheet
constexpr uint32_t RES_SHEET_INDEX = 0x44;         // u16 sheet index the drawer uses (= header +0x14)
constexpr uint32_t OBJ_QUAD = 0x50;                // f32 x0, y0, x1, y1 screen offsets
constexpr uint32_t RGBA_WHITE = 0x80808080;        // NOTADDR: 0x80 = 1.0 per channel

// The drawer's time constants (0x2c6be0) and limits.
constexpr uint32_t FADE_STEP = 0x20;
constexpr uint32_t POP_STEP = 0x10;
constexpr uint32_t LIFT_STEP = 0x20;
constexpr uint32_t LABEL_STEP = 0x20;
constexpr uint32_t FADE_FULL = 0x80;
constexpr uint32_t TIME_END = 0x100;
constexpr uint32_t LEVEL_MAX = 3;
constexpr uint64_t ANIM_IDLE_RESET_MS = 250;       // no update this long (record withdrawn): start over

struct prompt_seat {
    uint32_t actor;    // its overhead record is found by it
    uint32_t object;   // a new object pops the marker again
    uint8_t level;     // 0 none, 1 the "!", 2..3 usable
    uint8_t seat;      // 1..ACTIVE_SEATS-1
    uint16_t reserved;
    uint32_t reserved2;
    uint64_t text;     // the object's name: a game pointer, read through the probe
    uint64_t resource; // the label's font kind
};
static_assert(sizeof(prompt_seat) == 32, "prompt_seat layout (host tests build it)");

struct prompt_record {
    patch::record_head head;   // epoch = session epoch
    uint32_t visible;          // bit k: seats[k] has a level
    uint32_t reserved;
    prompt_seat seats[SLOTS];
};
static_assert(SLOTS == 3 && sizeof(prompt_record) == 120, "prompt_record layout (host tests build it)");

// 1..3 as is; 0 and anything above 3 (a woken mimic's 10) draw none.
uint32_t level_of(uint32_t state);
// A usable level drops to the "!" while it could not be used now.
uint32_t shown_level(uint32_t level, bool can_use_now);
// Drops to the "!" for an object that animates P1's leader (not a chest) while the leader is busy.
uint32_t seat_level(uint32_t state, bool chest, bool leader_free);
// [message 0x46d8] + {0x0F, '<', glyph pair} + name, at most LABEL_MAX - 1 bytes. False when it does not fit or has no name.
bool label_string(const uint8_t* prefix, uint32_t prefix_len, uint32_t button_config, const uint8_t* name,
                  uint32_t name_len, uint8_t out[LABEL_MAX], uint32_t* out_len);

// Game thread.
struct anim {
    uint32_t actor;
    uint32_t object;
    uint8_t level;      // 0 = nothing
    uint8_t leaving;    // fading out after the record said none
    uint16_t fade;      // 0..FADE_FULL
    uint16_t pop;       // 0..TIME_END, key table time
    uint16_t lift;      // 0..TIME_END
    uint16_t label;     // 0..TIME_END; rises while a label is wanted
    uint16_t reserved;
    uint64_t seen_ms;   // module clock
};
static_assert(sizeof(anim) == 32, "anim layout (host tests read it)");

// As 0x2C64C0 sets a level and 0x2C6BE0 ticks it; divisor 0 is taken as 1. True while something is drawn.
bool anim_step(anim& a, uint32_t actor, uint32_t object, uint32_t level, bool labelled, uint32_t divisor,
               uint64_t now_ms);

// Relocated, or the host test's doubles.
struct game_fns {
    uint64_t (*alloc)(uint64_t pool);
    void (*append)(uint64_t list, uint64_t obj);
    void (*sprite)(uint64_t record, uint64_t obj, uint64_t frame, int32_t alpha, uint32_t rgba, uint64_t texture);
    void (*eval)(uint8_t* out, uint64_t keys, int32_t count, int32_t time);
    void (*scale)(float* dst, const float* src, float s);
    uint64_t (*message)(uint32_t id);
    void (*text_init)(uint64_t node, uint64_t text, uint64_t resource);
    void (*measure)(uint64_t text, uint64_t zero, float scale, int32_t* w, int32_t* h);
    void (*text_append)(uint64_t list, uint64_t node);
    int32_t (*usable)(uint32_t handle);
};

// The marker's pins decide whether IX-21 arms; the label's pins only decide the button label.
bool attach(uintptr_t image_base);
bool attached();

struct status_view {
    uint8_t attached;         // the marker's pins matched and the row is armed
    uint8_t marker_pins;
    uint8_t label_pins;       // guests' button labels are drawn
    uint8_t gate_open;        // installed, armed, live, MOVEMENT
    uint32_t row;
    uint64_t first_mismatch;  // VA of the first mismatching pin, 0 = none
    uint64_t first_bytes;     // little-endian, 0 = none or unreadable
};
status_view status();
// Co-op thread; withdraw() on stop or a lost world.
void publish(const prompt_record& r);
void withdraw();

int32_t prompt_call(patch::ctx* c, uint32_t epoch);    // before the drawer (rcx manager, r8 list B, r9 pool)
void prompt_after(patch::ctx* c, uint32_t epoch);      // after it: the guests' markers

struct counters {
    volatile uint64_t published;
    volatile uint64_t passes_wrapped;
    volatile uint64_t objects;
    volatile uint64_t pool_full;        // pool ran out before ours were done
    volatile uint64_t no_anchor;        // no overhead record for the guest
    volatile uint64_t no_texture;       // battle_4_p not loaded
    volatile uint64_t labels;
    volatile uint64_t labels_built;
    volatile uint64_t no_label;         // no name, too long, or no list D
};
const counters* stats();

void test_reset();
void test_set_image_base(uintptr_t base);
void test_set_fns(const game_fns* fns);    // nullptr = the game's own
void test_set_attached(bool on);
bool test_read(prompt_record* out);
const anim* test_anims();                  // SLOTS entries
const uint8_t* test_node(uint32_t slot);   // NODE_SIZE bytes
int32_t test_row();

}
