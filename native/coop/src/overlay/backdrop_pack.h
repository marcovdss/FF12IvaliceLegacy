// The menu backdrop scene pack of the current location's zone: built from the game's archive (else read from
// backdrops/<map>.bdpk) on a worker thread, freed by the co-op thread.
#pragma once

#include <stdint.h>

#include "overlay/bdpk.h"

namespace ilc::overlay::backdrop::pack {

enum why : uint32_t {
    PW_NONE = 0,
    PW_NO_FOLDER = 1,    // the game's x64 folder is not known
    PW_NO_FILE = 2,
    PW_READ = 3,
    PW_TOO_LARGE = 4,    // above bdpk::FILE_MAX
    PW_NO_MEMORY = 5,
    PW_THREAD = 6,       // the worker thread could not start
    PW_BAD = 7,          // bdpk::parse refused it (detail = bdpk::error)
    PW_NO_ZONE = 8,      // the location is in no zone
    PW_CANCELLED = 9,    // the build stopped: the pack is no longer wanted
    PW_BUILD = 10,       // the build from the game's archive refused (detail = map_build code) and no pack file
};
const char* why_text(uint32_t why);

struct loaded {
    uint8_t* data;
    uint32_t size;
    uint32_t gen;
    bdpk::info info;
    loaded* next;        // the retired list
    uint32_t location;   // the location it was wanted in
    uint32_t source;     // 1 built from the archive, 2 the pack file
    uint32_t zone;       // map_build's zone index
    uint32_t ms;         // the worker's build or read time (0 when kept from an earlier open)
    uint32_t reused;     // 1 when the kept pack served this want
};

enum state : uint32_t { PS_IDLE = 0, PS_READING = 1, PS_READY = 2, PS_FAILED = 3 };

void attach(const wchar_t* x64_dir);

// ---- game thread ----
void want(uint32_t location);   // the pack of this location's zone for this open; nothing while one is wanted already
// ---- any thread ----
void drop();                    // not wanted any more: freed by the co-op and render threads
void drop_gen(uint32_t gen);    // drop() only while `gen` is the generation wanted
void forget_kept(uint32_t zone);   // the kept pack of this zone is freed on the next co-op beat
uint32_t wanted();              // (generation << 1) | on
inline bool on(uint32_t w) { return (w & 1u) != 0; }
inline uint32_t gen_of(uint32_t w) { return w >> 1; }
uint32_t wanted_location();     // the location the current want was made in
uint32_t failed_gen();          // the generation whose pack was refused (0 none)

// ---- co-op thread ----
void step(uint64_t now_ms);

// ---- render thread ----
loaded* take(uint32_t gen);     // the checked pack for `gen`, now the caller's; nullptr while there is none
void retire(loaded* p);         // the caller is done with it: freed on the next co-op beat

struct counters {
    volatile uint64_t wanted;      // wants that started a generation
    volatile uint64_t dropped;
    volatile uint64_t started;     // worker runs
    volatile uint64_t loaded;      // packs read and accepted
    volatile uint64_t refused;     // packs refused (any why)
    volatile uint64_t discarded;   // packs read for a generation no longer wanted
    volatile uint64_t freed;
};
const counters* stats();

struct status_view {
    uint32_t state;        // state
    uint32_t gen;          // the generation of the last load
    uint32_t why;          // the last refusal (why)
    uint32_t detail;       // its bdpk::error
    uint32_t ms;           // the last load's read and check time
    uint32_t size;         // its file size
    uint32_t draws, textures, texture_bytes, camera_source;
    char map[16];
};
status_view status();

// How the last load was made: built in memory from FFXII_TZA.vbf, or read from the developer pack file.
struct build_view {
    uint32_t source;                     // 0 none, 1 built from the archive, 2 backdrops/<map>.bdpk
    uint32_t code, detail, sub, index;   // map_build's result (code 0: it built)
    uint32_t ms;
    uint32_t files;
    uint32_t reused;      // opens served by the kept pack
    uint32_t kept;        // 1 while a built pack is kept for the next open
    uint64_t bytes_read;
};
build_view build_status();

// A built pack stays with the co-op thread after its upload, for the next open in the same zone, up to KEEP_MS.
constexpr uint64_t KEEP_MS = 120000;

// ---- host tests ----
void test_reset();
void test_set_root(const wchar_t* x64_dir);   // nullptr: no folder
void test_inline(int32_t on);                 // 1: step() reads in place, no thread
uint32_t test_resident();                     // packs allocated and not freed
uint32_t test_worker_busy();

}  // namespace ilc::overlay::backdrop::pack
