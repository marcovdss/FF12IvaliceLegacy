#pragma once

#include <stdint.h>

#include "hud/battle_log.h"

namespace ilc::hud::battle_log::detail {

// One writer; readers discard a torn copy (seq only grows).
struct view_slot {
    volatile uint32_t seq;
    volatile uint32_t valid;
    view value;
};
extern view_slot g_slot;
extern counters g_counters;
extern volatile uint32_t g_attached;     // LG-01's handler is set
extern volatile uint32_t g_enabled;
extern volatile uint32_t g_epoch;        // 0 none
extern volatile uint64_t g_published_ms;

void publish(const view& v);
void withdraw();

}

namespace ilc::hud::battle_log {

void ring_test_reset();   // host tests: ring and hit bracket back to empty
int32_t feed_row();
int32_t hit_row_index(uint32_t bit);   // HR-01, HR-02, HR-03, HR-05, KR-01; -1 none
void set_hit_rows(uint8_t rows);       // drops the bracket rows unless both ends act
uint8_t hit_rows();
void chain_rows(int32_t* reset, int32_t* shown);   // CH-V1 and CH-V2

}
