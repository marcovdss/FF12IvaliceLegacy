// No game memory or threads. Constants are the tuned reference values.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::camera {

struct vec3 {
    double x, y, z;
};

struct tuning {
    double target_height = 1.30;
    double centre_deadzone = 0.03;
    double vertical_deadzone = 0.10;
    double vertical_upper_bias = 0.85;
    double centre_settle_seconds = 0.30;
    double velocity_filter_seconds = 0.12;
    double lead_seconds = 0.12;
    double max_lead = 0.90;
    double separation_deadzone = 4.0;
    double zoom_per_unit = 1.05;
    double max_extra_distance = 24.0;
    double zoom_out_seconds = 0.10;
    double zoom_in_seconds = 0.42;
    double vertical_separation_cap = 6.0;
    double vertical_separation_weight = 0.30;
    double maximum_sample_speed = 30.0;
    double position_sample_epsilon = 0.0005;
    double velocity_sample_stale_seconds = 0.09;
    double collision_enter_pressure = 0.75;
    double collision_hold_seconds = 0.45;
    double collision_recover_units_per_second = 6.0;
    double native_wall_hold_seconds = 0.08;
    double native_wall_recover_units_per_second = 16.0;
    double native_wall_release_distance = 1.5;
    double collision_active_pressure = 0.15;
    double collision_enter_ratio = 0.16;
    double collision_active_ratio = 0.08;
    double collision_minimum_boom = 1.0;
    double collision_backoff_units = 0.75;
    double vertical_rise_settle_seconds = 0.18;
    double vertical_fall_settle_seconds = 0.08;
    double terrain_transition_vertical_speed = 0.45;
    double terrain_transition_full_vertical_speed = 1.20;
    double terrain_transition_blend_rise_seconds = 0.015;
    double terrain_transition_blend_fall_seconds = 0.24;
    double terrain_transition_lead_scale = 0.10;
    double terrain_transition_deadzone = 0.035;
    double terrain_transition_horizontal_settle_seconds = 0.18;
    double terrain_transition_vertical_settle_seconds = 0.10;
    double internal_collision_corridor_radius = 5.0;
    double internal_collision_vertical_radius = 3.25;
    double internal_collision_corridor_length = 16.0;
    double internal_collision_min_separation = 6.0;
    double internal_collision_radius_boom_ratio = 0.75;
    double internal_collision_min_boom = 8.0;
    double internal_collision_boom_release = 6.0;
    double internal_latch_recent_seconds = 0.16;
    double internal_latch_max_suppression_seconds = 0.45;
    double internal_latch_collapse_ratio = 0.28;
    double internal_latch_recover_ratio = 0.92;
    double focus_collision_escape_min_actor_distance = 1.25;
    double focus_collision_escape_max_hit_distance = 5.30;
    double native_seed_max_distance = 16.0;
};

constexpr uint32_t MAX_MEMBERS = ILC_SEATS;  // arrays; at most ILC_ACTIVE_SEATS_MAX are filled
constexpr uint32_t MAX_CAPSULES = ILC_ACTIVE_SEATS_MAX * (ILC_ACTIVE_SEATS_MAX - 1) / 2;  // every pair

struct member {
    uint32_t seat;       // with actor_key, the velocity history's key
    uint32_t actor_key;  // a seat that changes body starts a fresh history
    vec3 position;
};

// 0 = unknown: the seat alone keys the history.
constexpr uint32_t actor_key_of(uint64_t actor)
{
    return actor == 0 ? 0u : (static_cast<uint32_t>(actor ^ (actor >> 32)) | 1u);
}

struct frame {
    vec3 focus;
    double extra_distance;
    double effective_separation;
    vec3 lead;
    vec3 focus_velocity;
    uint32_t reset_epoch;
};

struct seat_history {
    uint8_t known;
    uint8_t reserved[3];
    uint32_t actor_key;  // the body this history was measured on
    vec3 previous;
    double age;
    vec3 velocity;
};

struct controller {
    tuning t;
    uint32_t reset_epoch;
    uint8_t has_focus;
    uint8_t moving;
    uint8_t reserved[2];
    vec3 focus;
    vec3 focus_velocity;
    seat_history seat[MAX_MEMBERS];
    vec3 filtered_velocity;
    double extra_distance;
    double terrain_blend;
    // limiter
    uint8_t cap_known;
    uint8_t collision_active;
    uint8_t wall_latched;
    uint8_t anchor_known;
    uint8_t reserved2[4];
    double collision_cap;
    double collision_correction;
    double collision_hold;
    double wall_extra;
    double wall_clear_age;
    vec3 wall_anchor;
    double last_output_extra;
};

void reset(controller& c);  // renderer and hooks snap instead of flying in
// Centroid X/Z; Y = mean + bias * (highest - mean) + target height.
vec3 focus_target(const tuning& t, const member* m, uint32_t n);
double widest_separation(const member* m, uint32_t n);
// dt clamped to 1..50 ms. n = 0 keeps the last focus.
frame update(controller& c, const member* m, uint32_t n, double dt);
// The collision limiter's allowance; auto-orbit off.
double limited_extra(controller& c, double actual_boom, double native_boom, double dt, bool new_native_sample,
                     bool native_back_on_wall, bool allow_limiter, bool wall_release_requested);
// Area-entry readiness; -1 if not finite.
double native_focus_distance(const tuning& t, const vec3& native_focus, const member* m, uint32_t n);

struct latch_guard {
    uint8_t have_counters;
    uint8_t suppressing;
    uint8_t have_reference;
    uint8_t reserved;
    uint32_t previous[4];
    double recent_internal;
    double suppression;
    double reference;
};
struct latch_decision {
    uint8_t suppress;
    uint8_t activated;
    uint8_t released;
    uint8_t reserved;
    double restored_boom;  // valid while suppress
};
void reset(latch_guard& g);
latch_decision observe(latch_guard& g, const tuning& t, const uint32_t counters[4], double native_boom,
                       bool back_on_wall, double dt);

struct capsule {
    float a[3];
    float b[3];
    float horizontal_r2;
    float vertical_r2;
};
static_assert(sizeof(capsule) == 32, "capsule layout (the collision record)");
// Pairs at least min_separation apart; none while the native boom is below the gate (8.0 on, 6.0 off).
// native_boom < 0 = unknown.
uint32_t corridor(const tuning& t, const member* m, uint32_t n, double native_boom, bool previously_active,
                  capsule out[MAX_CAPSULES]);
// 0 when the escape does not apply.
float focus_escape(const tuning& t, const member* m, uint32_t n, const vec3& camera_focus);
// Single precision, as the game's floats.
bool inside_capsule(const capsule& c, const float hit[3]);

}
