// Main menu 3D layer through the game's own post-AA (settings menu_aa): RI-01's after-part enqueues 0x17FD70() after
// the copies, so SMAA or FXAA and the area's colour correction run before the menu UI.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::overlay::menu_aa {

namespace facts {
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t ENQUEUE = 0x17FD70;         // VA: void (): GaussianFilterObj into the ordered list
constexpr uint64_t PRECEDENT = 0x28EAF5;       // VA: the field UI's own enqueue; its call at +0x16 is 0x17FD70
constexpr uint32_t PRECEDENT_CALL = 0x16;
constexpr uint64_t PP_GLOBAL = 0x1F7F5F0;      // VA: u64 -> the post-effect manager
constexpr uint32_t PP_CC = 0x180;              // u8: colour correction (and the pass) on
constexpr uint32_t PP_BLUR = 0x19A;            // u8: scripted Gaussian blur
constexpr uint32_t PP_AA = 0x3E8;              // u8: post-AA on
constexpr uint32_t PP_AA_READY = 0x3E9;        // u8: the FXAA object loaded
constexpr uint32_t PP_CC_AT_END = 0x4A0;       // u8: colour correction moved to frame end (over the UI)
constexpr uint32_t PP_SMAA = 0x4A3;            // u8: SMAA instead of FXAA
constexpr uint32_t PP_CC_OBJECT = 0x2F8;       // u64: the colour correction shader; 0 skips it
constexpr uint64_t SCREEN_FLAG = 0x1DFE0C4;    // VA: u8, set by the field's SetScreenIndex pass; 0 skips the AA
constexpr uint64_t SETTINGS_GLOBAL = 0x1F82D20;  // VA: u64 -> the graphics settings (one dword per key)
constexpr uint32_t SET_MSAA = 0x20;
constexpr uint32_t SET_POST_AA = 0x24;         // 0 FXAA, 1 SMAA_1x
constexpr uint64_t ORDERED_LIST = 0x1F7F5E0;   // VA: u64 -> the frame's ordered list (0x18B4E0)
constexpr uint32_t LIST_MASK = 0x20;           // u32: the walk runs an object only if its mask (0x10 here) is in it
}  // namespace facts

void attach(uintptr_t image_base);
void configure_from_settings(const ilc_settings& s);   // co-op thread and the boot
uint8_t choice();                                      // ilc_menu_aa

// ---- game thread ----
// RI-01's after-part, right after the copies' batch end: enqueues the pass when the option, the pins and the gates
// allow it. The stock tail (0x17F370, then 0x1FBD80(1) and the UI) runs after it.
void after_copies();
void menu_closed();               // RI-02 outside FULLMENU: the next open logs its gates again

// ---- co-op thread ----
void step(uint64_t now_ms);       // pins and hook.log lines

// The pass's inputs, read only. A pass whose colour correction is skipped (+0x180 0, +0x2F8 null) or moved to frame
// end (+0x4A0 1) would copy a stale pp +0x290 or grade the UI: never enqueued then.
struct gates {
    uint64_t pp;
    uint8_t cc, blur, aa, aa_ready, cc_at_end, smaa, cc_object, screen;
    uint32_t msaa, post_aa;
    uint32_t read;                // every value above was readable
    uint32_t list_mask;           // the ordered list's mask at the open (logged only; enqueued counts pushes)
    uint32_t list_read;
};
bool gates_allow(const gates& g);

struct counters {
    volatile uint64_t enqueued;
    volatile uint64_t refused_pins;   // frames the option asked for the pass with a pin not stock
    volatile uint64_t refused_gates;  // frames the gates refused it
    volatile uint64_t opens;          // menu opens that logged their gates
};
const counters* stats();

struct status_view {
    uint8_t choice;
    uint8_t pins;                 // 0 unknown, 1 stock, 2 a row is not
    uint8_t pad[2];
    int32_t pin_row;              // the site row not stock, -1 none
    gates last;                   // the gates at the last open
};
status_view status();

// ---- host tests ----
void test_reset();
void test_set_base(uintptr_t image_base);
void test_force_pins(int32_t ok);              // -1 the rows; 0 / 1 forced
void test_force_gates(int32_t ok);             // -1 read them; 0 / 1 forced
void test_set_enqueue(void (*fn)());           // nullptr: the game's
void test_set_choice(uint8_t c);
gates test_read_gates();

}  // namespace ilc::overlay::menu_aa
