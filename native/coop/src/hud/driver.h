// Once per frame from the frame hook, the passes run in order: party extras, Target Info, battle log, menus last.
// An empty menu layer stamps the presenter too; stamping only with an open menu would deadlock.
#pragma once

#include <stdint.h>

#include "hud/canvas.h"
#include "hud/snapshot.h"

namespace ilc::hud::driver {

enum pass_id : uint8_t {
    PASS_PARTY = 0,
    PASS_TARGET_INFO = 1,
    PASS_LOG = 2,
    PASS_MENUS = 3,        // always last
    PASS_COUNT
};

// Couch; online is a seam.
struct pass_input {
    const hud_snapshot* snap;
    uint64_t now_ms;
    uint8_t layout;
    uint8_t reserved[7];
};
using pass_fn = void (*)(canvas& cv, const pass_input& in);

enum gate_reason : uint8_t {
    GATE_OK = 0,
    GATE_NO_SNAPSHOT = 1,  // none, withdrawn, torn, other epoch, stale, or unknown layout
    GATE_COOP_OFF = 2,
    GATE_UI_HIDDEN = 3,    // render flags bit 3 clear, or unreadable
    GATE_COUNT
};

// Off by default; on only with Developer options and the HUD test draw. Any thread.
void set_layer_enabled(bool on);
bool layer_enabled();

void attach(uintptr_t image_base);
// Cheap (no snapshot copy); counts the reason when not.
bool frame_gate(uint32_t epoch, uint64_t now_ms);

// Snapshot copied, passes run in order inside the draw guard, then the optional test frame underneath.
enum compose_result : int32_t {
    COMPOSE_OK = 0,
    COMPOSE_NO_SNAPSHOT = 1,  // torn twice, withdrawn, other epoch, stale or unknown layout
    COMPOSE_FAULTED = 2,      // RENDER latched by the caller, the stamp withdrawn here
    COMPOSE_BUSY = 3,
};
int32_t compose(uint32_t epoch, uint64_t now_ms, const frame* test_frame, const frame** out);

// When FIREWALL_MENUS is live and the menu pass completed (note_dropped first).
void presented(uint64_t now_ms);
// Withdraws the stamp so the menus idle at once.
void faulted();

struct counters {
    volatile uint64_t frames;
    volatile uint64_t declined[GATE_COUNT];
    volatile uint64_t composed;
    volatile uint64_t torn;
    volatile uint64_t pass_faults;
    volatile uint64_t stamped;
    volatile uint64_t not_stamped;     // FIREWALL_MENUS off or the menu pass did not run
    volatile uint64_t appended;
    volatile uint64_t last_stamp_ms;
    volatile uint64_t last_passes;     // bit per pass, last composed frame
    uint8_t trace[PASS_COUNT];         // last composed frame
    uint8_t traced;
    uint8_t layout;
    uint8_t reserved[2];
    volatile uint64_t kept_commands;   // last composed frame
    volatile uint64_t dropped_frames;  // a seat's open window left out
    uint16_t pass_commands[PASS_COUNT];// last composed frame
    volatile uint64_t kept_log;        // 0 or LOG_FLOOR
    volatile uint64_t menus_no_view;   // nothing stamped
    volatile uint64_t layer_off;
};
const counters* stats();

void test_reset();
// Each probed stub emits its name at a fixed spot, so the frame shows the order.
void test_set_probe(uint32_t mask);
// Dereferences address 8 before drawing; PASS_COUNT = none.
void test_inject_fault(uint32_t pass);
const char* pass_name(uint32_t pass);

}
