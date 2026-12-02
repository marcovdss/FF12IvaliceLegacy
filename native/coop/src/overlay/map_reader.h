// Reads files out of the game's FFXII_TZA.vbf on the backdrop worker thread: every read and count bounded, no writes.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc::overlay::map_reader {

// A bump allocator over one reserved range, committed as it grows. Nothing outlives fini().
struct arena {
    uint8_t* base;
    size_t cap;
    size_t committed;
    size_t used;
    size_t peak;
};
bool arena_init(arena& a, size_t cap);
void* arena_alloc(arena& a, size_t n);          // 16-aligned; nullptr above the cap
void* arena_zalloc(arena& a, size_t n);         // the same, zero-filled
inline size_t arena_mark(const arena& a) { return a.used; }
void arena_reset(arena& a, size_t mark);
void arena_fini(arena& a);

enum error : uint32_t {
    RD_OK = 0,
    RD_OPEN = 1,       // the archive file is not there
    RD_IO = 2,         // a read failed or came back short
    RD_HEADER = 3,     // magic, sizes, counts, the header's MD5 or a table outside the header
    RD_BLOCK = 4,      // a block did not inflate to its stated size (detail = map_inflate error)
    RD_RANGE = 5,      // a file's blocks or a requested range fall outside the archive or the file
    RD_MEMORY = 6,
    RD_CANCELLED = 7,
};

constexpr uint32_t BLOCK_BYTES = 65536;
constexpr uint32_t HEADER_MAX = 32u << 20;
constexpr uint32_t COUNT_MAX = 1000000;
constexpr uint32_t STAGE_BYTES = 1u << 20;

struct archive {
    void* file;                 // HANDLE
    uint64_t file_size;
    const uint8_t* header;
    uint32_t header_size;
    uint32_t count;
    uint32_t record_base;
    uint32_t names_at;          // the name blob (after its u32 size)
    uint32_t names_size;
    uint32_t block_base;
    uint32_t block_entries;
    uint32_t* slots;            // record index + 1, by MD5
    uint32_t slot_mask;
    uint8_t* stage;             // compressed bytes, STAGE_BYTES
    uint8_t* block;             // one inflated block for partial reads
    void* work;                 // map_inflate tables
    bool (*cancel)(void*);
    void* cancel_ctx;
    uint64_t bytes_read;        // compressed bytes read from the archive
    uint64_t bytes_out;         // bytes handed to callers
    uint32_t detail;            // the last RD_BLOCK's map_inflate error
};

struct entry {
    uint32_t index;
    uint32_t first;             // first block-table entry
    uint64_t size;
    uint64_t offset;
};

constexpr uint32_t INDEX_PATH_CHARS = 640;

// The parsed header and path index, kept across builds while the file's path, size and write time are unchanged.
struct index {
    uint8_t* region;            // VirtualAlloc: the header, then the slots
    size_t region_size;
    uint64_t file_size, write_time;
    uint32_t valid;
    uint32_t header_size, count, record_base, names_at, names_size, block_base, block_entries, slot_mask;
    uint32_t* slots;
    wchar_t path[INDEX_PATH_CHARS];
};
void index_free(index& x);

// Opens the archive read-only (shared); reuses `x` or reads and checks the header into it (cancel is polled between
// pieces). The staging buffers live in `mem`.
uint32_t open(archive& a, arena& mem, index& x, const wchar_t* path, bool (*cancel)(void*), void* ctx);
void close(archive& a);

// The archive's own lookup: MD5 of the lower-case path. ASCII paths only (false otherwise).
bool find(const archive& a, const char* path, size_t len, entry* out);
// find(), and the name table holds exactly this lower-case path.
bool has(const archive& a, const char* path, size_t len, entry* out);
// [off, off + n) of a file into dst. Inflates only the blocks that cover the range.
uint32_t read(archive& a, const entry& e, uint64_t off, uint64_t n, uint8_t* dst);

void md5(const uint8_t* p, size_t n, uint8_t digest[16]);

// ---- host tests ----
// read() XORs `mask` into byte `corrupt_at` of the build's output stream (UINT64_MAX: off); call `fail_call` fails.
void test_fault(uint64_t corrupt_at, uint8_t mask, uint32_t fail_call);
void test_trace(uint32_t on);                       // record the archive entries read() (on: from empty)
uint32_t test_traced(uint32_t* out, uint32_t cap);   // the entries recorded, in first-read order
bool name_of(const archive& a, uint32_t index, const char** name, size_t* len);

}  // namespace ilc::overlay::map_reader
