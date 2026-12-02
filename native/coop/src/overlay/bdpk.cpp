// Menu backdrop pack reader (see bdpk.h).
#include "overlay/bdpk.h"

#include <math.h>
#include <string.h>

namespace ilc::overlay::bdpk {
namespace {

struct crc_table {
    uint32_t v[256];
};

constexpr crc_table make_crc_table()
{
    crc_table t = {};
    for (uint32_t n = 0; n < 256; ++n) {
        uint32_t c = n;
        for (uint32_t k = 0; k < 8; ++k) {
            c = (c & 1u) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        }
        t.v[n] = c;
    }
    return t;
}
constexpr crc_table CRC_TABLE = make_crc_table();
static_assert(CRC_TABLE.v[1] == 0x77073096u, "CRC-32 table");

uint32_t u32_at(const uint8_t* p, uint64_t off)
{
    uint32_t v = 0;
    memcpy(&v, p + off, 4);
    return v;
}

uint16_t u16_at(const uint8_t* p, uint64_t off)
{
    uint16_t v = 0;
    memcpy(&v, p + off, 2);
    return v;
}

float f32_at(const uint8_t* p, uint64_t off)
{
    float v = 0;
    memcpy(&v, p + off, 4);
    return v;
}

bool finite(float f)
{
    uint32_t bits = 0;
    memcpy(&bits, &f, 4);
    return (bits & 0x7F800000u) != 0x7F800000u;
}

bool aligned16(uint32_t v) { return (v & 15u) == 0; }

bool block_format(uint32_t f) { return f == FMT_BC1 || f == FMT_BC2 || f == FMT_BC3 || f == FMT_BC5; }

bool known_format(uint32_t f) { return block_format(f) || f == FMT_BGRA8 || f == FMT_RGBA16F; }

// Bytes per 4x4 block, or per texel for the plain formats.
uint32_t unit_bytes(uint32_t f)
{
    switch (f) {
    case FMT_BC1: return 8;
    case FMT_BC2:
    case FMT_BC3:
    case FMT_BC5: return 16;
    case FMT_BGRA8: return 4;
    case FMT_RGBA16F: return 8;
    default: return 0;
    }
}

uint32_t chain_length(uint32_t w, uint32_t h)
{
    uint32_t m = w > h ? w : h;
    uint32_t n = 1;
    while (m > 1) {
        m >>= 1;
        ++n;
    }
    return n;
}

void level_layout(uint32_t f, uint32_t w, uint32_t h, uint32_t* pitch, uint64_t* size)
{
    if (block_format(f)) {
        const uint32_t bw = (w + 3) / 4;
        const uint32_t bh = (h + 3) / 4;
        *pitch = (bw != 0 ? bw : 1) * unit_bytes(f);
        *size = static_cast<uint64_t>(*pitch) * (bh != 0 ? bh : 1);
    } else {
        *pitch = w * unit_bytes(f);
        *size = static_cast<uint64_t>(*pitch) * h;
    }
}

bool same_name(const uint8_t* rec16, const char* want)
{
    uint32_t k = 0;
    for (; k < 16 && want[k] != '\0'; ++k) {
        if (rec16[k] != static_cast<uint8_t>(want[k])) {
            return false;
        }
    }
    return k < 16 && rec16[k] == 0;
}

// NUL-terminated within 16 bytes, zero after the NUL.
bool terminated(const uint8_t* rec16)
{
    uint32_t k = 0;
    while (k < 16 && rec16[k] != 0) {
        ++k;
    }
    if (k == 16) {
        return false;
    }
    for (; k < 16; ++k) {
        if (rec16[k] != 0) {
            return false;
        }
    }
    return true;
}

bool bounds_ok(const uint8_t* data)
{
    for (uint32_t k = 0; k < 3; ++k) {
        const float lo = f32_at(data, 76 + 4 * k);
        const float hi = f32_at(data, 88 + 4 * k);
        if (!finite(lo) || !finite(hi) || lo > hi) {
            return false;
        }
    }
    return true;
}

constexpr float FOV_MIN = 0.17453292f;   // 10 degrees
constexpr float FOV_MAX = 2.0943951f;    // 120 degrees
constexpr float COORD_MAX = 1.0e6f;
constexpr float FAR_MAX = 1.0e5f;

bool camera_ok(const uint8_t* rec)
{
    if (!terminated(rec)) {
        return false;
    }
    for (uint32_t k = 0; k < 16; ++k) {
        const float v = f32_at(rec, 16 + 4 * k);
        if (!finite(v) || v > COORD_MAX || v < -COORD_MAX) {
            return false;
        }
    }
    const float fov = f32_at(rec, 80);
    const float aspect = f32_at(rec, 84);
    const float near_z = f32_at(rec, 88);
    const float far_z = f32_at(rec, 92);
    return finite(fov) && finite(aspect) && finite(near_z) && finite(far_z) && fov >= FOV_MIN && fov <= FOV_MAX &&
           near_z > 0.0f && far_z > near_z && far_z <= FAR_MAX;
}

float cot_half(float fov_rad)
{
    const float t = tanf(fov_rad * 0.5f);
    return t > 0.0f ? 1.0f / t : 0.0f;
}

bool sections_ok(const info& i)
{
    const uint64_t v_end = uint64_t{i.vertex_offset} + uint64_t{i.vertex_count} * VERTEX_STRIDE;
    const uint64_t i_end = uint64_t{i.index_offset} + uint64_t{i.index_count} * 4;
    const uint64_t d_end = uint64_t{i.draw_offset} + uint64_t{i.draw_count} * i.draw_size;
    const uint64_t m_end = uint64_t{i.material_offset} + uint64_t{i.material_count} * MATERIAL_SIZE;
    const uint64_t c_end = uint64_t{i.camera_offset} + uint64_t{i.camera_count} * CAMERA_SIZE;
    const uint64_t t_end = uint64_t{i.texture_offset} + uint64_t{i.texture_count} * TEXTURE_SIZE;
    return aligned16(i.vertex_offset) && aligned16(i.index_offset) && aligned16(i.draw_offset) &&
           aligned16(i.material_offset) && aligned16(i.camera_offset) && aligned16(i.texture_offset) &&
           i.vertex_offset >= HEADER_SIZE && v_end <= i.index_offset && i_end <= i.draw_offset &&
           d_end <= i.material_offset && m_end <= i.camera_offset && c_end <= i.texture_offset && t_end <= i.file_size;
}

// A version 2 draw record: only the states the builder writes, a joined object exactly when PS2_STATE is set, finite
// alpha references in range.
bool draw_state_ok(const uint8_t* rec, bool ps2_header)
{
    const uint32_t f = u32_at(rec, 20);
    if ((f & ~DRAW_FLAGS_V2) != 0) {
        return false;
    }
    const uint32_t blend = (f >> BLEND_SHIFT) & 3u;
    const uint32_t group = (f >> GROUP_SHIFT) & 3u;
    const bool no_ztest = (f & DRAW_NO_ZTEST) != 0;
    const bool no_zwrite = (f & DRAW_NO_ZWRITE) != 0;
    const bool two_pass = (f & DRAW_TWO_PASS) != 0;
    const bool alpha_test = (f & DRAW_ALPHA_TEST) != 0;
    const bool ps2 = (f & DRAW_PS2_STATE) != 0;
    if (no_ztest != (group == GROUP_SKY) || (no_ztest && (!no_zwrite || !alpha_test || two_pass))) {
        return false;
    }
    if (two_pass && (alpha_test || (no_zwrite && blend == BLEND_NONE))) {
        return false;
    }
    if (group == GROUP_OPAQUE && (blend != BLEND_NONE || two_pass || no_zwrite)) {
        return false;
    }
    if ((group == GROUP_ADDSUB) != (group != GROUP_SKY && (blend == BLEND_ADD || blend == BLEND_SUB))) {
        return false;
    }
    if ((f & DRAW_ALT_STATE) != 0 && !ps2) {
        return false;
    }
    const uint32_t object = u32_at(rec, 64);
    if (ps2 != (object != NO_OBJECT) || (ps2 && !ps2_header) ||
        (!ps2 && (u32_at(rec, 68) != 0 || u32_at(rec, 72) != 0))) {
        return false;
    }
    const float ref = f32_at(rec, 60);
    const float raw = f32_at(rec, 76);
    return finite(ref) && ref >= 0.0f && ref <= ALPHA_REF_MAX && finite(raw);
}

uint32_t check_texture(const uint8_t* data, const info& i, uint32_t k, uint64_t* bytes)
{
    const uint64_t rec = uint64_t{i.texture_offset} + uint64_t{k} * TEXTURE_SIZE;
    const uint32_t f = u32_at(data, rec + 0);
    const uint32_t w = u32_at(data, rec + 4);
    const uint32_t h = u32_at(data, rec + 8);
    const uint32_t mips = u32_at(data, rec + 12);
    const uint32_t flags = u32_at(data, rec + 16);
    const uint32_t dds_off = u32_at(data, rec + 20);
    const uint32_t dds_size = u32_at(data, rec + 24);
    const uint32_t data_off = u32_at(data, rec + 28);
    const uint32_t data_size = u32_at(data, rec + 32);
    const uint32_t mip_table = u32_at(data, rec + 36);
    const uint32_t name_off = u32_at(data, rec + 40);
    const uint32_t faces = u32_at(data, rec + 56);
    if (!known_format(f) || faces != 1 || (flags & TEX_CUBE) != 0 || (flags & ~7u) != 0 || u32_at(data, rec + 60) != 0) {
        return PK_TEXTURE_FORMAT;
    }
    if (w == 0 || h == 0 || w > EDGE_MAX || h > EDGE_MAX || mips == 0 || mips > MIP_MAX || mips > chain_length(w, h) ||
        (block_format(f) && ((w & 3u) != 0 || (h & 3u) != 0))) {
        return PK_TEXTURE_SIZE;
    }
    const uint64_t records_end = uint64_t{i.texture_offset} + uint64_t{i.texture_count} * TEXTURE_SIZE;
    const uint64_t data_end = uint64_t{data_off} + data_size;
    if (mip_table < records_end || uint64_t{mip_table} + uint64_t{mips} * MIP_SIZE > i.file_size ||
        name_off < records_end || name_off >= i.file_size || dds_off < records_end ||
        uint64_t{dds_off} + dds_size > i.file_size || data_off != dds_off + DDS_HEADER_SIZE ||
        data_end > uint64_t{dds_off} + dds_size) {
        return PK_SECTION;
    }
    uint64_t sum = 0;
    for (uint32_t level = 0; level < mips; ++level) {
        const uint64_t m = uint64_t{mip_table} + uint64_t{level} * MIP_SIZE;
        const uint32_t off = u32_at(data, m + 0);
        const uint32_t size = u32_at(data, m + 4);
        const uint32_t pitch = u32_at(data, m + 8);
        const uint32_t lw = u16_at(data, m + 12);
        const uint32_t lh = u16_at(data, m + 14);
        const uint32_t ew = w >> level != 0 ? w >> level : 1;
        const uint32_t eh = h >> level != 0 ? h >> level : 1;
        uint32_t want_pitch = 0;
        uint64_t want_size = 0;
        level_layout(f, ew, eh, &want_pitch, &want_size);
        if (lw != ew || lh != eh || pitch != want_pitch || size != want_size || off < data_off ||
            uint64_t{off} + size > data_end) {
            return PK_MIP;
        }
        sum += size;
    }
    if (sum > TEXTURE_ONE_MAX) {
        return PK_TEXTURE_BYTES;
    }
    *bytes += sum;
    return PK_OK;
}

}  // namespace

uint32_t crc32(const uint8_t* p, uint32_t n, uint32_t crc)
{
    uint32_t c = ~crc;
    for (uint32_t k = 0; k < n; ++k) {
        c = CRC_TABLE.v[(c ^ p[k]) & 0xFFu] ^ (c >> 8);
    }
    return ~c;
}

bool pose_camera(const pose& p, float near_z, float far_z, camera* out)
{
    *out = camera{};
    float z[3] = {p.eye[0] - p.target[0], p.eye[1] - p.target[1], p.eye[2] - p.target[2]};
    float len = sqrtf(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    if (!finite(len) || len < 1.0e-4f) {
        return false;
    }
    for (float& v : z) {
        v /= len;
    }
    float x[3] = {z[2], 0.0f, -z[0]};   // up (0, 1, 0) cross z
    len = sqrtf(x[0] * x[0] + x[2] * x[2]);
    if (len < 1.0e-4f) {
        return false;
    }
    x[0] /= len;
    x[2] /= len;
    const float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    const float* rows[3] = {x, y, z};
    for (uint32_t r = 0; r < 3; ++r) {
        out->view[r * 4 + 0] = x[r];
        out->view[r * 4 + 1] = y[r];
        out->view[r * 4 + 2] = z[r];
        out->view[r * 4 + 3] = 0.0f;
    }
    for (uint32_t c = 0; c < 3; ++c) {
        out->view[12 + c] = -(rows[c][0] * p.eye[0] + rows[c][1] * p.eye[1] + rows[c][2] * p.eye[2]);
    }
    out->view[15] = 1.0f;
    const float fov = p.fov_deg * 0.017453292f;
    if (!(fov >= FOV_MIN && fov <= FOV_MAX) || !(near_z > 0.0f && far_z > near_z && far_z <= FAR_MAX)) {
        return false;
    }
    out->cot_half_fov = cot_half(fov);
    out->near_z = near_z;
    out->far_z = far_z;
    out->source = 2;
    return out->cot_half_fov > 0.0f;
}

uint32_t parse(const uint8_t* data, uint32_t size, const char* expect_map, const pose* fallback, info* out)
{
    *out = info{};
    if (data == nullptr || size < HEADER_SIZE) {
        return PK_SHORT;
    }
    if (memcmp(data, "BDPK", 4) != 0) {
        return PK_MAGIC;
    }
    const uint32_t version = u32_at(data, 4);
    if (version != VERSION_1 && version != VERSION_2) {
        return PK_VERSION_UNKNOWN;
    }
    const uint32_t draw_size = version == VERSION_2 ? DRAW_SIZE_V2 : DRAW_SIZE;
    const uint32_t flags_known = version == VERSION_2 ? (HDR_BGNPC | HDR_PS2_STATE) : HDR_BGNPC;
    if (u32_at(data, 8) != HEADER_SIZE || u32_at(data, 100) != draw_size || u32_at(data, 104) != MATERIAL_SIZE ||
        u32_at(data, 108) != TEXTURE_SIZE || u32_at(data, 112) != CAMERA_SIZE ||
        (u32_at(data, 12) & ~flags_known) != 0 || !terminated(data + 116) || !bounds_ok(data)) {
        return PK_HEADER;
    }
    for (uint32_t k = 140; k < HEADER_SIZE; ++k) {
        if (data[k] != 0) {
            return PK_HEADER;
        }
    }
    info i = {};
    i.version = version;
    i.draw_size = draw_size;
    i.file_size = u32_at(data, 16);
    if (i.file_size != size || size > FILE_MAX) {
        return PK_FILE_SIZE;
    }
    if (crc32(data + HEADER_SIZE, size - HEADER_SIZE, 0) != u32_at(data, 20)) {
        return PK_CRC;
    }
    if (u32_at(data, 24) != VERTEX_STRIDE) {
        return PK_STRIDE;
    }
    i.flags = u32_at(data, 12);
    i.vertex_count = u32_at(data, 28);
    i.index_count = u32_at(data, 32);
    i.draw_count = u32_at(data, 36);
    i.material_count = u32_at(data, 40);
    i.texture_count = u32_at(data, 44);
    i.camera_count = u32_at(data, 48);
    i.vertex_offset = u32_at(data, 52);
    i.index_offset = u32_at(data, 56);
    i.draw_offset = u32_at(data, 60);
    i.material_offset = u32_at(data, 64);
    i.texture_offset = u32_at(data, 68);
    i.camera_offset = u32_at(data, 72);
    memcpy(i.map, data + 116, NAME_MAX + 1);
    i.map[NAME_MAX] = '\0';
    if (expect_map != nullptr && !same_name(data + 116, expect_map)) {
        return PK_MAP_NAME;
    }
    if (i.vertex_count == 0 || i.vertex_count > VERTEX_MAX || i.index_count == 0 || i.index_count > INDEX_MAX ||
        i.index_count % 3 != 0 || i.draw_count == 0 || i.draw_count > DRAW_MAX || i.material_count == 0 ||
        i.material_count > MATERIAL_MAX || i.texture_count > TEXTURE_MAX || i.camera_count > CAMERA_MAX) {
        return PK_COUNTS;
    }
    if (!sections_ok(i)) {
        return PK_SECTION;
    }
    for (uint32_t k = 0; k < i.index_count; ++k) {
        if (u32_at(data, uint64_t{i.index_offset} + 4ull * k) >= i.vertex_count) {
            return PK_INDEX;
        }
    }
    const bool ps2_header = (i.flags & HDR_PS2_STATE) != 0;
    uint32_t last_group = 0;
    for (uint32_t k = 0; k < i.draw_count; ++k) {
        const uint64_t d = uint64_t{i.draw_offset} + uint64_t{k} * i.draw_size;
        const uint32_t start = u32_at(data, d + 0);
        const uint32_t count = u32_at(data, d + 4);
        const uint32_t vstart = u32_at(data, d + 8);
        const uint32_t vcount = u32_at(data, d + 12);
        const uint32_t material = u32_at(data, d + 16);
        if (count == 0 || count % 3 != 0 || uint64_t{start} + count > i.index_count || material >= i.material_count ||
            uint64_t{vstart} + vcount > i.vertex_count) {
            return PK_DRAW;
        }
        if (version == VERSION_2) {
            const uint32_t group = (u32_at(data, d + 20) >> GROUP_SHIFT) & 3u;
            if (!draw_state_ok(data + d, ps2_header) || group < last_group) {
                return PK_DRAW_STATE;
            }
            last_group = group;
        }
    }
    for (uint32_t k = 0; k < i.material_count; ++k) {
        int32_t t = 0;
        memcpy(&t, data + i.material_offset + uint64_t{k} * MATERIAL_SIZE, 4);
        if (t < -1 || (t >= 0 && static_cast<uint32_t>(t) >= i.texture_count)) {
            return PK_MATERIAL;
        }
    }
    uint64_t bytes = 0;
    for (uint32_t k = 0; k < i.texture_count; ++k) {
        const uint32_t e = check_texture(data, i, k, &bytes);
        if (e != PK_OK) {
            return e;
        }
    }
    if (bytes > TEXTURE_BYTES_MAX) {
        return PK_BUDGET;
    }
    i.texture_bytes = static_cast<uint32_t>(bytes);
    int32_t menu = -1;
    for (uint32_t k = 0; k < i.camera_count; ++k) {
        const uint8_t* rec = data + i.camera_offset + uint64_t{k} * CAMERA_SIZE;
        if (!camera_ok(rec)) {
            return PK_CAMERA;
        }
        if (menu < 0 && same_name(rec, "menu")) {
            menu = static_cast<int32_t>(k);
        }
    }
    if (menu >= 0) {
        const uint8_t* rec = data + i.camera_offset + uint64_t{static_cast<uint32_t>(menu)} * CAMERA_SIZE;
        memcpy(i.cam.view, rec + 16, sizeof(i.cam.view));
        i.cam.cot_half_fov = cot_half(f32_at(rec, 80));
        i.cam.near_z = f32_at(rec, 88);
        i.cam.far_z = f32_at(rec, 92);
        i.cam.source = 1;
        if (!(i.cam.cot_half_fov > 0.0f) || !finite(i.cam.cot_half_fov)) {
            return PK_CAMERA;
        }
    } else if (fallback == nullptr || !pose_camera(*fallback, 0.1f, 200.0f, &i.cam)) {
        return PK_NO_CAMERA;
    }
    *out = i;
    return PK_OK;
}

draw_rec draw_at(const uint8_t* data, const info& i, uint32_t k)
{
    const uint64_t d = uint64_t{i.draw_offset} + uint64_t{k} * i.draw_size;
    return draw_rec{u32_at(data, d + 0), u32_at(data, d + 4), u32_at(data, d + 16), u32_at(data, d + 20),
                    f32_at(data, d + 60)};
}

int32_t material_texture(const uint8_t* data, const info& i, uint32_t m)
{
    int32_t t = -1;
    memcpy(&t, data + i.material_offset + uint64_t{m} * MATERIAL_SIZE, 4);
    return t;
}

texture_rec texture_at(const uint8_t* data, const info& i, uint32_t k)
{
    const uint64_t r = uint64_t{i.texture_offset} + uint64_t{k} * TEXTURE_SIZE;
    return texture_rec{u32_at(data, r + 0), u32_at(data, r + 4), u32_at(data, r + 8), u32_at(data, r + 12)};
}

uint32_t texture_bytes(const uint8_t* data, const info& i, uint32_t k)
{
    uint32_t sum = 0;
    const texture_rec t = texture_at(data, i, k);
    for (uint32_t m = 0; m < t.mips; ++m) {
        sum += mip_at(data, i, k, m).size;
    }
    return sum;
}

mip_rec mip_at(const uint8_t* data, const info& i, uint32_t k, uint32_t level)
{
    const uint64_t r = uint64_t{i.texture_offset} + uint64_t{k} * TEXTURE_SIZE;
    const uint64_t m = uint64_t{u32_at(data, r + 36)} + uint64_t{level} * MIP_SIZE;
    return mip_rec{u32_at(data, m + 0), u32_at(data, m + 4), u32_at(data, m + 8)};
}

const char* error_text(uint32_t e)
{
    switch (e) {
    case PK_OK: return "ok";
    case PK_SHORT: return "shorter than the header";
    case PK_MAGIC: return "not a BDPK file";
    case PK_VERSION_UNKNOWN: return "unknown version";
    case PK_HEADER: return "header fields";
    case PK_FILE_SIZE: return "file size";
    case PK_CRC: return "CRC mismatch";
    case PK_STRIDE: return "vertex stride";
    case PK_COUNTS: return "record counts";
    case PK_SECTION: return "section bounds";
    case PK_INDEX: return "index out of range";
    case PK_DRAW: return "draw record";
    case PK_MATERIAL: return "material texture index";
    case PK_TEXTURE_FORMAT: return "texture format";
    case PK_TEXTURE_SIZE: return "texture size";
    case PK_MIP: return "mip record";
    case PK_CAMERA: return "camera record";
    case PK_NO_CAMERA: return "no menu camera";
    case PK_BUDGET: return "texture budget";
    case PK_MAP_NAME: return "another map";
    case PK_TEXTURE_BYTES: return "texture too large";
    case PK_DRAW_STATE: return "draw state";
    default: return "?";
    }
}

}  // namespace ilc::overlay::bdpk
