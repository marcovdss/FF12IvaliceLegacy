// The menu layer may own P1's frontends, open menus or ask for a Wait pause only while the overlay drew it within
// LIVE_MS, so an invisible menu never takes the buttons. Any thread; 64-bit atomics, wait-free.
#pragma once

#include <stdint.h>

namespace ilc::frontend::presenter {

constexpr uint64_t LIVE_MS = 250;
// Vanilla HUD FORCED_OFF: the vanilla HUD and battle menu come back once P1's co-op UI is missing this long.
constexpr uint64_t PRESENT_FLOOR_MS = 2000;

// Module clock, patch::now_ms().
void note_drawn(uint64_t now_ms);
// 0 = never.
uint64_t drawn_ms();
// A stamp a little ahead of `now` (another thread's clock read) counts as live.
bool live(uint64_t now_ms);

constexpr uint32_t SEATS = 4;
// Bit per seat whose open menu window that presented frame left out.
void note_dropped(uint32_t mask, uint64_t now_ms);
// Or the seat had none open there.
bool seat_shown(uint32_t seat);
// Left out of every presented frame for more than LIVE_MS.
bool seat_lost(uint32_t seat, uint64_t now_ms);

// P1's menu moves onto the overlay only after a run of presented frames and goes back to vanilla when the run breaks
// twice in a row or goes stale. A gap over RUN_GAP_MS starts a new run; note_failed breaks it at once.
constexpr uint64_t RUN_GAP_MS = 100;
void note_run(uint64_t now_ms);
void break_run();
void note_failed(uint64_t now_ms);
// gpu::DRAWN, not an empty READY frame. P1 arms only after one.
void note_gpu_drawn(uint64_t now_ms);
// Writer zeroes frames before moving since/last and sets frames last; the reader retries and reports a broken run
// after three torn reads.
struct run_view {
    uint32_t frames;       // 0 = broken
    uint32_t missed;       // frames in a row reached but not presented
    uint64_t since_ms;     // 0 = none
    uint64_t last_ms;
    uint64_t failed_ms;    // 0 = none
    uint64_t gpu_drawn_ms; // 0 = none
};
static_assert(sizeof(run_view) == 40, "run_view layout (host tests read it)");
run_view run();

// 1 = always live, 0 = never, -1 = the stamp decides.
void test_simulate(int32_t mode);
void test_reset();

}
