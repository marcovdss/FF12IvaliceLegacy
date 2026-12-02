// Game-thread job queue drained by the UT-01 tick. Bounded MPSC ring; push never waits, drain never spins.
// Before each job the drain re-checks liveness, subsystem, epoch, generation, ttl and world validity; a job that cannot
// run in time is rejected, never run late. Operations are numbers into a table sealed at boot, never pointers.
// reap() lets any thread finish stuck jobs while the game thread is not draining; one consumer flag guards the read side.
// No allocation, lock or I/O on the drain path.
#pragma once

#include <stdint.h>

namespace ilc::gtq {

constexpr uint32_t CAPACITY = 64;        // power of two
constexpr uint32_t DRAIN_BUDGET = 16;    // per frame
constexpr uint32_t COMPLETIONS = 128;    // power of two, > CAPACITY
constexpr uint32_t TTL_MAX_MS = 2000;    // ttl ceiling; older jobs are rejected, never run late
constexpr uint32_t OP_COUNT = 32;        // 1..OP_COUNT-1; 0 is never valid
constexpr uint32_t ARG_COUNT = 4;
constexpr uint32_t EXPIRY_MARGIN_MS = 250; // await_result() reaps this long after the ttl

enum push_status : int32_t {
    PUSH_OK = 0,
    PUSH_FULL = 1,       // try again next frame
    PUSH_NOT_LIVE = 2,   // not sealed, DRY, disarmed, or the subsystem is off or faulted
    PUSH_BAD_OP = 3,
    PUSH_BAD_TTL = 4,    // 0 or above TTL_MAX_MS
    PUSH_BAD_EPOCH = 5,  // epoch 0 (no world)
    PUSH_NO_WORLD = 6,   // world-requiring op without a valid world in that epoch
};

enum job_result : int32_t {
    RESULT_PENDING = 0,            // or a ticket this queue never issued
    RESULT_DONE = 1,               // operations may return any value >= 1
    REJECT_UNKNOWN_OP = -1,
    REJECT_STALE_EPOCH = -2,
    REJECT_STALE_GENERATION = -3,
    REJECT_EXPIRED = -4,
    REJECT_DISARMED = -5,          // DRY, disarmed, bit clear, faulted
    RESULT_LOST = -6,              // overwritten before it was read
    REJECT_BAD_RESULT = -7,        // operation returned 0 or reserved -1..-15
    REJECT_NO_WORLD = -8,
    // Operations reject with their own codes at -16 and below.
};

struct job {
    uint32_t ticket;
    uint16_t op;
    uint8_t issuer;      // 0..3, or 0xFF for the module
    uint8_t reserved0;
    uint32_t epoch;
    uint32_t ttl_ms;
    uint64_t generation;
    uint64_t enqueued_ms;
    uint64_t arg[ARG_COUNT];
};
static_assert(sizeof(job) == 64, "job layout");

struct completion {
    uint32_t ticket;
    int32_t result;
    uint16_t op;
    uint8_t issuer;
    uint8_t reserved0;
    uint32_t epoch;
    uint64_t finished_ms;
};
static_assert(sizeof(completion) == 24, "completion layout");

// Game thread inside UT-01: >= 1 done, <= -16 rejected.
using op_fn = int32_t (*)(const job& j);

struct counters {
    volatile uint64_t pushed;
    volatile uint64_t push_full;
    volatile uint64_t push_refused;   // NOT_LIVE, BAD_OP, BAD_TTL, BAD_EPOCH
    volatile uint64_t drained;
    volatile uint64_t ran;
    volatile uint64_t rejected;
    volatile uint64_t flushed;        // DRY
    volatile uint64_t drain_stopped;  // torn, stale or disarmed liveness sample
    volatile uint64_t reaped;         // also counted in rejected
    volatile uint64_t consumer_busy;  // another consumer was active
};

// Boot, before seal(). False if the number is out of range, taken, or the table is sealed.
enum op_flag : uint32_t {
    OPF_ANY_WORLD = 0x1,  // housekeeping that touches no world object
};
bool register_op(uint16_t op, uint32_t subsystem, op_fn fn, uint32_t flags = 0);
void seal();
bool is_sealed();

// Any thread. The ticket is never 0.
int32_t push(uint16_t op, uint8_t issuer, uint32_t epoch, uint64_t generation, uint32_t ttl_ms,
             const uint64_t args[ARG_COUNT], uint32_t* ticket_out);

// Any thread.
int32_t result(uint32_t ticket, completion* out);

// Co-op thread; release store.
void set_generation(uint64_t generation);
// epoch 0 = no session core, no world restriction.
void set_world(uint32_t epoch, bool valid);
uint64_t current_generation();

// Game thread only. Both return 0 while another thread reaps.
uint32_t drain();
uint32_t flush(int32_t reason);

// Any thread except inside an operation. FIFO: stops at the first job that could still run. 0 = consumer busy.
uint32_t reap();
// Reaps once past enqueued_ms + ttl_ms + EXPIRY_MARGIN_MS. FIFO, so a terminal result arrives at most
// TTL_MAX_MS + EXPIRY_MARGIN_MS (about 2.25 s) after queuing.
int32_t await_result(uint32_t ticket, uint64_t enqueued_ms, uint32_t ttl_ms, completion* out);

const counters* stats();

void test_reset();
// Bypasses push checks to drive the drain's own.
int32_t test_push_raw(const job& j, uint32_t* ticket_out);
bool test_hold_consumer(bool hold);
uint64_t test_world();  // epoch << 32 | valid | active
// COMPLETIONS slots of {u32 seq, u32 reserved, completion}, indexed by ticket & (COMPLETIONS-1).
const void* test_completion_table();

}
