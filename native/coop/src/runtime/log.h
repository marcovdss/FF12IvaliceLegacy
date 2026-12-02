// Lines in x64/hook.log via simpleLog.dll's `_log(level, text)`, found with GetModuleHandleW/GetProcAddress so the
// import table stays as audited. text is written as-is; the logger adds "[ HH:MM:SS ] " and the line end.
// Levels: 0 info, 1 warning, 2 error. post() never blocks or allocates and drops lines when full or contended;
// never call it from a detour or the game thread. drain() writes a file: co-op, init and FF12Hinit threads only.
#pragma once

#include <stdint.h>

namespace ilc::log {

enum level : uint32_t {
    INFO = 0,
    WARNING = 1,
    ERR = 2,
};

constexpr uint32_t LINE_MAX = 200;   // prefix and terminator included
constexpr uint32_t RING = 32;        // lines held between drains
constexpr bool VERBOSE = true;

// Built in place without CRT formatting; overlong text is cut.
struct line {
    char text[LINE_MAX];
    uint32_t len;

    line();
    line& s(const char* str);
    line& u(uint64_t value);
    line& i(int64_t value);
    line& x(uint64_t value);   // 0x-prefixed lower-case hex
};

// Prefixed "Ivalice Legacy Co-op: ". False when dropped (full, busy, or verbose at normal level).
bool post(uint32_t lvl, const line& l, bool verbose = false);
bool post(uint32_t lvl, const char* text, bool verbose = false);

void set_verbose(bool on);   // co-op thread
bool verbose();

// Returns the lines handed over; 0 without a sink.
uint32_t drain();

struct counters {
    volatile uint64_t posted;
    volatile uint64_t written;
    volatile uint64_t dropped_full;
    volatile uint64_t dropped_busy;
    volatile uint64_t dropped_quiet;
    volatile uint64_t dropped_no_sink;
};
const counters* stats();

using sink_fn = void (*)(uint32_t lvl, const char* text);
void test_set_sink(sink_fn sink);   // nullptr: look the loader's logger up again
void test_reset();

}
