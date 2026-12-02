// Stock: begin 0x355830 calls 0x269090 -> 0x328640 at 0x35588D (TL-02), filling record 0x208CCF8 and pending 0x208CD18;
// grant 0x50FAF0 stores modal presentation 0x10000 at 0x50FB3A (TL-01), pausing the game. TL-01 stores mode 1 (combat
// log); TL-02 writes the record with pending 0 and skips the call. Sound 0x27 per chest. Both rows arm together or not.
#pragma once

#include <stdint.h>

#include "patch/detour.h"

namespace ilc::interaction::treasure_log {

// ---- game facts (VAs at the pinned base 0x120000) ----------------------------------------------------------------
constexpr uint64_t PINNED_BASE = 0x120000;
constexpr uint64_t SITE_PRESENTATION = 0x50FB3A;   // TL-01: mov dword [rsi], 0x10000 (c7 06 00 00 01 00)
constexpr uint32_t PRESENTATION_LEN = 6;
constexpr uint32_t MODE_MODAL = 0x10000;
constexpr uint32_t MODE_COMBAT_LOG = 1;
constexpr uint64_t SITE_BEGIN_CALL = 0x35588D;     // TL-02: call 0x269090 (actor, chest, data)
constexpr uint64_t FN_BEGIN = 0x269090;
constexpr uint64_t RECORD = 0x208CCF8;             // {u64 active, u64 actor, u64 chest, u64 data, u32 pending, i32 result}
constexpr uint32_t RECORD_PENDING = 0x20;
constexpr uint32_t RECORD_RESULT = 0x24;

struct record_image {
    uint64_t active;     // 1
    uint64_t actor;      // rcx of the begin call
    uint64_t chest;      // rdx
    uint64_t data;       // r8
    uint32_t pending;    // 0: the wait returns at once, the end step runs
};
// Through `pending` (0x24); the game's result word up to 0x28 is never written.
constexpr uint32_t RECORD_WRITE = RECORD_PENDING + sizeof(uint32_t);
static_assert(__builtin_offsetof(record_image, pending) == RECORD_PENDING && RECORD_WRITE == RECORD_RESULT,
              "the record as written stops right before the result word");

record_image record_for(uint64_t actor, uint64_t chest, uint64_t data);

// False: chests stay stock.
bool attach();
void step(uint64_t now_ms);

int32_t tl01(patch::ctx* c, uint32_t epoch);   // game thread (MinHook row)
int32_t tl02(patch::ctx* c, uint32_t epoch);   // game thread (call row)

struct counters {
    volatile uint64_t log_notices;    // TL-01
    volatile uint64_t no_pause_opens; // TL-02
    volatile uint64_t stock_in_flight;// TL-02: a stock open was in flight
    volatile uint64_t stock_other;    // TL-02: no actor, no valid world or not live
    volatile uint64_t sounds;
    volatile uint64_t sounds_retried; // slot taken, queued on a later beat
};
const counters* stats();

struct status_view {
    uint8_t attached;      // handlers set and both rows armed
    uint8_t presentation;
    uint8_t begin;
    uint8_t logged;
};
status_view status();

void test_reset();
uint32_t test_sound_due();

}
