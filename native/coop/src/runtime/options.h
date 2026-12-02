// Player options packed in one 64-bit word so any thread reads a consistent set with one atomic load.
// The arm mask asks for every subsystem less subsystems_disarm (developer = 1 only) and CAMERA while shared_camera is 0.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::options {

constexpr uint32_t ALL_SUBSYSTEMS = static_cast<uint32_t>(ILC_ENUM_OR(ILC_SUBSYSTEMS));

constexpr uint32_t effective_subsystems(const ilc_settings& s)
{
    uint32_t mask = ALL_SUBSYSTEMS;
    if (s.developer != 0) {
        mask &= ~(s.subsystems_disarm & ALL_SUBSYSTEMS);
    }
    if (s.shared_camera == 0) {
        mask &= ~static_cast<uint32_t>(ILC_SUBSYS_CAMERA);
    }
    return mask;
}

struct view {
    uint8_t shared_camera;
    uint8_t guest_interactions;  // doors, chests, crystals, NPCs and shops
    uint8_t town_view;
    uint8_t wait_pause;
    uint8_t guest_pause;         // guests may pause and open the Party menu
    uint8_t log_lines_compact;   // 1..ILC_LOG_LINES_COMPACT_MAX
    uint8_t log_lines_expanded;  // 5..ILC_LOG_LINES_MAX
    uint8_t log_fade_s;          // 3..15
};
static_assert(sizeof(view) == 8, "one 64-bit word");

// Out-of-range values fall back to the defaults.
view from_settings(const ilc_settings& s);

// Co-op thread and boot.
void configure_from_settings(const ilc_settings& s);

// Any thread.
view current();
bool guest_interactions();
bool guest_pause();
uint8_t town_view();
uint8_t wait_pause();

// reset() returns to the native defaults.
void test_set(const view& v);
void test_reset();

}
