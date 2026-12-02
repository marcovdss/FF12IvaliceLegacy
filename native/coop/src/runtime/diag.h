// Developer diagnostics. fill() copies counters lock-free (each field one aligned load); read-only in any state.
// The UI tick times itself in TSC ticks (no import on the game thread), converted once calibrated.
// STALL_COOP_THREAD sleeps the co-op thread on its stop event; detours go stock after LIVENESS_STALE_MS, nothing latches.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "patch/patch_engine.h"

namespace ilc::diag {

constexpr uint64_t CALIBRATE_MIN_MS = 50;

void calibrate_once();                        // any thread
void note_init_thread(uint32_t thread_id);    // FF12Hinit's caller
void note_init_done_thread(uint32_t thread_id);
void note_coop_thread(uint32_t thread_id);
void note_install(const patch::report& r, uint32_t attempts);

void loop_begin();                    // the first beat's gap is measured from here
uint64_t beat_begin();                // performance counter
void beat_end(uint64_t started);
// Taken once: milliseconds (0 = none) and the request id.
uint32_t take_stall(uint32_t* request_id);
void note_stall_done(uint32_t slept_ms);

// One at a time: false while another is posted or running (the bridge answers BUSY).
bool post_stall(uint32_t ms, uint32_t request_id);
uint64_t perf_now();
uint32_t tsc_to_us(uint64_t ticks);   // 0 until calibrated
void note_bridge_call(uint32_t op, uint64_t started);
// Everything except the header and the bridge's own counters.
void fill(ilc_counters* out);

void test_reset();

}
