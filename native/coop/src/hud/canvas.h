// HD-01 (the combat-log manager's log draw call) replays a published frame with the game's own draws, fail-open; a fault
// latches RENDER. The 32 MiB render ring wraps without failing, so a frame over budget is not drawn at all.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/detour.h"
#include "patch/patch_engine.h"

namespace ilc::hud {

constexpr uint32_t MAX_COMMANDS = 192;
constexpr uint32_t TEXT_POOL = 3072;    // encoded bytes, NUL-terminated
constexpr uint32_t TEXT_MAX = 120;
constexpr uint64_t STALE_MS = 250;
constexpr uint64_t RING_OURS_MAX = 0x80000;   // NOTADDR: 512 KiB of ring per frame for the canvas
constexpr uint64_t RING_SAFE = 0x800000;      // NOTADDR: 8 MiB = a quarter of the ring, peak traffic + ours
constexpr uint64_t RING_GAP_MS = 100;   // a longer ring delta is not one frame's traffic,
constexpr uint64_t RING_SLOW_MS = 500;  // unless the cadence is slow and steady: up to this long and at
                                        // most twice the previous spacing (down to 2 fps)

enum cmd_kind : uint8_t { CMD_NONE = 0, CMD_TEXT = 1, CMD_SPRITE = 2, CMD_BAR = 3 };

enum atlas_id : uint8_t {
    ATLAS_BATTLE_4_C = 0,
    ATLAS_PARTYTOP_4_C,
    ATLAS_PARTYTOP_8_C,
    ATLAS_BATTLE_4_P,
    ATLAS_ICONS_C,
    ATLAS_CURSOL_4_P,
    ATLAS_BT_WIN_0_C,
    ATLAS_BUTTONICON,
    ATLAS_TARGETLINE_P,   // page 0 sheet 4: cell 0 strip, cell 1 dot
    ATLAS_COUNT
};
const char* atlas_name(uint32_t atlas);

// 0x80 = 1.0 per channel (PS2 modulate), packed r | g << 8 | b << 16 | a << 24.
struct rgba {
    uint8_t r, g, b, a;
};
constexpr uint32_t pack(rgba c)
{
    return static_cast<uint32_t>(c.r) | static_cast<uint32_t>(c.g) << 8 | static_cast<uint32_t>(c.b) << 16 |
           static_cast<uint32_t>(c.a) << 24;
}
constexpr rgba WHITE = {0x80, 0x80, 0x80, 0x80};
constexpr uint8_t PALETTE_OWN = 0xFF;

struct cmd {
    uint8_t kind;
    uint8_t atlas;
    uint8_t font;      // TEXT: parameter-init font (0 = the combat log's)
    uint8_t page;
    uint8_t sheet;
    uint8_t palette;   // SPRITE: 0 = cell's own palette, else 1 + a palette of its CLUT group (0..15)
    uint16_t cell;
    int16_t x, y;      // 1920x1080 HUD authoring units
    uint16_t w, h;     // SPRITE: 0 = cell's own size; BAR: size
    uint16_t scale;    // TEXT: x100
    uint16_t text;     // TEXT: offset into the pool
    uint32_t colour;   // TEXT colour, SPRITE tint (all four vertices), BAR colour
};
static_assert(sizeof(cmd) == 24, "cmd layout");

struct frame {
    patch::record_head head;   // epoch built for; generation = build counter
    uint64_t built_ms;
    uint32_t count;
    uint32_t text_used;
    cmd cmds[MAX_COMMANDS];
    char text[TEXT_POOL];
};

// Co-op thread builder. A refused call is counted; the rest of the frame stays valid.
class canvas {
public:
    void begin(uint32_t epoch, uint64_t now_ms);
    // Unencodable characters become '?'. scale: x100.
    bool text(int16_t x, int16_t y, const char* ascii, rgba colour, uint16_t scale = 100, uint8_t font = 0);
    // palette: PALETTE_OWN, or one the atlas has in the cell's CLUT group (glow dot: 0..6, 6 = white).
    bool sprite(atlas_id atlas, uint8_t page, uint8_t sheet, uint16_t cell, int16_t x, int16_t y, rgba tint = WHITE,
                uint16_t w = 0, uint16_t h = 0, uint8_t palette = PALETTE_OWN);
    bool bar(int16_t x, int16_t y, uint16_t w, uint16_t h, rgba colour);
    const frame& view() const { return f_; }
    uint32_t refused() const { return refused_; }
    // begin() or reserve(0, 0) lifts it.
    void reserve(uint32_t commands, uint32_t text);
    uint32_t room() const { return f_.count < cmd_limit_ ? cmd_limit_ - f_.count : 0; }
    uint32_t text_room() const { return f_.text_used < text_limit_ ? text_limit_ - f_.text_used : 0; }
    uint32_t reserved_commands() const { return MAX_COMMANDS - cmd_limit_; }
    uint32_t reserved_text() const { return TEXT_POOL - text_limit_; }

private:
    frame f_;
    uint32_t refused_ = 0;
    uint32_t cmd_limit_ = MAX_COMMANDS;
    uint32_t text_limit_ = TEXT_POOL;
};

// st2e character table. Returns the length without NUL, or -1 if it does not fit `cap` with the NUL.
int32_t encode(const char* ascii, char* out, uint32_t cap, uint32_t* substituted);

void publish(const frame& f);
void withdraw();
bool latest(frame& out);   // any thread, wait-free; false if none, withdrawn or torn

// Render-ring bytes its sprites and bars allocate.
uint64_t ring_estimate(const frame& f);

bool attach(uintptr_t image_base);                  // pins checked, guard installed, HD-01 handler + after-handler
void configure_from_settings(const ilc_settings& s);  // Diagnostics test draw switch
void step(uint64_t now_ms);                         // co-op thread: test draw producer
void stop();

bool test_draw_on();

struct counters {
    uint64_t reached;          // gate open
    uint64_t drawn;
    uint64_t commands;
    uint64_t texts, sprites, bars;
    uint64_t declined_off;
    uint64_t declined_frame;
    uint64_t declined_context; // context unreadable, not the window's, faded out, or UI not ready
    uint64_t declined_budget;
    uint64_t skipped_commands; // unresolved atlas or cell; the rest drawn
    uint64_t faults;           // RENDER latched
    uint64_t published;
    uint64_t ring_gaps;        // not one frame after the last: new baseline, nothing charged
    // TSC ticks per call (h0 + h0_after, native log draw excluded).
    uint64_t hook_ticks_last;
    uint64_t hook_ticks_max;
    uint64_t hook_ticks_total;
    uint64_t hook_calls;
    uint64_t atlas_lookups;    // the atlas cache's misses
    uint64_t text_last;        // text cost is the game's font batch: CPU
    uint64_t chars_last;
    uint64_t ring_ours_last;
    uint64_t zero_output;      // sprites or bars drawn but the ring cursor did not move
    uint64_t child_space;      // the root's child space (own context had no usable matrix)
    uint64_t declined_matrix;  // also counted in declined_context
    uint64_t clips;            // 2 per replayed frame
};
const counters* stats();

struct budget_view {
    uint64_t capacity;         // end - start
    uint64_t frame_use;        // between the last two hook calls
    uint64_t peak;             // decaying
    uint64_t ours;
    uint64_t cursor;
    float matrix[16];          // for the coordinate check
    uint32_t depth;            // from the log manager to the window whose context was used
    uint32_t source;           // matrix_source
};
enum matrix_source : uint32_t {
    MATRIX_CONTEXT = 0,
    MATRIX_CHILD_SPACE = 1,    // a root's context+0xE0: the matrix it hands its children
    MATRIX_NONE = 2,           // neither usable: not drawn
};
budget_view budget();

struct status_view {
    uint8_t attached;
    uint8_t pins_ok;
    uint8_t guard_ready;
    uint8_t test_draw;
    uint8_t row_hooked;        // no HD-V gate skipped it
    uint8_t reserved[3];
};
status_view status();

int32_t h0(patch::ctx* c, uint32_t epoch);
void h0_after(patch::ctx* c, uint32_t epoch);

void test_reset();
void test_set_test_draw(bool on);
void test_set_image_base(uintptr_t base);
void test_set_pins_ok(bool ok);
void test_inject_fault(bool on);     // dereferences address 8 before drawing
void test_set_ring(uint64_t start, uint64_t end, uint64_t cursor);
int32_t test_replay(const frame& f, uint64_t context);   // guarded replay, no checks before it
// null = the game's own; the atlas cache is dropped either way.
struct test_natives {
    void* text_draw;
    void* text_params;
    void* batch_begin;
    void* batch_sprite;
    void* batch_end;
    void* bar;
    void* texture_by_name;
    void* scissor;
};
void test_set_natives(const test_natives* n);
void test_forget_atlases();
void test_produce(uint32_t epoch, uint64_t now_ms);
int32_t test_row();

}
