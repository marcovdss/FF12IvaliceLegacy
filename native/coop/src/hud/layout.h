// Couch layout in 1920x1080 authoring units. Target Info and the log share one header line and drop by BOSS_SHIFT
// under the native boss gauge. Pure; any thread.
#pragma once

#include <stdint.h>

#include "hud/snapshot.h"

namespace ilc::hud::layout {

struct zone {
    int16_t x, y, w, h;
};

enum corner_id : uint8_t {
    CORNER_TARGET_INFO = 0,   // top-left
    CORNER_LOG = 1,           // top-right
    CORNER_P1_MENU = 2,       // bottom-left
    CORNER_PARTY = 3,         // bottom-right
    CORNER_COUNT
};

constexpr int16_t AUTHOR_W = 1920;
constexpr int16_t AUTHOR_H = 1080;
// Authoring units.
constexpr int16_t BOSS_SHIFT = 54;
constexpr int16_t TEXT_FLOOR_PX = 13;      // smallest physical text height, at the smallest screen
constexpr int16_t FONT_HEIGHT = 26;        // native line height at scale 100

constexpr zone TARGET_INFO_ZONE = {16, 16, 480, 360};   // everything the expanded Target Info can show
constexpr zone LOG_ZONE = {1360, 16, 544, 680};        // the battle log expanded to 20 lines

bool boss_gauge(const hud_snapshot& s);
int16_t header_dy(uint8_t mode, bool boss);             // 0, or BOSS_SHIFT under the boss gauge
// Zones the menus keep clear of. The Target Info zone moves with its header; the log zone stays put.
zone target_info_zone(uint8_t mode, bool boss);
zone log_zone(uint8_t mode, bool boss);
// 20 without the boss gauge.
uint32_t log_lines(int16_t dy, uint32_t pitch, int16_t lines_dy, uint32_t want);
// Pixels, rounded down, with the HUD's uniform 16:9 letterboxed scale.
int32_t text_px(uint16_t scale, uint32_t screen_w, uint32_t screen_h);

// Player 1's menu at its tallest, the party list for `rows`.
void corners(uint8_t mode, bool boss, uint32_t rows, bool reduced, zone out[CORNER_COUNT]);

}
