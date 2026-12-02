// configure() turns hud_enabled and hud_elements into each element's own switch. The co-op battle menus are not part of it.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::hud::battle_hud {

constexpr uint32_t ALL_ELEMENTS = static_cast<uint32_t>(ILC_ENUM_OR(ILC_HUD_ELEMENTS));
constexpr uint64_t REPORT_MS = 1000;   // how often the frame hook's call bytes are checked

// hud_elements & every defined bit, or none while hud_enabled is 0.
uint32_t effective_elements(const ilc_settings& s);

enum call_class : uint8_t {
    CALL_UNREADABLE = 0,
    CALL_STOCK = 1,     // E8 to the log draw: nothing hooked it
    CALL_OTHER = 2,     // E8 elsewhere (with HD-01 hooked: the call island)
    CALL_NOPS = 3,      // NOP forms filling the five bytes (Vision's "No Combat Log")
    CALL_FOREIGN = 4,
};
uint8_t classify_call(const uint8_t bytes[5], uint64_t site, uint64_t log_draw);
// drawing: the frame hook attached and RENDER live.
uint8_t report_from(uint8_t call, bool row_hooked, uint32_t layout_state, uint32_t circles_site, bool drawing);

void attach(uintptr_t image_base);                    // where the frame hook's call is
void configure_from_settings(const ilc_settings& s);
void step(uint64_t now_ms);                           // co-op thread: Identify presses, the report
void stop();
uint32_t elements();
uint8_t report();                                     // any thread; 0 before attach

struct counters {
    volatile uint64_t configured;
    volatile uint64_t identifies;
    volatile uint64_t identify_off;   // dropped: diamonds off
    volatile uint64_t reports;
};
const counters* stats();

void test_reset();
void test_set_call_bytes(const uint8_t* bytes);       // nullptr = the live ones
void test_report_now();
uint32_t test_identify_pending();

}
