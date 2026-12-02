// Reduced party list (relayout.h) and target circles off (circles.h), applied by a game-thread job while RENDER is live;
// the UI tick gives both back otherwise, writing stock only over bytes it recognises. Never touches the TARGET INFO window.
#pragma once

#include <stdint.h>

#include "runtime/game_thread.h"

namespace ilc::hud::native {

constexpr uint16_t OP_HUD_NATIVE = 24;  // runtime/game_thread.h table
constexpr uint64_t RETRY_MS = 500;      // a reloaded layout is noticed within this
constexpr uint32_t JOB_TTL_MS = 500;
constexpr uint32_t EXIT_WAIT_MS = 50;   // restore_at_exit's wait for the layout state

struct counters {
    volatile uint64_t pushed;
    volatile uint64_t push_refused;
    volatile uint64_t jobs_ran;
    volatile uint64_t give_backs;     // a change was in place while not wanted
    volatile uint64_t exit_restores;
};

struct status_view {
    uint8_t attached;
    uint8_t enabled;
    uint8_t wanted;
    uint8_t reserved[5];
    uint32_t layout_state;   // relayout::layout_state
    uint32_t circles_state;  // circles::ensure_result
    uint32_t circles_site;   // circles::site_class
    int32_t last_job;        // 0 = none yet
};

// Boot, before gtq::seal.
bool attach();

void set_enabled(bool on);   // on by default
// A part that is off is given back on the next UI tick.
enum part : uint32_t { PART_SHRINK = 0x01, PART_CIRCLES = 0x02, PART_ALL = 0x03 };
void set_parts(uint32_t parts);
uint32_t parts();
bool wanted();               // set_enabled, a part on and RENDER live
status_view status();
const counters* stats();

// Co-op thread.
void step(uint64_t now_ms);
void stop();

// Game thread, every frame.
void tick(bool live);

// Cleanup thread.
void restore_at_exit();

void test_reset();
void test_force_live(int32_t live);   // -1 = the patch layer decides
void test_set_attached(bool attached);
int32_t test_run_job(uint64_t now_ms);

}
