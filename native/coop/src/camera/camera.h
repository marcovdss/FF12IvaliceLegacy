// Shared camera: hooks read the published pose and collision records, fail-open, pose at most 250 ms old.
// CM-01 0x32B265: controller focus store, [rdi+0x60..0x68] = shared focus, [rdi+0x6C] = 1.0.
// CM-02..05: the four calls of collision query 0x230C00; hits inside a corridor capsule are skipped (max 24 retries).
// CM-06/07 0x32CD65 / 0x32CD79: boom multiplications of the primary rig (rsi == 0x2098060): rig boom + extra.
#pragma once

#include <stdint.h>

#include "camera/camera_math.h"
#include "patch/detour.h"

namespace ilc::camera {

constexpr uint64_t POSE_STALE_MS = 250;
constexpr double PREDICT_MAX_S = 0.050;
constexpr uint32_t MAX_RETRIES = 24;

enum record_flag : uint32_t {
    CAM_ACTIVE = 0x01,
};

// Small: mid-function bodies copy it.
struct pose_record {
    patch::record_head head;  // epoch = session epoch, flags = record_flag
    uint64_t stamp_ms;        // module clock
    float focus[3];
    float velocity[3];        // units/s
    float extra;              // added to the rig boom at CM-06/07
    uint32_t reset_epoch;
    uint32_t reserved[2];
};
static_assert(sizeof(pose_record) == 64, "pose_record layout (host tests read it)");

struct collision_record {
    patch::record_head head;
    float escape_max2;        // 0 = no focus escape
    uint32_t capsule_count;
    capsule capsules[MAX_CAPSULES];
};
static_assert(sizeof(collision_record) == 24 + 32 * MAX_CAPSULES, "collision_record layout");

void start(uintptr_t image_base);
void step(uint64_t now_ms);
void stop();  // withdraws both records

// Any thread.
void request_reset();  // resets in place at the next step

bool attach();  // boot: registers and arms CM-01..07

struct counters {
    volatile uint64_t steps;
    volatile uint64_t active_steps;
    volatile uint64_t resets;
    volatile uint64_t focus_written;     // CM-01
    volatile uint64_t zoom_applied;      // CM-06/07
    volatile uint64_t zoom_yielded;      // CM-06/07: on a wall or not the primary rig
    volatile uint64_t queries;           // CM-02..05 query calls
    volatile uint32_t hits[4];           // [0] internal, [1] retries, [2] exhausted, [3] external
    volatile uint64_t focus_internal;
    volatile uint64_t latch_activations; // would have suppressed; not applied
    volatile uint64_t stale;             // pose older than POSE_STALE_MS
};
const counters* stats();

struct debug_view {
    uint32_t active;
    uint32_t pending_samples;
    uint32_t roles;
    uint32_t capsules;
    double extra;
    double native_boom;
    double orbit_hold;
    controller ctl;
};
void test_debug(debug_view* out);

patch::record_slot<pose_record>& pose_slot();
patch::record_slot<collision_record>& collision_slot();
void test_reset();
int32_t cm01(patch::ctx* c, uint32_t epoch);
int32_t collision(patch::ctx* c, uint32_t epoch);
int32_t cm06(patch::ctx* c, uint32_t epoch);
int32_t cm07(patch::ctx* c, uint32_t epoch);
void* cm07_thunk();

}
