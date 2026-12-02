// Driven by the External File Loader exports (efl.h). on_init refuses in order: host probe (image 0x120000, PE
// timestamp 0x5DCA7FD7, SizeOfImage 0x2F76000), instance mutex, Ivalice Together markers, the Co-op module switch;
// a refusal leaves only the bridge answering status. Hooks stay installed at cleanup: their bytes jump into this
// module, which stays loaded until the process ends.
#pragma once

#include <stdint.h>

namespace ilc::boot {

constexpr uintptr_t IMAGE_BASE = 0x120000;       // VA: the game's fixed image base
constexpr uint32_t IMAGE_TIMESTAMP = 0x5DCA7FD7; // NOTADDR
constexpr uint32_t IMAGE_SIZE = 0x2F76000;       // NOTADDR
constexpr uint32_t HEARTBEAT_MS = 20;
constexpr uint32_t INPUT_START_TIMEOUT_MS = 10000;
constexpr uint32_t CLEANUP_JOIN_MS = 3000;
constexpr uint32_t INPUT_STOP_MS = 2000;

struct status {
    uint32_t state;        // ilc_state
    uint32_t reason;       // ilc_reason
    uint32_t detail;       // reason_detail
    uint32_t flags;        // ilc_boot_flag bits
};

void on_init();
void on_init_done();
void on_cleanup();

// Any thread.
status current();

// Host tests: set before calling FF12Hinit.
struct host {
    uintptr_t image_base;
    uint32_t pid;              // for the Together mutex names
    uint32_t reserved;
    wchar_t x64_dir[512];      // the game's x64 folder
    wchar_t guard_name[96];    // empty = the shipped name
};
void test_set_host(const host* h);
// At the start of each ilc_boot_step and before arming (step 0x80).
using step_hook_fn = void (*)(uint32_t step);
void test_set_step_hook(step_hook_fn hook);
// For the cleanup-ordering test.
enum event : uint32_t {
    EV_INIT_THREAD = 1, EV_INPUT_STARTED = 2, EV_HOOKS_INSTALLED = 3, EV_ARMED = 4, EV_INIT_DONE = 5,
    EV_CLEANUP_BEGIN = 6, EV_DISARMED = 7, EV_THREAD_JOINED = 8, EV_INPUT_STOPPED = 9, EV_CLEANUP_END = 10,
    EV_THREAD_EXIT = 11, EV_JOIN_TIMEOUT = 12, EV_INPUT_START_CALL = 13,
};
uint32_t test_events(uint32_t* out, uint32_t max);
uint32_t test_init_thread_id();
uint32_t test_input_start_thread_id();   // the thread that called input::start_live()
bool test_wait_settled(uint32_t timeout_ms);  // the init thread finished its steps (or exited)

}
