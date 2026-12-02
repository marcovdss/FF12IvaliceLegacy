// The menu backdrop pack (.bdpk version 2 or 1): one HD map flattened to world space, read whole and checked before any
// D3D11 call sees it. Pure: no I/O, no allocation, no Windows calls. Little-endian, absolute u32 offsets.
#pragma once

#include <stdint.h>

namespace ilc::overlay::bdpk {

constexpr uint32_t VERSION_1 = 1;
constexpr uint32_t VERSION_2 = 2;
constexpr uint32_t HEADER_SIZE = 160;
constexpr uint32_t VERTEX_STRIDE = 36;
constexpr uint32_t DRAW_SIZE = 64;      // version 1
constexpr uint32_t DRAW_SIZE_V2 = 80;
constexpr uint32_t MATERIAL_SIZE = 48;
constexpr uint32_t TEXTURE_SIZE = 64;
constexpr uint32_t CAMERA_SIZE = 112;
constexpr uint32_t MIP_SIZE = 16;
constexpr uint32_t DDS_HEADER_SIZE = 148;   // a texture's data_offset - dds_offset

// The budget: the largest zone pack (rbn2001) is 49.4 MiB, the most textures 45.2 MiB (var2001, culled).
constexpr uint32_t FILE_MAX = 50u << 20;
constexpr uint32_t TEXTURE_BYTES_MAX = 46u << 20;
constexpr uint32_t TEXTURE_ONE_MAX = 8u << 20;     // one texture, every mip level
constexpr uint32_t VERTEX_MAX = 1u << 21;
constexpr uint32_t INDEX_MAX = 6u << 20;
constexpr uint32_t DRAW_MAX = 4096;
constexpr uint32_t MATERIAL_MAX = 1024;
constexpr uint32_t TEXTURE_MAX = 256;
constexpr uint32_t CAMERA_MAX = 16;
constexpr uint32_t MIP_MAX = 13;
constexpr uint32_t EDGE_MAX = 4096;
constexpr uint32_t NAME_MAX = 15;

enum draw_flag : uint32_t { DRAW_BGNPC = 1, DRAW_SKINNED_SOURCE = 2, DRAW_SHADOW_DECAL = 4, DRAW_CUTOUT = 8 };
// Version 2 draw state: blend in bits 4-5, order group in bits 12-13.
enum draw_state : uint32_t {
    DRAW_NO_ZTEST = 1u << 6,     // depth ALWAYS, no write (skies)
    DRAW_NO_ZWRITE = 1u << 7,
    DRAW_TWO_PASS = 1u << 8,     // a depth-only pass, then the blend without depth write
    DRAW_ALPHA_TEST = 1u << 9,
    DRAW_PS2_STATE = 1u << 10,   // the state came from a PS2 object
    DRAW_WATER = 1u << 11,
    DRAW_ALT_STATE = 1u << 14,   // off in map state 0: not drawn
    DRAW_FLAGS_V2 = 0x7FFFu,
};
constexpr uint32_t BLEND_SHIFT = 4;
constexpr uint32_t GROUP_SHIFT = 12;
enum blend_mode : uint32_t { BLEND_NONE = 0, BLEND_ALPHA = 1, BLEND_ADD = 2, BLEND_SUB = 3 };
enum order_group : uint32_t { GROUP_SKY = 0, GROUP_OPAQUE = 1, GROUP_BLEND = 2, GROUP_ADDSUB = 3 };
constexpr uint32_t NO_OBJECT = 0xFFFFFFFFu;
enum header_flag : uint32_t { HDR_BGNPC = 1, HDR_PS2_STATE = 2 };
constexpr float ALPHA_REF_MAX = 1024.0f;
enum texture_flag : uint32_t { TEX_HAS_ALPHA = 1, TEX_CUTOUT = 2, TEX_CUBE = 4 };
// DXGI formats a pack may carry.
enum format : uint32_t { FMT_RGBA16F = 10, FMT_BC1 = 71, FMT_BC2 = 74, FMT_BC3 = 77, FMT_BC5 = 83, FMT_BGRA8 = 87 };

enum error : uint32_t {
    PK_OK = 0,
    PK_SHORT = 1,           // smaller than the header
    PK_MAGIC = 2,
    PK_VERSION_UNKNOWN = 3,
    PK_HEADER = 4,          // header_size, a record size or a non-zero header tail
    PK_FILE_SIZE = 5,       // file_size is not the bytes read, or above FILE_MAX
    PK_CRC = 6,
    PK_STRIDE = 7,
    PK_COUNTS = 8,          // a count is 0 where one is needed, above its cap, or indices not whole triangles
    PK_SECTION = 9,         // a section is misaligned, out of order, overlapping or outside the file
    PK_INDEX = 10,          // an index at or past vertex_count
    PK_DRAW = 11,           // a draw's index range, material or vertex range
    PK_MATERIAL = 12,       // a material's texture index
    PK_TEXTURE_FORMAT = 13, // an unknown format, a cube, faces != 1
    PK_TEXTURE_SIZE = 14,   // an edge of 0, above EDGE_MAX, a block format not a multiple of 4, too many mips
    PK_MIP = 15,            // a mip record's size, pitch, edge or range
    PK_CAMERA = 16,         // a camera record not NUL-terminated or not finite, or a field of view out of range
    PK_NO_CAMERA = 17,      // no "menu" record and no fallback pose
    PK_BUDGET = 18,         // texture bytes above TEXTURE_BYTES_MAX
    PK_MAP_NAME = 19,       // the header's map name is not the one asked for
    PK_TEXTURE_BYTES = 20,  // one texture above TEXTURE_ONE_MAX
    PK_DRAW_STATE = 21,     // version 2: unknown flag bits, a state the builder never writes, or groups out of order
};
const char* error_text(uint32_t e);

// A fixed menu pose: eye, target, vertical field of view in degrees.
struct pose {
    float eye[3];
    float target[3];
    float fov_deg;
};

struct camera {
    float view[16];       // world to view, row vectors (v' = v * M), right-handed: the view looks down -Z
    float cot_half_fov;   // 1 / tan(fov_y / 2)
    float near_z;
    float far_z;
    uint32_t source;      // 1 the pack's "menu" record, 2 the fallback pose
};

struct info {
    uint32_t version;
    uint32_t draw_size;
    uint32_t file_size;
    uint32_t flags;
    uint32_t vertex_count, index_count, draw_count, material_count, texture_count, camera_count;
    uint32_t vertex_offset, index_offset, draw_offset, material_offset, texture_offset, camera_offset;
    uint32_t texture_bytes;   // every mip level of every texture
    char map[NAME_MAX + 1];
    camera cam;
};

// PK_OK or an error. `expect_map`: the name the header must carry (nullptr: any). `fallback`: the pose used when the pack
// has no "menu" camera (nullptr: NO_CAMERA then). Reads only [data, data + size).
uint32_t parse(const uint8_t* data, uint32_t size, const char* expect_map, const pose* fallback, info* out);

// Record readers, valid only on bytes parse() accepted with that info.
struct draw_rec {
    uint32_t index_start, index_count, material, flags;
    float alpha_ref;      // version 2: the effective alpha reference; version 1: the instance's raw threshold
};
draw_rec draw_at(const uint8_t* data, const info& i, uint32_t k);
int32_t material_texture(const uint8_t* data, const info& i, uint32_t m);
struct texture_rec {
    uint32_t format, width, height, mips;
};
texture_rec texture_at(const uint8_t* data, const info& i, uint32_t k);
struct mip_rec {
    uint32_t offset, size, pitch;
};
mip_rec mip_at(const uint8_t* data, const info& i, uint32_t k, uint32_t level);
uint32_t texture_bytes(const uint8_t* data, const info& i, uint32_t k);   // every mip level of texture k

// zlib CRC-32 (reflected 0xEDB88320), continued from `crc` (0 to start).
uint32_t crc32(const uint8_t* p, uint32_t n, uint32_t crc);
// A world-to-view matrix and a camera from a pose (right-handed, Y up).
bool pose_camera(const pose& p, float near_z, float far_z, camera* out);

}  // namespace ilc::overlay::bdpk
