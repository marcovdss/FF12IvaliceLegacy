// FFXII_TZA.exe 1.0.4.0: VAs at image base 0x120000.
#pragma once

#include <stdint.h>

namespace ilc::growth::facts {

constexpr uintptr_t IMAGE_VA = 0x120000;            // VA: the fixed image base

// The level-up loop 0x30C650(keep, target, flags): r13d = ~(flags >> 1) & 1, so init 0x30C470 (flags 2) replays
// with r13d = 0 and every live caller (flags 0 or 1) has r13d = 1. rdi = keep, rbp = its section 16 template row.
constexpr uintptr_t LOOP = 0x30C650;                // VA
constexpr uintptr_t PRE_STEP = 0x30C723;            // VA: GA-01, before the HP/MP/stat helpers, level still old
constexpr uintptr_t POST_STEP = 0x30C7A7;           // VA: GA-02, accumulators stepped, level not yet incremented
constexpr uintptr_t STAT_STEP = 0x2F9BD0;           // VA: acc + (float)mod * 0.0078125f, above 100.0 set to 99.99999

// Party records: keep(id) = [KEEP_BASE_PTR] + KEEP_FIRST + id * KEEP_STRIDE (getter 0x320A40).
constexpr uintptr_t KEEP_BASE_PTR = 0x2EBF190;      // VA
constexpr uint32_t KEEP_FIRST = 0x08;
constexpr uint32_t KEEP_STRIDE = 0x1C8;
constexpr uint32_t K_ID = 0x04;                     // u8 member id, the template row
constexpr uint32_t K_KIND = 0x05;                   // u8, 0 for party members
constexpr uint32_t K_HP_ACC = 0x08;                 // u32
constexpr uint32_t K_MP_ACC = 0x0C;                 // i16
constexpr uint32_t K_STR_ACC = 0x10;                // f32 x4: Str, Mag, Vit, Spd
constexpr uint32_t K_ACC_SPAN = 0x20 - K_HP_ACC;
constexpr uint32_t K_LEVEL = 0x1C2;                 // u8
constexpr uint32_t K_JOB1 = 0x1C3;                  // u8 native job slot, 0xFF none
constexpr uint32_t K_JOB2 = 0x1C4;

// Section 16 template row.
constexpr uint32_t T_FIRST = 0x16;
constexpr uint32_t T_HP = 0x16;                     // u16 base HP
constexpr uint32_t T_HP_EXT = 0x18;
constexpr uint32_t T_HP_MULT = 0x19;
constexpr uint32_t T_MP = 0x1A;                     // u16 base MP
constexpr uint32_t T_MP_MULT = 0x1D;
constexpr uint32_t T_STR = 0x1E;                    // base, then the modifier at +1; Mag +0x21, Vit +0x24, Spd +0x27
constexpr uint32_t T_STAT_STRIDE = 3;
constexpr uint32_t T_SPAN = 0x29 - T_FIRST;

// 0x2F9BD0's constants (0x8C5B34, 0x8F3134, 0xD0F97C).
constexpr float STAT_SCALE = 0.0078125f;
constexpr float STAT_LIMIT = 100.0f;
constexpr uint32_t STAT_CAP_BITS = 0x42C7FFFFu;     // NOTADDR: 99.99999f
constexpr uint32_t LEVEL_MAX = 99;

}
