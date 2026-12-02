// Fault-safe copies: the load/store loop is covered by a vectored handler that resumes at its failure exit.
// Ranges are checked with VirtualQuery first and PAGE_GUARD/PAGE_NOACCESS pages are refused untouched, since a
// guard page belongs to its stack. Checked reads may still hit a new guard page: the handler re-arms it and fails.
// Fails closed if the handler cannot be installed.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc {

// dst is the module's own memory.
bool copy_from_caller(void* dst, const void* src, size_t count);

// On false, dst may hold a partial copy.
bool copy_to_caller(void* dst, const void* src, size_t count);

// Committed region around `address` that is readable for the probe, as [*begin, *end).
bool probe_region(const void* address, uintptr_t* begin, uintptr_t* end);

// Skips VirtualQuery: the range must come from probe_region just before. Faults are still caught; guard pages are not.
bool copy_from_checked(void* dst, const void* src, size_t count);

// One aligned 1/2/4/8-byte load as a single instruction, so a concurrent write never tears.
bool load_from_caller(void* dst, const void* src, size_t width);
bool load_from_checked(void* dst, const void* src, size_t width);

// Other vectored handlers (runtime/guard.h) leave the probe's own faults alone.
bool probe_fault_site(uint64_t rip);

// VirtualQuery on a large committed region costs ~50 us at 16 MiB and 2.6 ms at 256 MiB, so hot paths cache probed
// regions per thread. Entries expire after HOT_TTL_MS, a fault, or invalidate_game_regions() (every new epoch).
// Never for bridge caller buffers.
constexpr uint32_t HOT_SLOTS = 8;     // threads with a cache of their own
constexpr uint32_t HOT_REGIONS = 32;  // readable and unreadable ones
constexpr uint64_t HOT_TTL_MS = 10000; // 2 s would re-probe ~20 regions ten times a second
bool read_game(void* dst, const void* src, size_t count);
bool load_game(void* dst, const void* src, size_t width);
// A write to a non-writable page faults, is caught and gives false.
bool store_game(void* dst, const void* src, size_t count);
void invalidate_game_regions();
bool game_region(const void* address, uintptr_t* begin, uintptr_t* end);

struct probe_counters {
    uint64_t queries;      // every path
    uint64_t hot_hits;
    uint64_t hot_misses;   // probed first, or uncached
    uint32_t hot_threads;
    uint32_t generation;   // invalidate_game_regions() count + 1
    uint64_t hot_failed;   // region not readable; one query only
    uint64_t sites_lost;   // site table full
};
probe_counters probe_stats();

// Per call-site query/miss counts keyed by return-address RVA (1 = outside this module).
constexpr uint32_t PROBE_SITE_SLOTS = 64;
struct probe_site {
    uint32_t rva;
    uint32_t reserved;
    uint64_t queries;
    uint64_t misses;
};
uint32_t probe_sites(probe_site* out, uint32_t cap);

// off = every read takes the uncached path.
void test_set_hot_reads(bool on);

}
