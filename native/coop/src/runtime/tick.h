// UT-01: the only place game functions run, and the settings safe point. CORE, so it runs in DRY too.
// Applies staged settings and masks (try-locks, retried next frame), switches to LIVE once after the first applied
// record, then runs Wait and drains the job queue (DRY flushes it). The stock call runs exactly once; re-entry is stock.
#pragma once

#include <stdint.h>

#include "patch/patch_engine.h"

namespace ilc::tick {

struct counters {
    volatile uint64_t ticks;
    volatile uint64_t reentered;
    volatile uint64_t settings_applied;
    volatile uint64_t safe_point_busy;  // bridge lock taken
    volatile uint64_t mask_applied;
    volatile uint64_t mask_deferred;    // patch-layer lock taken, retried
    volatile uint64_t jobs_drained;     // LIVE
    volatile uint64_t jobs_flushed;     // DRY
    volatile uint64_t last_tick_ms;     // module clock
    volatile uint64_t stale_releases;
    volatile uint64_t stale_ticks;
    volatile uint64_t live_switches;    // 0 or 1 per process
    volatile uint64_t live_deferred;    // patch-layer lock taken, retried
    volatile uint64_t live_at_ms;       // 0 = still DRY
    volatile uint64_t max_ticks;        // TSC ticks, stock call excluded
    volatile uint64_t spent_ticks;      // TSC ticks, stock call excluded
};

int32_t ut01(patch::ctx* c, uint32_t epoch);

// Also takes the safe point over from the bridge's debug op. False without a PATCH row named UT-01.
bool attach();

int32_t ut01_row();
const counters* stats();

void test_reset();
int32_t test_run_stale(uint32_t epoch);

}
