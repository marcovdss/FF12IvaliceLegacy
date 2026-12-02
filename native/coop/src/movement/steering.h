// Pure steering maths. The leader's command (physics +0xD0) follows the stick: none up to 0.40, a short rise, 1/3 of
// the run step from 0.55, full from 0.92. Guests share it so they never outrun the leader. Headings: atan2(x, z), 0 = +Z.
#pragma once

#include <stdint.h>

namespace ilc::movement {

constexpr double PI = 3.14159265358979323846;

// Physics command per frame, as the game issues it for the leader.
constexpr double RUN_STEP = 0.10;
constexpr double ARMED_RUN_STEP = 1.0 / 12.0;  // weapons drawn
constexpr double WALK_STEP = 0.04;             // walk/run toggle

constexpr double STICK_WALK_START = 0.40;
constexpr double STICK_WALK_FULL = 0.55;       // flat walk up to the run threshold
constexpr double STICK_RUN_START = 0.92;
constexpr double STICK_WALK_SHARE = 1.0 / 3.0;

constexpr double TURN_DEGREES_PER_FRAME = 13.63;                           // measured on the leader
constexpr double TURN_RATE = TURN_DEGREES_PER_FRAME * 60.0 * PI / 180.0;  // radians per second
constexpr double ACTION_TURN_RATE = 25.0;                                  // execution motions snap harder
constexpr double DT_MAX = 0.050;                                           // seconds: a stall never turns more

// Larger yaw jumps need CAMERA_CONFIRM samples, so a cut or torn matrix read does not swing everyone's controls.
constexpr double CAMERA_YAW_MAX_STEP = 0.35;
constexpr uint32_t CAMERA_CONFIRM = 3;
constexpr double CAMERA_ORTHO_TOLERANCE = 0.02;

// (-PI, PI].
double wrap(double radians);

double stick_share(double strength);

// Forward and right as (x, z) unit vectors.
struct basis {
    double fx, fz;
    double rx, rz;
};
// Forward +Z, right -X: what the view matrix gives for a camera at yaw PI.
basis default_basis();

struct steer_result {
    uint8_t moving;
    uint8_t reserved[7];
    double heading;      // valid when moving
    double magnitude;    // 0 when not moving or below the walk threshold
};

// forward/right: -1..1. armed: weapon out, running is slower. allowed false: nothing is requested.
steer_result steer(double forward, double right, const basis& b, bool walk, bool armed, bool allowed);

// dt clamped to 0..DT_MAX, the shorter way round.
double turn_toward(double visual, double target, double rate, double dt);

// From the game's row-major 4x4 view matrix, with the jump filter.
struct camera_filter {
    double pending_heading;
    uint32_t pending_count;  // 0 = nothing pending
    uint32_t reserved;
};
// `previous` unless the matrix is a finite rotation and the yaw is close or the jump held for CAMERA_CONFIRM samples.
basis basis_from_view(const float view[16], const basis& previous, camera_filter& filter, bool* accepted);

}
