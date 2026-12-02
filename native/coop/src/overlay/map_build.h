// Builds a menu backdrop pack (.bdpk version 2 or 1) in memory from FFXII_TZA.vbf; worker thread only, refuses on any doubt.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc::overlay::map_build {

// A world box: triangles inside x0..x1 and z0..z1, below y1 and reaching above y0 are cut.
struct box {
    double x0, y0, z0, x1, y1, z1;
};

// A camera record (zone data, not game data): look-at pose, vertical field of view in degrees, aspect 16:9.
struct view {
    const char* name;   // 1..15 characters
    double eye[3];
    double target[3];
    double fov_deg;     // 10..120
    double near_z, far_z;
};

struct spec {
    const char* map;          // the pack's name, "rbn1009"
    const char* folder;       // under artdata/map/, "rbn10/rbn1009"
    uint32_t max_tex;         // drop top mip levels until the largest edge is at most this
    uint32_t keep_bgnpc;
    const box* cuts;
    uint32_t cut_count;
    const view* views;        // written after the cluster's own camera, in this order
    uint32_t view_count;
    const char* const* cull;  // camera record names: draws outside all their frusta are dropped
    uint32_t cull_count;
    uint32_t format;          // pack version: 2 carries the PS2 map's per-draw blend and depth state, 1 does not
    const char* const* drop_tex;   // draws whose diffuse texture file name starts with one of these (any case) are skipped
    uint32_t drop_count;
    double cull_aspect;       // the culling frusta's aspect (0: the record's 16:9); 2.4 keeps a 21:9 window whole
};
constexpr uint32_t DROP_MAX = 16;
constexpr uint32_t DROP_NAME_MAX = 31;

enum code : uint32_t {
    BD_OK = 0,
    BD_SPEC = 1,          // the zone row itself is not valid
    BD_ARCHIVE = 2,       // the VBF could not be opened or its header refused (detail: map_reader error)
    BD_FILE = 3,          // a file the map needs is not in the archive (detail: which)
    BD_READ = 4,          // a file read failed (detail: map_reader error, sub: map_inflate error)
    BD_FILE_SIZE = 5,     // a file above its cap
    BD_SCENE = 6,         // the map cluster was refused (detail: map_scene error, sub: its detail)
    BD_TEXTURE_PATH = 7,  // a material's texture resolves to no archive file
    BD_TEXTURE = 8,       // a texture cluster was refused (detail: why)
    BD_TABLE = 9,         // phyremaps.txt or idmaps.txt is not plain ASCII
    BD_SHADER = 10,       // a shader variant cluster was refused
    BD_GEOMETRY = 11,     // a degenerate matrix, a missing or odd stream, a value that does not fit
    BD_LIMIT = 12,        // more vertices, indices, draws, materials, textures or cameras than a pack may hold
    BD_BUDGET = 13,       // the pack above 50 MiB, its textures above 46 MiB, or one texture above 8 MiB
    BD_MEMORY = 14,
    BD_CANCELLED = 15,
    BD_BUSY = 16,         // another build holds the builder
    BD_FAULT = 17,        // the build faulted inside the guard; recover() freed what it held
    BD_GUARD = 18,        // the fault guard is not available, so the build did not run
};
const char* code_text(uint32_t c);

constexpr size_t ARENA_CAP = 192u << 20;
constexpr uint64_t SOURCE_FILE_MAX = 80u << 20;   // any one file read from the archive (largest map cluster 68.6 MB)
constexpr uint64_t MPK_FILE_MAX = 16u << 20;      // a PS2 map pack (largest 7.7 MiB); above it the draws take the fallback state

struct result {
    uint8_t* region;      // VirtualAlloc: head bytes, then the pack
    uint8_t* data;
    uint32_t size;
    uint32_t code, detail, sub, index;
    uint32_t ms;
    uint32_t files;           // archive files opened
    uint64_t bytes_read;      // compressed bytes read
    uint64_t bytes_out;       // inflated bytes used
    uint64_t peak;            // working memory high-water mark
    uint32_t draws, materials, textures, culled, cut_triangles;
    uint32_t ps2_state;       // version 2: 1 the draw states came from the map's PS2 object table
    uint32_t ps2_objects;     // its object count
    uint32_t ps2_joined;      // draws joined to an object
    uint32_t ps2_alt;         // draws off in map state 0 (flagged, not dropped)
    uint32_t ps2_refused;     // 0 read, 1 no .mpk, 2 its layout refused, 3 above MPK_FILE_MAX, 4 its read failed
};

// `cancel` is polled between files and between archive reads; true ends the build with BD_CANCELLED.
uint32_t build(const wchar_t* vbf_path, const spec& s, uint32_t head_bytes, bool (*cancel)(void*), void* ctx,
               result* out);
void release(result& r);
// After a fault inside build() (on the faulting thread, once it is back in its guard): frees that build's file, memory
// and pack, sets its result to BD_FAULT and lets the next build run.
void recover();
void forget_index();   // frees the archive index kept across builds
bool index_cached();
void test_fault_stage(uint32_t stage);   // host tests: 1 after open, 2 after the pack allocation, 3 inside pass 2
// Host tests: the PS2 object table of a .mpk as the build reads it; (F, b17 | b1c << 8 | b1e << 16 | b1f << 24) pairs
// into out. The object count, 0xFFFFFFFE when the layout does not hold, 0xFFFFFFFF without memory.
uint32_t test_ps2_objects(const uint8_t* d, uint64_t n, uint32_t* out, uint32_t cap);

// The zone table (tools/backdrop_zones.json): every location id -> one zone -> its build row.
uint32_t zone_count();
const spec* zone_at(uint32_t z);        // nullptr past the table
const char* zone_key(uint32_t z);
int32_t zone_of_location(uint32_t location);   // -1: no zone
const spec* zone(const char* map);      // the first zone row that builds this map, nullptr none
uint32_t location_count();

}  // namespace ilc::overlay::map_build
