// Target circles off (the AoE ring stays). Site 0x28C5A0's 8-byte window is STOCK, OURS (immediate 0), VISION (Insurgent's
// Vision "No Target Circle", adopted) or FOREIGN (skipped). One locked compare-exchange of the aligned qword per write,
// so no instruction boundary moves and a concurrent writer makes it fail.
#pragma once

#include <stdint.h>

namespace ilc::hud::circles {

enum site_class : uint32_t {
    SITE_UNREADABLE = 0,
    SITE_STOCK = 1,
    SITE_OURS = 2,
    SITE_VISION = 3,
    SITE_FOREIGN = 4,
};

enum ensure_result : uint32_t {
    CIRCLES_UNKNOWN = 0,
    CIRCLES_OFF_OURS = 1,
    CIRCLES_OFF_ADOPTED = 2,   // Vision's patch or our form written elsewhere: zero writes
    CIRCLES_ON = 3,            // restored, or not wanted
    CIRCLES_FOREIGN = 4,
    CIRCLES_UNREADABLE = 5,
    CIRCLES_WRITE_FAILED = 6,  // nothing changed
};

enum restore_result : int32_t {
    RESTORE_NOTHING = 0,
    RESTORE_DONE = 1,
    RESTORE_GONE = 2,          // someone rewrote the site since: dropped
    RESTORE_FAILED = 3,
};

struct counters {
    volatile uint64_t looks;
    volatile uint64_t writes;        // apply and restore
    volatile uint64_t applied;
    volatile uint64_t restored;
    volatile uint64_t adopted;       // Vision's form, or ours not written by us
    volatile uint64_t foreign;
    volatile uint64_t write_failed;
    volatile uint64_t dropped;
};

struct status_view {
    uint32_t state;
    uint32_t site;
    uint8_t owned;       // we wrote the byte that is there now
    uint8_t reserved[7];
    uint8_t bytes[8];
};

uint32_t classify(const uint8_t window[8]);

// Game thread or the exit path. Never blocks.
uint32_t ensure_off();
int32_t restore();
bool owned();

status_view status();
const counters* stats();

void test_reset();
void test_set_site(uint64_t va);  // 0 = the game's site
void test_fail_cas(bool fail);    // the next compare-exchanges see a changed qword

}
