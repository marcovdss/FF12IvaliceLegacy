// In-memory menu backdrop pack builder (see map_build.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/map_build.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "input/sha256.h"
#include "overlay/bdpk.h"
#include "overlay/map_phyre.h"
#include "overlay/map_reader.h"
#include "overlay/map_scene.h"

namespace ilc::overlay::map_build {
namespace {

namespace mr = ilc::overlay::map_reader;
namespace ph = ilc::overlay::map_phyre;
namespace sc = ilc::overlay::map_scene;
namespace bk = ilc::overlay::bdpk;
using ph::str;

constexpr double DEG_TO_RAD = 3.14159265358979323846 / 180.0;
constexpr uint32_t PATH_CAP = 512;
constexpr uint64_t TABLE_MAX = 32u << 20;
constexpr uint32_t LEVEL_MAX = 32;
constexpr uint32_t DDS_HEADER = 148;
constexpr char POOL_TABLE[] = "gamedata/d3d11/artdata/shared/phyremaps.txt";
constexpr char OWNER_TABLE[] = "gamedata/d3d11/artdata/shared/idmaps.txt";

// File ids in BD_FILE's detail.
enum which : uint32_t { WF_CLUSTER = 1, WF_TEXTURE = 2, WF_TABLE = 3, WF_SHADER = 4, WF_MPK = 5 };
// BD_GEOMETRY details.
enum geo : uint32_t {
    GE_DET = 1, GE_STREAM = 2, GE_COLOUR = 3, GE_FLOAT = 4, GE_INDEX = 5, GE_MATERIAL = 6, GE_CAMERA = 7,
};
// BD_TEXTURE details.
enum texwhy : uint32_t {
    TX_CLUSTER = 1, TX_BLOCK = 2, TX_CUBE = 3, TX_FIELD = 4, TX_FORMAT = 5, TX_LEVELS = 6, TX_PAYLOAD = 7, TX_EDGE = 8,
};

// Phyre texture format name -> DXGI format, bytes per 4x4 block (0: plain) or per texel.
struct fmt_row {
    const char* name;
    uint32_t dxgi, block, bpp;
};
constexpr fmt_row FORMATS[] = {
    {"DXT1", 71, 8, 0}, {"DXT3", 74, 16, 0}, {"DXT5", 77, 16, 0}, {"BC5", 83, 16, 0},
    {"ARGB8", 87, 0, 4}, {"RGBA16F", 10, 0, 8}, {"A8", 65, 0, 1}, {"L8", 61, 0, 1},
};
enum : uint32_t { FMT_DXT1 = 0, FMT_DXT5 = 2, FMT_ARGB8 = 4 };

// The first ten are the material record's flag bits; DISABLE_ZWRITE only steers the version 2 draw state.
constexpr uint32_t SWITCH_COUNT = 11;
constexpr uint32_t MATERIAL_SWITCH_MASK = 0x3FFu;
constexpr uint32_t SW_DISABLE_ZWRITE = 1u << 10;
constexpr const char* SWITCHES[SWITCH_COUNT] = {"DISABLE_ALPHA_BLEND", "IS_WATER", "VERTEX_COLOR_ENABLED",
                                                "RECEIVE_SHADOWS", "LIGHT_COLOR_STREAM", "SKINNING_ENABLED",
                                                "POSITION_MORPH", "TEXTURE_ENABLED", "SOFT_PARTICLE",
                                                "VERTEX_COLOR_MORPH", "DISABLE_ZWRITE"};

struct cam {
    char name[16];
    double eye[3], target[3];
    double fov_deg, near_z, far_z, aspect;
    double cull_aspect;
};

struct tex {
    str import;
    mr::entry e;
    uint32_t fmt, width, height, levels, drop;
    uint64_t links_end;
    uint64_t keep_off;     // payload offset of the first kept level
    uint64_t pixels;
    uint32_t flags;
    uint32_t mip_at, name_at, dds_at;
};

struct used_mat {
    uint32_t src;
    int32_t tex;
    uint32_t sw;
    uint32_t flags;
};

struct draw {
    uint32_t index_start, index_count, vertex_start, vertex_count, material, flags, instance, segment, extra_flag;
    double lo[3], hi[3];
    int32_t render_order;
    float alpha;          // the instance's m_alphaThreshold
    uint32_t seq;
    double ref;           // version 2: the effective alpha reference
    uint32_t group, object, ps2_flags, ps2_bytes;
};

// One PS2 map object (YM00 section type 30, 0x30-byte records): its flags F at +0x0C and the bytes the state reads.
struct ps2_object {
    uint32_t f;
    uint8_t b17, b1c, b1e, b1f;
};

struct build_ctx {
    mr::arena mem;
    mr::archive ar;
    result* r;
    const spec* s;
    bool (*cancel)(void*);
    void* cctx;
};

// One build at a time: its state is global so recover() can free it after a fault inside build().
build_ctx g_ctx = {};
mr::index g_index = {};
volatile uint32_t g_busy = 0;
uint32_t g_fault_stage = 0;      // host tests: fault at this stage
volatile uintptr_t g_fault_address = 0;

void fault_here(uint32_t stage)
{
    if (g_fault_stage == stage) {
        *reinterpret_cast<volatile uint32_t*>(g_fault_address) = 1;
    }
}

uint32_t fail(build_ctx& b, uint32_t code, uint32_t detail = 0, uint32_t sub = 0, uint32_t index = 0)
{
    b.r->code = code;
    b.r->detail = detail;
    b.r->sub = sub;
    b.r->index = index;
    return code;
}

bool stop(build_ctx& b) { return b.cancel != nullptr && b.cancel(b.cctx); }

uint64_t qpc()
{
    LARGE_INTEGER v;
    return QueryPerformanceCounter(&v) ? static_cast<uint64_t>(v.QuadPart) : 0;
}

uint32_t ms_since(uint64_t t0)
{
    LARGE_INTEGER hz;
    if (!QueryPerformanceFrequency(&hz) || hz.QuadPart <= 0) {
        return 0;
    }
    const uint64_t d = (qpc() - t0) * 1000ull / static_cast<uint64_t>(hz.QuadPart);
    return d > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(d);
}

uint32_t le32(const uint8_t* p)
{
    uint32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

void put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
void put16(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }
void putf(uint8_t* p, float v) { memcpy(p, &v, 4); }

// struct.pack('<f'): a finite value that rounds past the float range does not fit.
bool to_f32(double v, float* out)
{
    const float f = static_cast<float>(v);
    if (isinf(f) && !isinf(v)) {
        return false;
    }
    *out = f;
    return true;
}

uint32_t align16(uint32_t v) { return (v + 15u) & ~15u; }

uint32_t read_error(build_ctx& b, uint32_t e, uint32_t which)
{
    if (e == mr::RD_CANCELLED) {
        return fail(b, BD_CANCELLED);
    }
    if (e == mr::RD_MEMORY) {
        return fail(b, BD_MEMORY);
    }
    return fail(b, BD_READ, e, e == mr::RD_BLOCK ? b.ar.detail : 0, which);
}

struct path_buf {
    char p[PATH_CAP];
    uint32_t n;
    bool ok;

    void reset()
    {
        n = 0;
        ok = true;
    }
    void add(const char* z) { add(reinterpret_cast<const uint8_t*>(z), static_cast<uint32_t>(strlen(z))); }
    void add(str s) { add(s.p, s.n); }
    void add(const uint8_t* q, uint32_t len)
    {
        if (!ok || len >= PATH_CAP - n) {
            ok = false;
            return;
        }
        memcpy(p + n, q, len);
        n += len;
        p[n] = '\0';
    }
    void lower()
    {
        for (uint32_t k = 0; k < n; ++k) {
            if (static_cast<uint8_t>(p[k]) >= 0x80) {
                ok = false;
            } else if (p[k] >= 'A' && p[k] <= 'Z') {
                p[k] = static_cast<char>(p[k] + 32);
            }
        }
    }
};

bool ascii(str s)
{
    for (uint32_t k = 0; k < s.n; ++k) {
        if (s.p[k] >= 0x80) {
            return false;
        }
    }
    return true;
}

uint32_t read_whole(build_ctx& b, const mr::entry& e, uint32_t which, uint8_t** out)
{
    if (e.size > SOURCE_FILE_MAX) {
        return fail(b, BD_FILE_SIZE, which);
    }
    uint8_t* d = static_cast<uint8_t*>(mr::arena_alloc(b.mem, static_cast<size_t>(e.size) + 1));
    if (d == nullptr) {
        return fail(b, BD_MEMORY);
    }
    ++b.r->files;
    const uint32_t r = mr::read(b.ar, e, 0, e.size, d);
    if (r != mr::RD_OK) {
        return read_error(b, r, which);
    }
    *out = d;
    return BD_OK;
}

// The file up to the end of its link tables (all a texture's or a shader's cluster structure needs).
uint32_t read_prefix(build_ctx& b, const mr::entry& e, uint32_t which, uint8_t** out, uint64_t* n)
{
    if (e.size > SOURCE_FILE_MAX) {
        return fail(b, BD_FILE_SIZE, which);
    }
    const uint64_t first = e.size < mr::BLOCK_BYTES ? e.size : mr::BLOCK_BYTES;
    uint8_t* d = static_cast<uint8_t*>(mr::arena_alloc(b.mem, static_cast<size_t>(e.size) + 1));
    if (d == nullptr) {
        return fail(b, BD_MEMORY);
    }
    ++b.r->files;
    uint64_t have = first;
    uint32_t r = mr::read(b.ar, e, 0, have, d);
    for (uint32_t round = 0; r == mr::RD_OK && round < 4; ++round) {
        uint64_t need = 0;
        if (ph::prefix_size(d, have, e.size, &need)) {
            if (need > have) {
                r = mr::read(b.ar, e, have, need - have, d + have);
                have = need;
            }
            if (r != mr::RD_OK) {
                break;
            }
            *out = d;
            *n = need;
            return BD_OK;
        }
        if (need == 0 || need <= have) {
            return fail(b, which == WF_TEXTURE ? BD_TEXTURE : BD_SHADER, TX_CLUSTER, ph::CL_HEADER);
        }
        r = mr::read(b.ar, e, have, need - have, d + have);
        have = need;
    }
    if (r != mr::RD_OK) {
        return read_error(b, r, which);
    }
    return fail(b, which == WF_TEXTURE ? BD_TEXTURE : BD_SHADER, TX_CLUSTER, ph::CL_HEADER);
}

// ---- material names: a byte >= 0x80 counts as U+FFFD (EF BF BD in the name CRC) ----
bool contains(str s, const char* needle, bool fold)
{
    const uint32_t n = static_cast<uint32_t>(strlen(needle));
    for (uint32_t at = 0; at + n <= s.n; ++at) {
        uint32_t k = 0;
        for (; k < n; ++k) {
            uint8_t c = s.p[at + k];
            if (fold && c >= 'A' && c <= 'Z') {
                c = static_cast<uint8_t>(c + 32);
            }
            if (c != static_cast<uint8_t>(needle[k])) {
                break;
            }
        }
        if (k == n) {
            return true;
        }
    }
    return false;
}

uint32_t name_crc(str s)
{
    static const uint8_t REPL[3] = {0xEF, 0xBF, 0xBD};
    uint32_t crc = 0;
    for (uint32_t k = 0; k < s.n; ++k) {
        crc = s.p[k] < 0x80 ? bk::crc32(s.p + k, 1, crc) : bk::crc32(REPL, 3, crc);
    }
    return crc;
}

// ---- the pooling tables phyremaps.txt and idmaps.txt: pairs of non-empty stripped lines ----
struct lookup {
    char key[PATH_CAP];
    uint32_t key_n;
    char value[PATH_CAP];
    uint32_t value_n;
    bool found;
};

bool is_space(uint8_t c) { return c == ' ' || (c >= 9 && c <= 13) || (c >= 28 && c <= 31); }
bool is_break(uint8_t c) { return c == '\n' || c == '\r' || c == 11 || c == 12 || c == 28 || c == 29 || c == 30; }

// Pairs of non-empty stripped lines (key, value); the last pair whose lower-cased key matches wins.
uint32_t scan_table(build_ctx& b, const char* path, lookup* keys, uint32_t nkeys)
{
    mr::entry e;
    if (!mr::has(b.ar, path, strlen(path), &e)) {
        return BD_OK;
    }
    if (e.size > TABLE_MAX) {
        return fail(b, BD_FILE_SIZE, WF_TABLE);
    }
    const size_t mark = mr::arena_mark(b.mem);
    uint8_t* d = nullptr;
    uint32_t r = read_whole(b, e, WF_TABLE, &d);
    if (r != BD_OK) {
        return r;
    }
    const uint64_t n = e.size;
    for (uint64_t k = 0; k < n; ++k) {
        if (d[k] >= 0x80) {
            mr::arena_reset(b.mem, mark);
            return fail(b, BD_TABLE, 1);
        }
    }
    uint64_t at = 0;
    bool odd = false;
    int32_t pending = -1;   // the key whose value is the next line
    while (at < n) {
        uint64_t end = at;
        while (end < n && !is_break(d[end])) {
            ++end;
        }
        uint64_t next = end;
        if (next < n) {
            next += (d[next] == '\r' && next + 1 < n && d[next + 1] == '\n') ? 2 : 1;
        }
        uint64_t a = at;
        uint64_t z = end;
        while (a < z && is_space(d[a])) {
            ++a;
        }
        while (z > a && is_space(d[z - 1])) {
            --z;
        }
        if (z > a) {
            const uint64_t len = z - a;
            if (!odd) {
                pending = -1;
                for (uint32_t q = 0; q < nkeys; ++q) {
                    if (keys[q].key_n != len) {
                        continue;
                    }
                    uint64_t i = 0;
                    for (; i < len; ++i) {
                        uint8_t c = d[a + i];
                        if (c >= 'A' && c <= 'Z') {
                            c = static_cast<uint8_t>(c + 32);
                        }
                        if (c != static_cast<uint8_t>(keys[q].key[i])) {
                            break;
                        }
                    }
                    if (i == len) {
                        pending = static_cast<int32_t>(q);
                        break;
                    }
                }
            } else if (pending >= 0) {
                lookup& l = keys[pending];
                for (uint32_t q = 0; q < nkeys; ++q) {
                    lookup& same = keys[q];
                    if (same.key_n != l.key_n || memcmp(same.key, l.key, l.key_n) != 0) {
                        continue;
                    }
                    if (len >= PATH_CAP) {
                        same.found = true;
                        same.value_n = PATH_CAP;   // too long to be an archive path: never found
                    } else {
                        memcpy(same.value, d + a, static_cast<size_t>(len));
                        same.value[len] = '\0';
                        same.value_n = static_cast<uint32_t>(len);
                        same.found = true;
                    }
                }
            }
            odd = !odd;
        }
        at = next;
    }
    mr::arena_reset(b.mem, mark);
    return BD_OK;
}

// TextureResolver.find for one candidate: the direct path, then the pooled one. Fills `arch` on success.
bool direct(build_ctx& b, const char* cand, uint32_t cand_n, mr::entry* e)
{
    path_buf p;
    p.reset();
    p.add("gamedata/d3d11/");
    p.add(reinterpret_cast<const uint8_t*>(cand), cand_n);
    p.add(".phyre");
    p.lower();
    return p.ok && mr::has(b.ar, p.p, p.n, e);
}

bool pool_key(const char* cand, uint32_t cand_n, lookup* l)
{
    path_buf p;
    p.reset();
    p.add("/gamedata/d3d11/");
    p.add(reinterpret_cast<const uint8_t*>(cand), cand_n);
    p.add(".phyre");
    p.lower();
    if (!p.ok) {
        return false;
    }
    memcpy(l->key, p.p, p.n + 1);
    l->key_n = p.n;
    return true;
}

bool pooled(build_ctx& b, const lookup& l, mr::entry* e)
{
    if (!l.found || l.value_n == 0 || l.value_n >= PATH_CAP) {
        return false;
    }
    uint32_t a = 0;
    while (a < l.value_n && l.value[a] == '/') {
        ++a;
    }
    return mr::has(b.ar, l.value + a, l.value_n - a, e);
}

uint32_t resolve(build_ctx& b, tex* t, uint32_t nt)
{
    lookup* pool1 = static_cast<lookup*>(mr::arena_zalloc(b.mem, sizeof(lookup) * (nt + 1ull)));
    lookup* owner = static_cast<lookup*>(mr::arena_zalloc(b.mem, sizeof(lookup) * (nt + 1ull)));
    lookup* pool2 = static_cast<lookup*>(mr::arena_zalloc(b.mem, sizeof(lookup) * (nt + 1ull)));
    uint8_t* state = static_cast<uint8_t*>(mr::arena_zalloc(b.mem, nt + 1ull));
    if (pool1 == nullptr || owner == nullptr || pool2 == nullptr || state == nullptr) {
        return fail(b, BD_MEMORY);
    }
    uint32_t left = 0;
    for (uint32_t k = 0; k < nt; ++k) {
        const str im = t[k].import;
        if (!ascii(im) || im.n >= PATH_CAP - 32) {
            return fail(b, BD_TEXTURE_PATH, 0, 0, k);
        }
        if (direct(b, reinterpret_cast<const char*>(im.p), im.n, &t[k].e)) {
            state[k] = 1;
            continue;
        }
        pool_key(reinterpret_cast<const char*>(im.p), im.n, &pool1[k]);
        ++left;
    }
    if (left == 0) {
        return BD_OK;
    }
    if (stop(b)) {
        return fail(b, BD_CANCELLED);
    }
    uint32_t r = scan_table(b, POOL_TABLE, pool1, nt);
    if (r != BD_OK) {
        return r;
    }
    left = 0;
    for (uint32_t k = 0; k < nt; ++k) {
        if (state[k] == 0 && pooled(b, pool1[k], &t[k].e)) {
            state[k] = 1;
        }
        if (state[k] == 0) {
            const str im = t[k].import;
            path_buf p;
            p.reset();
            p.add(im);
            p.lower();
            memcpy(owner[k].key, p.p, p.n + 1);
            owner[k].key_n = p.n;
            ++left;
        }
    }
    if (left == 0) {
        return BD_OK;
    }
    if (stop(b)) {
        return fail(b, BD_CANCELLED);
    }
    r = scan_table(b, OWNER_TABLE, owner, nt);
    if (r != BD_OK) {
        return r;
    }
    left = 0;
    for (uint32_t k = 0; k < nt; ++k) {
        if (state[k] != 0) {
            continue;
        }
        if (!owner[k].found || owner[k].value_n == 0 || owner[k].value_n >= PATH_CAP - 32) {
            return fail(b, BD_TEXTURE_PATH, 1, 0, k);
        }
        if (direct(b, owner[k].value, owner[k].value_n, &t[k].e)) {
            state[k] = 1;
            continue;
        }
        if (!pool_key(owner[k].value, owner[k].value_n, &pool2[k])) {
            return fail(b, BD_TEXTURE_PATH, 2, 0, k);
        }
        ++left;
    }
    if (left == 0) {
        return BD_OK;
    }
    r = scan_table(b, POOL_TABLE, pool2, nt);
    if (r != BD_OK) {
        return r;
    }
    for (uint32_t k = 0; k < nt; ++k) {
        if (state[k] == 0 && !pooled(b, pool2[k], &t[k].e)) {
            return fail(b, BD_TEXTURE_PATH, 3, 0, k);
        }
    }
    return BD_OK;
}

// ---- shader variant switches ----
uint32_t switches(build_ctx& b, str variant, uint32_t* flags)
{
    *flags = 0;
    if (variant.n == 0) {
        return BD_OK;
    }
    path_buf p;
    p.reset();
    p.add("gamedata/d3d11/");
    p.add(variant);
    p.add(".phyre");
    p.lower();
    mr::entry e;
    if (!p.ok || !mr::has(b.ar, p.p, p.n, &e)) {
        return BD_OK;
    }
    const size_t mark = mr::arena_mark(b.mem);
    uint8_t* d = nullptr;
    uint64_t n = 0;
    uint32_t r = read_prefix(b, e, WF_SHADER, &d, &n);
    if (r != BD_OK) {
        return r;
    }
    ph::cluster c;
    const uint32_t ce = ph::parse(c, b.mem, d, n, e.size, false);
    if (ce != ph::CL_OK) {
        mr::arena_reset(b.mem, mark);
        return fail(b, BD_SHADER, 1, ce);
    }
    const int32_t sb = ph::first_block(c, "PMaterialSwitch");
    if (sb >= 0) {
        ph::texts tx;
        if (!ph::block_texts(c, b.mem, static_cast<uint32_t>(sb), &tx)) {
            mr::arena_reset(b.mem, mark);
            return fail(b, BD_SHADER, 2);
        }
        // {name: value} over objects in first-seen order: the last object of a name wins.
        for (uint32_t s = 0; s < SWITCH_COUNT; ++s) {
            bool on = false;
            for (uint32_t q = 0; q < tx.order_count; ++q) {
                const uint32_t o = tx.order[q];
                if ((tx.has[o] & 2u) != 0 && ph::str_eq(tx.key0[o], SWITCHES[s])) {
                    on = (tx.has[o] & 4u) != 0 && ph::str_eq(tx.key1[o], "1");
                }
            }
            if (on) {
                *flags |= 1u << s;
            }
        }
    }
    mr::arena_reset(b.mem, mark);
    return BD_OK;
}

// ---- textures ----
void level_size(uint32_t fmt, uint64_t w, uint64_t h, uint64_t* size, uint64_t* pitch)
{
    const fmt_row& f = FORMATS[fmt];
    if (f.block != 0) {
        *pitch = ((w + 3) / 4) * f.block;
        *size = ((h + 3) / 4) * *pitch;
    } else {
        *pitch = w * f.bpp;
        *size = *pitch * h;
    }
}

struct level {
    uint64_t offset, size, pitch;
    uint32_t w, h;
};
level level_at(const tex& t, uint32_t lv)
{
    level out = {};
    uint64_t w = t.width;
    uint64_t h = t.height;
    for (uint32_t k = 0;; ++k) {
        uint64_t size = 0;
        uint64_t pitch = 0;
        level_size(t.fmt, w, h, &size, &pitch);
        if (k == lv) {
            out.size = size;
            out.pitch = pitch;
            out.w = static_cast<uint32_t>(w);
            out.h = static_cast<uint32_t>(h);
            return out;
        }
        out.offset += size;
        w = w / 2 > 1 ? w / 2 : 1;
        h = h / 2 > 1 ? h / 2 : 1;
    }
}

uint32_t texture_head(build_ctx& b, tex& t, uint32_t k)
{
    const size_t mark = mr::arena_mark(b.mem);
    uint8_t* d = nullptr;
    uint64_t n = 0;
    uint32_t r = read_prefix(b, t.e, WF_TEXTURE, &d, &n);
    if (r != BD_OK) {
        return r;
    }
    ph::cluster c;
    const uint32_t ce = ph::parse(c, b.mem, d, n, t.e.size, false);
    if (ce != ph::CL_OK) {
        mr::arena_reset(b.mem, mark);
        return fail(b, BD_TEXTURE, TX_CLUSTER, ce, k);
    }
    int32_t tb = -1;
    for (uint32_t q = 0; q < c.block_count && tb < 0; ++q) {
        if (ph::block_is(c, q, "PTexture2D") || ph::block_is(c, q, "PTextureCubeMap")) {
            tb = static_cast<int32_t>(q);
        }
    }
    if (tb < 0) {
        mr::arena_reset(b.mem, mark);
        return fail(b, BD_TEXTURE, TX_BLOCK, 0, k);
    }
    if (ph::block_is(c, static_cast<uint32_t>(tb), "PTextureCubeMap")) {
        mr::arena_reset(b.mem, mark);
        return fail(b, BD_TEXTURE, TX_CUBE, 0, k);   // a pack carries no cube (bdpk refuses one)
    }
    const ph::member_desc* mw = ph::member(c, "PTexture2DBase", "m_width");
    const ph::member_desc* mh = ph::member(c, "PTexture2DBase", "m_height");
    const ph::member_desc* ml = ph::member(c, "PTextureCommonBase", "m_mipmapCount");
    const uint64_t aw = mw ? ph::object_at(c, static_cast<uint32_t>(tb), 0, mw->offset, 4) : UINT64_MAX;
    const uint64_t ah = mh ? ph::object_at(c, static_cast<uint32_t>(tb), 0, mh->offset, 4) : UINT64_MAX;
    const uint64_t al = ml ? ph::object_at(c, static_cast<uint32_t>(tb), 0, ml->offset, 4) : UINT64_MAX;
    if (aw == UINT64_MAX || ah == UINT64_MAX || al == UINT64_MAX) {
        mr::arena_reset(b.mem, mark);
        return fail(b, BD_TEXTURE, TX_FIELD, 0, k);
    }
    t.width = le32(d + aw);
    t.height = le32(d + ah);
    const uint64_t levels = static_cast<uint64_t>(le32(d + al)) + 1;
    int32_t format = -1;
    uint32_t formats = 0;
    for (uint32_t q = 0; q < c.shared_count; ++q) {
        if (!ph::str_eq(ph::type_name(c, c.shared[q].type), "PTextureFormatBase")) {
            continue;
        }
        ++formats;
        str v = c.shared[q].data;
        while (v.n > 0 && v.p[v.n - 1] == 0) {
            --v.n;
        }
        format = -1;
        for (uint32_t f = 0; f < sizeof(FORMATS) / sizeof(FORMATS[0]); ++f) {
            if (ph::str_eq(v, FORMATS[f].name)) {
                format = static_cast<int32_t>(f);
            }
        }
    }
    t.links_end = c.links_end;
    mr::arena_reset(b.mem, mark);
    if (formats != 1 || format < 0) {
        return fail(b, BD_TEXTURE, TX_FORMAT, formats, k);
    }
    if (levels > LEVEL_MAX) {
        return fail(b, BD_TEXTURE, TX_LEVELS, 0, k);
    }
    if (t.width == 0 || t.height == 0 || t.width > 0xFFFF || t.height > 0xFFFF) {
        return fail(b, BD_TEXTURE, TX_EDGE, 0, k);
    }
    t.fmt = static_cast<uint32_t>(format);
    t.levels = static_cast<uint32_t>(levels);
    const level last = level_at(t, t.levels - 1);
    if (t.e.size - t.links_end != last.offset + last.size) {
        return fail(b, BD_TEXTURE, TX_PAYLOAD, 0, k);
    }
    uint32_t drop = 0;
    while (((t.width >> drop) > (t.height >> drop) ? (t.width >> drop) : (t.height >> drop)) > b.s->max_tex &&
           drop + 1 < t.levels) {
        ++drop;
    }
    t.drop = drop;
    t.keep_off = level_at(t, drop).offset;
    t.pixels = last.offset + last.size - t.keep_off;
    return BD_OK;
}

// The lowest alpha of one DXT1/DXT5/ARGB8 level (DXT1 punch-through only where c0 <= c1).
uint32_t alpha_min(uint32_t fmt, const uint8_t* src, uint32_t w, uint32_t h)
{
    uint32_t amin = 255;
    if (fmt == FMT_ARGB8) {
        for (uint64_t i = 0; i < static_cast<uint64_t>(w) * h; ++i) {
            amin = src[4 * i + 3] < amin ? src[4 * i + 3] : amin;
        }
        return amin;
    }
    const uint32_t bw = (w + 3) / 4;
    const uint32_t bh = (h + 3) / 4;
    const uint32_t stride = fmt == FMT_DXT1 ? 8 : 16;
    for (uint32_t by = 0; by < bh; ++by) {
        for (uint32_t bx = 0; bx < bw; ++bx) {
            const uint8_t* o = src + (static_cast<uint64_t>(by) * bw + bx) * stride;
            uint32_t pal[8] = {};
            uint64_t bits = 0;
            if (fmt == FMT_DXT5) {
                const uint32_t a0 = o[0];
                const uint32_t a1 = o[1];
                for (uint32_t k = 0; k < 6; ++k) {
                    bits |= static_cast<uint64_t>(o[2 + k]) << (8 * k);
                }
                pal[0] = a0;
                pal[1] = a1;
                if (a0 > a1) {
                    for (uint32_t k = 1; k <= 6; ++k) {
                        pal[1 + k] = ((7 - k) * a0 + k * a1) / 7;
                    }
                } else {
                    for (uint32_t k = 1; k <= 4; ++k) {
                        pal[1 + k] = ((5 - k) * a0 + k * a1) / 5;
                    }
                    pal[6] = 0;
                    pal[7] = 255;
                }
                o += 8;
            }
            const uint32_t c0 = static_cast<uint32_t>(o[0]) | (static_cast<uint32_t>(o[1]) << 8);
            const uint32_t c1 = static_cast<uint32_t>(o[2]) | (static_cast<uint32_t>(o[3]) << 8);
            const uint32_t idx = le32(o + 4);
            for (uint32_t k = 0; k < 16; ++k) {
                const uint32_t x = bx * 4 + (k & 3);
                const uint32_t y = by * 4 + (k >> 2);
                if (x >= w || y >= h) {
                    continue;
                }
                uint32_t a = 255;
                if (fmt == FMT_DXT5) {
                    a = pal[(bits >> (3 * k)) & 7u];
                } else if (!(c0 > c1) && ((idx >> (2 * k)) & 3u) == 3) {
                    a = 0;
                }
                amin = a < amin ? a : amin;
            }
        }
    }
    return amin;
}

// ---- geometry ----
struct xf {
    double r0[3], r1[3], r2[3], t[3];
    double nrm[3][3];
    double det;
};

bool make_xform(const sc::instance& in, xf* x)
{
    const double (*w)[3] = in.world;
    for (uint32_t k = 0; k < 3; ++k) {
        x->r0[k] = w[0][k];
        x->r1[k] = w[1][k];
        x->r2[k] = w[2][k];
        x->t[k] = w[3][k];
    }
    const double* r0 = x->r0;
    const double* r1 = x->r1;
    const double* r2 = x->r2;
    x->det = r0[0] * (r1[1] * r2[2] - r1[2] * r2[1]) - r0[1] * (r1[0] * r2[2] - r1[2] * r2[0]) +
             r0[2] * (r1[0] * r2[1] - r1[1] * r2[0]);
    if (x->det == 0.0) {
        return false;
    }
    const double* m[3] = {r0, r1, r2};
    double inv[3][3];
    for (uint32_t i = 0; i < 3; ++i) {
        for (uint32_t j = 0; j < 3; ++j) {
            inv[i][j] = (m[(j + 1) % 3][(i + 1) % 3] * m[(j + 2) % 3][(i + 2) % 3] -
                         m[(j + 1) % 3][(i + 2) % 3] * m[(j + 2) % 3][(i + 1) % 3]) /
                        x->det;
        }
    }
    for (uint32_t i = 0; i < 3; ++i) {
        for (uint32_t j = 0; j < 3; ++j) {
            x->nrm[i][j] = inv[j][i];
        }
    }
    return true;
}

void xf_point(const xf& x, const double p[3], double out[3])
{
    for (uint32_t k = 0; k < 3; ++k) {
        out[k] = p[0] * x.r0[k] + p[1] * x.r1[k] + p[2] * x.r2[k] + x.t[k];
    }
}

void xf_normal(const xf& x, const double n[3], double out[3])
{
    double v[3];
    for (uint32_t k = 0; k < 3; ++k) {
        v[k] = n[0] * x.nrm[0][k] + n[1] * x.nrm[1][k] + n[2] * x.nrm[2][k];
    }
    double len = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len == 0.0) {
        len = 1.0;
    }
    for (uint32_t k = 0; k < 3; ++k) {
        out[k] = v[k] / len;
    }
}

// min(255, round(v * 256)), half to even; false for NaN, infinity or a value below -0.5.
bool colour_byte(double v, uint8_t* out)
{
    const double x = v * 256.0;
    if (!(x >= -0.5) || isinf(x)) {
        return false;
    }
    if (x >= 255.5) {
        *out = 255;
        return true;
    }
    int32_t i = static_cast<int32_t>(x);
    const double frac = x - static_cast<double>(i);
    if (frac > 0.5 || (frac == 0.5 && (i & 1) != 0)) {
        ++i;
    }
    *out = static_cast<uint8_t>(i > 255 ? 255 : i);
    return true;
}

double vsum3(const double a[3], const double b[3])
{
    double acc = 0.0;
    for (uint32_t k = 0; k < 3; ++k) {
        acc += a[k] * b[k];
    }
    return acc;
}

// look_at: world to view, row vectors, right-handed (the view looks down -Z), up = +Y.
bool look_at(const double eye[3], const double target[3], double m[16])
{
    double z[3] = {eye[0] - target[0], eye[1] - target[1], eye[2] - target[2]};
    double len = sqrt(vsum3(z, z));
    if (!(len > 0.0)) {
        return false;
    }
    for (double& v : z) {
        v /= len;
    }
    const double up[3] = {0.0, 1.0, 0.0};
    double x[3] = {up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]};
    len = sqrt(vsum3(x, x));
    if (!(len > 0.0)) {
        return false;
    }
    for (double& v : x) {
        v /= len;
    }
    const double y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    const double out[16] = {x[0], y[0], z[0], 0.0, x[1], y[1], z[1], 0.0, x[2], y[2], z[2], 0.0,
                            -vsum3(x, eye), -vsum3(y, eye), -vsum3(z, eye), 1.0};
    memcpy(m, out, sizeof(out));
    return true;
}

struct frustum {
    double p[6][4];
};

bool make_frustum(const cam& c, frustum* fr)
{
    const double margin = 1.05;
    double f[3] = {c.target[0] - c.eye[0], c.target[1] - c.eye[1], c.target[2] - c.eye[2]};
    double len = sqrt(vsum3(f, f));
    if (!(len > 0.0)) {
        return false;
    }
    for (double& v : f) {
        v /= len;
    }
    double r[3] = {f[1] * 0.0 - f[2] * 1.0, f[2] * 0.0 - f[0] * 0.0, f[0] * 1.0 - f[1] * 0.0};
    len = sqrt(vsum3(r, r));
    if (!(len > 0.0)) {
        return false;
    }
    for (double& v : r) {
        v /= len;
    }
    const double u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    const double ty = tan(c.fov_deg * DEG_TO_RAD / 2) * margin;
    const double tx = ty * (c.cull_aspect > 0.0 ? c.cull_aspect : c.aspect);
    double near_p[3];
    double far_p[3];
    for (uint32_t k = 0; k < 3; ++k) {
        near_p[k] = c.eye[k] + f[k] * c.near_z;
        far_p[k] = c.eye[k] + f[k] * c.far_z;
    }
    double n[6][3];
    for (uint32_t k = 0; k < 3; ++k) {
        n[0][k] = f[k];
        n[1][k] = -f[k];
        n[2][k] = f[k] * tx - r[k];
        n[3][k] = f[k] * tx + r[k];
        n[4][k] = f[k] * ty - u[k];
        n[5][k] = f[k] * ty + u[k];
    }
    const double* at[6] = {near_p, far_p, c.eye, c.eye, c.eye, c.eye};
    for (uint32_t q = 0; q < 6; ++q) {
        for (uint32_t k = 0; k < 3; ++k) {
            fr->p[q][k] = n[q][k];
        }
        fr->p[q][3] = -vsum3(n[q], at[q]);
    }
    return true;
}

bool aabb_outside(const frustum& fr, const double lo[3], const double hi[3])
{
    for (uint32_t q = 0; q < 6; ++q) {
        const double* p = fr.p[q];
        const double x = p[0] >= 0 ? hi[0] : lo[0];
        const double y = p[1] >= 0 ? hi[1] : lo[1];
        const double z = p[2] >= 0 ? hi[2] : lo[2];
        if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0) {
            return true;
        }
    }
    return false;
}

bool tri_cut(const spec& s, const double* wp, const uint32_t* tri)
{
    for (uint32_t k = 0; k < s.cut_count; ++k) {
        const box& bx = s.cuts[k];
        bool all = true;
        bool any = false;
        for (uint32_t o = 0; o < 3; ++o) {
            const double* q = wp + 3ull * tri[o];
            if (!(bx.x0 <= q[0] && q[0] <= bx.x1 && bx.z0 <= q[2] && q[2] <= bx.z1 && q[1] <= bx.y1)) {
                all = false;
            }
            if (q[1] > bx.y0) {
                any = true;
            }
        }
        if (all && any) {
            return true;
        }
    }
    return false;
}

int compare_draws(const void* a, const void* b)
{
    const draw& x = *static_cast<const draw*>(a);
    const draw& y = *static_cast<const draw*>(b);
    const uint32_t gx = (x.flags & bk::DRAW_SHADOW_DECAL) != 0 ? 2 : (x.flags & bk::DRAW_CUTOUT) != 0 ? 1 : 0;
    const uint32_t gy = (y.flags & bk::DRAW_SHADOW_DECAL) != 0 ? 2 : (y.flags & bk::DRAW_CUTOUT) != 0 ? 1 : 0;
    if (gx != gy) {
        return gx < gy ? -1 : 1;
    }
    if (x.material != y.material) {
        return x.material < y.material ? -1 : 1;
    }
    if (x.instance != y.instance) {
        return x.instance < y.instance ? -1 : 1;
    }
    return x.seq < y.seq ? -1 : x.seq > y.seq ? 1 : 0;   // a stable sort
}

// A zone's drop rule: the diffuse texture's file name (after the last '/') starts with the prefix, ASCII case folded.
bool drop_hit(const spec& s, const sc::material& m)
{
    if (s.drop_count == 0 || !m.has_texture) {
        return false;
    }
    uint32_t at = m.texture.n;
    while (at > 0 && m.texture.p[at - 1] != '/') {
        --at;
    }
    const uint8_t* base = m.texture.p + at;
    const uint32_t n = m.texture.n - at;
    for (uint32_t k = 0; k < s.drop_count; ++k) {
        const char* pre = s.drop_tex[k];
        const uint32_t len = static_cast<uint32_t>(strlen(pre));
        if (len == 0 || len > n) {
            continue;
        }
        uint32_t q = 0;
        for (; q < len; ++q) {
            uint8_t a = base[q];
            uint8_t c = static_cast<uint8_t>(pre[q]);
            a = a >= 'A' && a <= 'Z' ? static_cast<uint8_t>(a + 32) : a;
            c = c >= 'A' && c <= 'Z' ? static_cast<uint8_t>(c + 32) : c;
            if (a != c) {
                break;
            }
        }
        if (q == len) {
            return true;
        }
    }
    return false;
}

// "nodename<N>" with N below the object count joins PS2 object N; anything else does not join (-1).
int64_t object_index(str name, uint32_t count)
{
    if (name.n <= 8 || memcmp(name.p, "nodename", 8) != 0) {
        return -1;
    }
    uint64_t v = 0;
    for (uint32_t k = 8; k < name.n; ++k) {
        const uint8_t c = name.p[k];
        if (c < '0' || c > '9') {
            return -1;
        }
        v = v * 10 + (c - '0');
        if (v > 0xFFFFFFFFull) {
            v = 0x100000000ull;   // past any table; the rest must still be digits
        }
    }
    return v < count ? static_cast<int64_t>(v) : -1;
}

// The PS2 map pack: u32 slot count, u32 sizes, slots packed from 0x100. The slot holding YM00 is the map file; its
// section table sits at YM00+0x10 (u32 count, then type << 24 | offset in 16-byte units); type 30 is the object table
// (u32 count, 0x30-byte records from +0x10). False: the layout does not hold, and every draw takes the fallback state.
bool ps2_objects(build_ctx& b, const uint8_t* d, uint64_t n, ps2_object** out, uint32_t* count)
{
    if (n < 4) {
        return false;
    }
    const uint32_t slots = le32(d);
    if (slots == 0 || slots > 64 || 4ull + 4ull * slots > 0x100 || 4ull + 4ull * slots > n) {
        return false;
    }
    uint64_t at = 0x100;
    uint64_t base = UINT64_MAX;
    uint64_t end = 0;
    for (uint32_t k = 0; k < slots; ++k) {
        const uint64_t sz = le32(d + 4 + 4ull * k);
        if (sz == 0) {
            continue;
        }
        if (at + sz > n) {
            return false;
        }
        for (uint64_t q = at; q + 4 <= at + sz; ++q) {
            if (d[q] == 'Y' && d[q + 1] == 'M' && d[q + 2] == '0' && d[q + 3] == '0') {
                base = q;
                break;
            }
        }
        if (base != UINT64_MAX) {
            end = at + sz;
            break;
        }
        at += sz;
    }
    if (base == UINT64_MAX || base + 0x14 > n) {
        return false;
    }
    const uint32_t cnt = le32(d + base + 0x10);
    if (cnt > 64 || base + 0x14 + 4ull * (cnt + 1ull) > end) {
        return false;
    }
    for (uint32_t k = 0; k < cnt; ++k) {
        const uint32_t ent = le32(d + base + 0x14 + 4ull * k);
        if ((ent >> 24) != 30) {
            continue;
        }
        const uint64_t o = ent & 0xFFFFFFu;
        const uint64_t nx = le32(d + base + 0x14 + 4ull * (k + 1)) & 0xFFFFFFu;
        const uint64_t s_at = base + 0x10 + o * 16;
        if (s_at + 4 > n) {
            return false;
        }
        const uint64_t c = le32(d + s_at);
        if (nx < o || s_at + (nx - o) * 16 > end || (nx - o) * 16 < 16 + c * 0x30) {
            return false;
        }
        ps2_object* objs = static_cast<ps2_object*>(mr::arena_alloc(b.mem, sizeof(ps2_object) * (c + 1)));
        if (objs == nullptr) {
            return false;
        }
        for (uint64_t i = 0; i < c; ++i) {
            const uint8_t* r = d + s_at + 16 + i * 0x30;
            objs[i].f = le32(r + 0x0C);
            objs[i].b17 = r[0x17];
            objs[i].b1c = r[0x1C];
            objs[i].b1e = r[0x1E];
            objs[i].b1f = r[0x1F];
        }
        *out = objs;
        *count = static_cast<uint32_t>(c);
        return true;
    }
    return false;
}

// The game's per-piece state (handler 0x2F4839, setter 0x1E69A0, pass choice 0x1E2AF0) in its static case: map fade
// 1.0, every visibility group on, no runtime alpha table, no z-bias.
void draw_state(const ps2_object& o, uint32_t m_flag, uint32_t extra_flag, double alpha_threshold,
                bool no_zwrite_variant, uint32_t* flags, uint32_t* group, double* ref)
{
    const uint32_t f = o.f;
    const uint32_t sel = (f >> 1) & 7u;
    const uint32_t mode = (f >> 16) & 3u;
    const bool noz = (f & 0x10000400u) != 0;
    uint32_t zw = 1;
    uint32_t at = 1;
    uint32_t two = 0;
    uint32_t blend = 0;
    double r = 0.0;
    if (mode == 2) {
        zw = 0;
        blend = 1;
    }
    if (noz) {
        zw = 0;
        r = 0.0;
        if (sel != 0) {
            blend = sel;
        }
    } else if (sel != 0) {
        two = 1;
        r = static_cast<double>(o.b17 != 0 ? o.b17 : 96) / 128.0;
        blend = sel;
    } else if (mode == 0) {
        r = 0.5;
    } else {
        r = 0.0;
        at = mode == 2 ? 1 : 0;
    }
    uint32_t code = blend == 0   ? bk::BLEND_NONE
                    : blend == 2 ? bk::BLEND_ADD
                    : blend == 3 ? bk::BLEND_SUB
                                 : bk::BLEND_ALPHA;
    if ((m_flag & 1u) != 0) {
        code = bk::BLEND_NONE;
    }
    if (alpha_threshold > 0.0) {
        r = alpha_threshold;
    }
    const bool opaque = two == 0 && !noz && zw != 0 && code == bk::BLEND_NONE;
    if ((extra_flag & 0x2000u) != 0) {
        two = 1;
    }
    uint32_t fl = code << bk::BLEND_SHIFT;
    if (two != 0) {
        fl |= bk::DRAW_TWO_PASS;
        if (code != bk::BLEND_NONE && no_zwrite_variant) {
            fl |= bk::DRAW_NO_ZWRITE;
        }
    } else if (noz) {
        fl |= bk::DRAW_NO_ZTEST | bk::DRAW_NO_ZWRITE | bk::DRAW_ALPHA_TEST;
    } else {
        if (zw == 0) {
            fl |= bk::DRAW_NO_ZWRITE;
        }
        if (at != 0) {
            fl |= bk::DRAW_ALPHA_TEST;
        }
    }
    if (noz && two == 0) {
        *group = bk::GROUP_SKY;
    } else if (opaque && two == 0) {
        *group = bk::GROUP_OPAQUE;
    } else if (code == bk::BLEND_ADD || code == bk::BLEND_SUB) {
        *group = bk::GROUP_ADDSUB;
    } else {
        *group = bk::GROUP_BLEND;
    }
    *flags = fl;
    *ref = r;
}

// No PS2 object: the version 1 renderer's handling as a version 2 state.
void fallback_state(uint32_t draw_flags, uint32_t* flags, uint32_t* group, double* ref)
{
    if ((draw_flags & bk::DRAW_SHADOW_DECAL) != 0) {
        *flags = (bk::BLEND_ALPHA << bk::BLEND_SHIFT) | bk::DRAW_NO_ZWRITE | bk::DRAW_ALPHA_TEST;
        *group = bk::GROUP_BLEND;
        *ref = 0.0;
    } else if ((draw_flags & bk::DRAW_CUTOUT) != 0) {
        *flags = bk::DRAW_ALPHA_TEST;
        *group = bk::GROUP_OPAQUE;
        *ref = 0.5;
    } else {
        *flags = 0;
        *group = bk::GROUP_OPAQUE;
        *ref = 0.0;
    }
}

// Version 2 order: sky, opaque (by material, instance, segment), blended, additive/subtract; the last three in the
// game's order (m_specialRenderOrder, PS2 object, instance, segment).
int compare_draws_v2(const void* a, const void* b)
{
    const draw& x = *static_cast<const draw*>(a);
    const draw& y = *static_cast<const draw*>(b);
    if (x.group != y.group) {
        return x.group < y.group ? -1 : 1;
    }
    if (x.group == bk::GROUP_OPAQUE) {
        if (x.material != y.material) {
            return x.material < y.material ? -1 : 1;
        }
    } else {
        if (x.render_order != y.render_order) {
            return x.render_order < y.render_order ? -1 : 1;
        }
        if (x.object != y.object) {
            return x.object < y.object ? -1 : 1;
        }
    }
    if (x.instance != y.instance) {
        return x.instance < y.instance ? -1 : 1;
    }
    if (x.segment != y.segment) {
        return x.segment < y.segment ? -1 : 1;
    }
    return x.seq < y.seq ? -1 : x.seq > y.seq ? 1 : 0;
}

bool name_ok(const char* z)
{
    const size_t n = z != nullptr ? strlen(z) : 0;
    if (n == 0 || n > 15) {
        return false;
    }
    for (size_t k = 0; k < n; ++k) {
        if (static_cast<uint8_t>(z[k]) < 0x20 || static_cast<uint8_t>(z[k]) >= 0x80) {
            return false;
        }
    }
    return true;
}

bool spec_ok(const spec& s)
{
    if (!name_ok(s.map) || s.folder == nullptr || s.folder[0] == '\0' || strlen(s.folder) > 64 || s.max_tex == 0 ||
        s.view_count > bk::CAMERA_MAX || s.cut_count > 64 || s.cull_count > bk::CAMERA_MAX ||
        (s.format != bk::VERSION_1 && s.format != bk::VERSION_2) || s.drop_count > DROP_MAX ||
        (s.drop_count > 0 && s.drop_tex == nullptr) ||
        !(s.cull_aspect == 0.0 || (s.cull_aspect >= 1.0 && s.cull_aspect <= 4.0))) {
        return false;
    }
    for (uint32_t k = 0; k < s.drop_count; ++k) {
        const char* z = s.drop_tex[k];
        const size_t n = z != nullptr ? strlen(z) : 0;
        if (n == 0 || n > DROP_NAME_MAX) {
            return false;
        }
        for (size_t q = 0; q < n; ++q) {
            const uint8_t c = static_cast<uint8_t>(z[q]);
            if (c <= 0x20 || c >= 0x7F || c == '/') {
                return false;
            }
        }
    }
    for (const char* q = s.folder; *q != '\0'; ++q) {
        const uint8_t c = static_cast<uint8_t>(*q);
        if (c < 0x20 || c >= 0x80 || c == '\\') {
            return false;
        }
    }
    for (uint32_t k = 0; k < s.cut_count; ++k) {
        const box& b = s.cuts[k];
        const double v[6] = {b.x0, b.y0, b.z0, b.x1, b.y1, b.z1};
        for (double x : v) {
            if (!isfinite(x)) {
                return false;
            }
        }
    }
    for (uint32_t k = 0; k < s.view_count; ++k) {
        const view& v = s.views[k];
        if (!name_ok(v.name) || !(v.fov_deg >= 10.0 && v.fov_deg <= 120.0) || !(v.near_z > 0.0) ||
            !(v.near_z < v.far_z) || !(v.far_z <= 1e5)) {
            return false;
        }
        for (uint32_t q = 0; q < 3; ++q) {
            if (!isfinite(v.eye[q]) || !isfinite(v.target[q])) {
                return false;
            }
        }
    }
    for (uint32_t k = 0; k < s.cull_count; ++k) {
        if (!name_ok(s.cull[k])) {
            return false;
        }
    }
    return true;
}

uint32_t run(build_ctx& b, const wchar_t* vbf_path, uint32_t head_bytes)
{
    result& res = *b.r;
    const spec& s = *b.s;
    if (!spec_ok(s)) {
        return fail(b, BD_SPEC);
    }
    if (!mr::arena_init(b.mem, ARENA_CAP)) {
        return fail(b, BD_MEMORY);
    }
    uint32_t e = mr::open(b.ar, b.mem, g_index, vbf_path, b.cancel, b.cctx);
    if (e == mr::RD_CANCELLED) {
        return fail(b, BD_CANCELLED);
    }
    if (e != mr::RD_OK) {
        return e == mr::RD_MEMORY ? fail(b, BD_MEMORY) : fail(b, BD_ARCHIVE, e);
    }
    fault_here(1);
    if (stop(b)) {
        return fail(b, BD_CANCELLED);
    }
    path_buf cp;
    cp.reset();
    cp.add("gamedata/d3d11/artdata/map/");
    cp.add(s.folder);
    cp.add("/");
    cp.add(s.map);
    cp.add(".dae.phyre");
    mr::entry ce;
    if (!cp.ok || !mr::find(b.ar, cp.p, cp.n, &ce)) {
        return fail(b, BD_FILE, WF_CLUSTER);
    }
    uint8_t* cd = nullptr;
    e = read_whole(b, ce, WF_CLUSTER, &cd);
    if (e != BD_OK) {
        return e;
    }
    uint8_t cluster_sha[32];
    ilc::sha256(cd, static_cast<size_t>(ce.size), cluster_sha);
    sc::scene scn;
    sc::fault sf;
    if (sc::load(scn, b.mem, cd, ce.size, &sf, b.cancel, b.cctx) != sc::SC_OK) {
        return sf.code == sc::SC_CANCELLED ? fail(b, BD_CANCELLED) : fail(b, BD_SCENE, sf.code, sf.detail, sf.index);
    }
    if (stop(b)) {
        return fail(b, BD_CANCELLED);
    }
    // camera records: the cluster's own perspective camera, then the zone row's views
    cam cams[bk::CAMERA_MAX];
    uint32_t ncam = 0;
    if (scn.cam.present) {
        cam& c = cams[ncam++];
        memset(&c, 0, sizeof(c));
        memcpy(c.name, "scene_persp", 11);
        memcpy(c.eye, scn.cam.eye, sizeof(c.eye));
        memcpy(c.target, scn.cam.target, sizeof(c.target));
        c.fov_deg = scn.cam.fov_deg;
        c.near_z = scn.cam.near_z;
        c.far_z = scn.cam.far_z;
        c.aspect = scn.cam.aspect;
    }
    for (uint32_t k = 0; k < s.view_count; ++k) {
        if (ncam >= bk::CAMERA_MAX) {
            return fail(b, BD_LIMIT, 6);
        }
        cam& c = cams[ncam++];
        memset(&c, 0, sizeof(c));
        memcpy(c.name, s.views[k].name, strlen(s.views[k].name));
        memcpy(c.eye, s.views[k].eye, sizeof(c.eye));
        memcpy(c.target, s.views[k].target, sizeof(c.target));
        c.fov_deg = s.views[k].fov_deg;
        c.near_z = s.views[k].near_z;
        c.far_z = s.views[k].far_z;
        c.aspect = 16.0 / 9.0;
    }
    frustum fr[bk::CAMERA_MAX];
    uint32_t nfr = 0;
    if (s.cull_count > 0) {
        for (uint32_t k = 0; k < ncam; ++k) {
            bool want = false;
            for (uint32_t q = 0; q < s.cull_count; ++q) {
                want = want || strcmp(cams[k].name, s.cull[q]) == 0;
            }
            if (want) {
                cams[k].cull_aspect = s.cull_aspect;
                if (!make_frustum(cams[k], &fr[nfr])) {
                    return fail(b, BD_GEOMETRY, GE_CAMERA, k);
                }
                ++nfr;
            }
        }
        if (nfr != s.cull_count) {
            return fail(b, BD_SPEC, 2);
        }
    }
    // pass 1: which segments are kept (BGnpc, culling), and the buffer sizes
    xf* xfs = static_cast<xf*>(mr::arena_alloc(b.mem, sizeof(xf) * (scn.inst_count + 1ull)));
    uint8_t* kept = static_cast<uint8_t*>(mr::arena_zalloc(b.mem, scn.seg_count + 1ull));
    if (xfs == nullptr || kept == nullptr) {
        return fail(b, BD_MEMORY);
    }
    uint64_t vtotal = 0;
    uint64_t itotal = 0;
    uint32_t nkept = 0;
    uint64_t work = 0;
    for (uint32_t i = 0; i < scn.inst_count; ++i) {
        const sc::instance& in = scn.inst[i];
        if (i % sc::POLL_EVERY == 0 && stop(b)) {
            return fail(b, BD_CANCELLED);
        }
        if (!make_xform(in, &xfs[i])) {
            return fail(b, BD_GEOMETRY, GE_DET, 0, i);
        }
        for (uint32_t q = 0; q < in.seg_count; ++q) {
            const uint32_t gi = in.seg_first + q;
            const sc::segment& g = scn.segs[gi];
            const sc::material& m = scn.mats[g.material];
            if (contains(m.name, "BGnpc", false) && s.keep_bgnpc == 0) {
                continue;
            }
            if (drop_hit(s, m)) {
                ++res.culled;
                continue;
            }
            if (nfr > 0) {
                work += g.vertex_count;
                if (work > sc::WORK_MAX) {
                    return fail(b, BD_LIMIT, 8);
                }
                const sc::stream* pos = sc::either(scn, g, "Vertex", "SkinnableVertex");
                if (pos == nullptr || pos->ncomp < 3 || pos->count < g.vertex_count) {
                    return fail(b, BD_GEOMETRY, GE_STREAM, 1, g.index);
                }
                double lo[3] = {};
                double hi[3] = {};
                for (uint32_t v = 0; v < g.vertex_count; ++v) {
                    const double p[3] = {sc::value(scn, *pos, v, 0), sc::value(scn, *pos, v, 1),
                                         sc::value(scn, *pos, v, 2)};
                    double w[3];
                    xf_point(xfs[i], p, w);
                    for (uint32_t a = 0; a < 3; ++a) {
                        lo[a] = v == 0 ? w[a] : sc::py_min(lo[a], w[a]);
                        hi[a] = v == 0 ? w[a] : sc::py_max(hi[a], w[a]);
                    }
                }
                bool all_out = true;
                for (uint32_t f = 0; f < nfr && all_out; ++f) {
                    all_out = aabb_outside(fr[f], lo, hi);
                }
                if (all_out) {
                    ++res.culled;
                    continue;
                }
            }
            kept[gi] = 1;
            ++nkept;
            vtotal += g.vertex_count;
            itotal += g.index_count;
        }
    }
    if (vtotal > bk::VERTEX_MAX || itotal > bk::INDEX_MAX) {
        return fail(b, BD_LIMIT, vtotal > bk::VERTEX_MAX ? 1 : 2);
    }
    uint8_t* vbuf = static_cast<uint8_t*>(mr::arena_alloc(b.mem, vtotal * bk::VERTEX_STRIDE + 16));
    uint32_t* ibuf = static_cast<uint32_t*>(mr::arena_alloc(b.mem, itotal * 4 + 16));
    draw* draws = static_cast<draw*>(mr::arena_zalloc(b.mem, sizeof(draw) * (nkept + 1ull)));
    int32_t* mat_index = static_cast<int32_t*>(mr::arena_alloc(b.mem, 4ull * scn.mat_count + 4));
    used_mat* mats = static_cast<used_mat*>(mr::arena_zalloc(b.mem, sizeof(used_mat) * (scn.mat_count + 1ull)));
    if (vbuf == nullptr || ibuf == nullptr || draws == nullptr || mat_index == nullptr || mats == nullptr) {
        return fail(b, BD_MEMORY);
    }
    for (uint32_t m = 0; m < scn.mat_count; ++m) {
        mat_index[m] = -1;
    }
    // pass 2: vertices, indices and draws in instance and segment order
    uint32_t nmat = 0;
    uint32_t ndraw = 0;
    uint32_t vcount = 0;
    uint32_t icount = 0;
    double blo[3] = {1e30, 1e30, 1e30};
    double bhi[3] = {-1e30, -1e30, -1e30};
    for (uint32_t i = 0; i < scn.inst_count; ++i) {
        const sc::instance& in = scn.inst[i];
        const xf& x = xfs[i];
        if (i % sc::POLL_EVERY == 0 && stop(b)) {
            return fail(b, BD_CANCELLED);
        }
        if (i == scn.inst_count / 2) {
            fault_here(3);
        }
        for (uint32_t q = 0; q < in.seg_count; ++q) {
            const uint32_t gi = in.seg_first + q;
            if (kept[gi] == 0) {
                continue;
            }
            const sc::segment& g = scn.segs[gi];
            const sc::material& m = scn.mats[g.material];
            if (mat_index[g.material] < 0) {
                mat_index[g.material] = static_cast<int32_t>(nmat);
                mats[nmat++].src = static_cast<uint32_t>(g.material);
            }
            const sc::stream* pos = sc::either(scn, g, "Vertex", "SkinnableVertex");
            const sc::stream* nor = sc::either(scn, g, "Normal", "SkinnableNormal");
            const sc::stream* uv = sc::find_stream(scn, g, "ST", 0);
            const sc::stream* col = sc::find_stream(scn, g, "Color", 0);
            if (pos == nullptr || nor == nullptr || uv == nullptr || col == nullptr || pos->ncomp < 3 ||
                nor->ncomp < 3 || uv->ncomp != 2 || col->ncomp < 4 || pos->count < g.vertex_count ||
                nor->count < g.vertex_count || uv->count < g.vertex_count || col->count < g.vertex_count) {
                return fail(b, BD_GEOMETRY, GE_STREAM, 2, g.index);
            }
            const size_t mark = mr::arena_mark(b.mem);
            double* wp = static_cast<double*>(mr::arena_alloc(b.mem, 24ull * g.vertex_count + 24));
            uint32_t* ix = static_cast<uint32_t*>(mr::arena_alloc(b.mem, 4ull * g.index_count + 16));
            if (wp == nullptr || ix == nullptr) {
                return fail(b, BD_MEMORY);
            }
            draw& d = draws[ndraw];
            d.lo[0] = d.lo[1] = d.lo[2] = 1e30;
            d.hi[0] = d.hi[1] = d.hi[2] = -1e30;
            for (uint32_t v = 0; v < g.vertex_count; ++v) {
                const double p[3] = {sc::value(scn, *pos, v, 0), sc::value(scn, *pos, v, 1),
                                     sc::value(scn, *pos, v, 2)};
                const double nn[3] = {sc::value(scn, *nor, v, 0), sc::value(scn, *nor, v, 1),
                                      sc::value(scn, *nor, v, 2)};
                double wpos[3];
                double wn[3];
                xf_point(x, p, wpos);
                xf_normal(x, nn, wn);
                memcpy(wp + 3ull * v, wpos, sizeof(wpos));
                for (uint32_t a = 0; a < 3; ++a) {
                    d.lo[a] = sc::py_min(d.lo[a], wpos[a]);
                    d.hi[a] = sc::py_max(d.hi[a], wpos[a]);
                }
                uint8_t* out = vbuf + static_cast<uint64_t>(vcount + v) * bk::VERTEX_STRIDE;
                const double fl[8] = {wpos[0], wpos[1], wpos[2], wn[0], wn[1], wn[2], sc::value(scn, *uv, v, 0),
                                      sc::value(scn, *uv, v, 1)};
                for (uint32_t k = 0; k < 8; ++k) {
                    float f = 0;
                    if (!to_f32(fl[k], &f)) {
                        return fail(b, BD_GEOMETRY, GE_FLOAT, 1, g.index);
                    }
                    putf(out + 4 * k, f);
                }
                for (uint32_t k = 0; k < 4; ++k) {
                    if (!colour_byte(sc::value(scn, *col, v, k), out + 32 + k)) {
                        return fail(b, BD_GEOMETRY, GE_COLOUR, 0, g.index);
                    }
                }
            }
            for (uint32_t k = 0; k < g.index_count; ++k) {
                uint16_t v = 0;
                memcpy(&v, scn.c.d + g.ib_at + 2ull * k, 2);
                ix[k] = v;
            }
            if (x.det < 0) {
                for (uint32_t t = 0; t + 2 < g.index_count; t += 3) {
                    const uint32_t tmp = ix[t + 1];
                    ix[t + 1] = ix[t + 2];
                    ix[t + 2] = tmp;
                }
            }
            uint32_t n = g.index_count;
            if (s.cut_count > 0) {
                uint32_t keep = 0;
                for (uint32_t t = 0; t + 2 < g.index_count; t += 3) {
                    if (tri_cut(s, wp, ix + t)) {
                        ++res.cut_triangles;
                        continue;
                    }
                    ix[keep] = ix[t];
                    ix[keep + 1] = ix[t + 1];
                    ix[keep + 2] = ix[t + 2];
                    keep += 3;
                }
                n = keep;
            }
            d.index_start = icount;
            for (uint32_t k = 0; k < n; ++k) {
                ibuf[icount + k] = vcount + ix[k];
            }
            icount += n;
            mr::arena_reset(b.mem, mark);
            uint32_t flags = 0;
            if (contains(m.name, "BGnpc", false)) {
                flags |= bk::DRAW_BGNPC;
            }
            for (uint32_t k = 0; k < g.stream_count; ++k) {
                const str sem = scn.streams[g.stream_first + k].semantic;
                if (sem.n >= 9 && memcmp(sem.p, "Skinnable", 9) == 0) {
                    flags |= bk::DRAW_SKINNED_SOURCE;
                }
            }
            if (contains(m.name, "kage", true) || contains(m.name, "shadow", true)) {
                flags |= bk::DRAW_SHADOW_DECAL;
            }
            if (in.index > 0xFFFF || g.index > 0xFFFF) {
                return fail(b, BD_LIMIT, 5);
            }
            d.index_count = n;
            d.vertex_start = vcount;
            d.vertex_count = g.vertex_count;
            d.material = static_cast<uint32_t>(mat_index[g.material]);
            d.flags = flags;
            d.instance = in.index;
            d.segment = g.index;
            d.extra_flag = in.extra_flag;
            d.render_order = in.render_order;
            d.alpha = in.alpha_threshold;
            d.seq = ndraw;
            for (uint32_t a = 0; a < 3; ++a) {
                blo[a] = sc::py_min(blo[a], d.lo[a]);
                bhi[a] = sc::py_max(bhi[a], d.hi[a]);
            }
            vcount += g.vertex_count;
            ++ndraw;
        }
    }
    if (stop(b)) {
        return fail(b, BD_CANCELLED);
    }
    if (nmat > bk::MATERIAL_MAX) {
        return fail(b, BD_LIMIT, 3);
    }
    // materials: textures by first use of their import path, then the shader switches
    tex* texs = static_cast<tex*>(mr::arena_zalloc(b.mem, sizeof(tex) * (nmat + 1ull)));
    if (texs == nullptr) {
        return fail(b, BD_MEMORY);
    }
    uint32_t ntex = 0;
    for (uint32_t k = 0; k < nmat; ++k) {
        const sc::material& m = scn.mats[mats[k].src];
        mats[k].tex = -1;
        if (!m.has_texture || m.texture.n == 0) {
            continue;
        }
        for (uint32_t t = 0; t < ntex; ++t) {
            if (texs[t].import.n == m.texture.n && memcmp(texs[t].import.p, m.texture.p, m.texture.n) == 0) {
                mats[k].tex = static_cast<int32_t>(t);
                break;
            }
        }
        if (mats[k].tex < 0) {
            texs[ntex].import = m.texture;
            mats[k].tex = static_cast<int32_t>(ntex++);
        }
    }
    if (ntex > bk::TEXTURE_MAX) {
        return fail(b, BD_LIMIT, 4);
    }
    e = resolve(b, texs, ntex);
    if (e != BD_OK) {
        return e;
    }
    for (uint32_t k = 0; k < nmat; ++k) {
        const sc::material& m = scn.mats[mats[k].src];
        if (m.colour_n != 0 && m.colour_n != 4) {
            return fail(b, BD_GEOMETRY, GE_MATERIAL, 0, k);
        }
        const str v = m.has_variant ? m.variant : str{nullptr, 0};
        bool cached = false;
        for (uint32_t q = 0; q < k && !cached; ++q) {
            const sc::material& o = scn.mats[mats[q].src];
            const str ov = o.has_variant ? o.variant : str{nullptr, 0};
            if (ov.n == v.n && (v.n == 0 || memcmp(ov.p, v.p, v.n) == 0)) {
                mats[k].sw = mats[q].sw;
                cached = true;
            }
        }
        if (!cached) {
            if (stop(b)) {
                return fail(b, BD_CANCELLED);
            }
            e = switches(b, v, &mats[k].sw);
            if (e != BD_OK) {
                return e;
            }
        }
        mats[k].flags = (mats[k].sw & MATERIAL_SWITCH_MASK) | (m.flag & 3u);
    }
    uint64_t tex_bytes = 0;
    for (uint32_t k = 0; k < ntex; ++k) {
        if (stop(b)) {
            return fail(b, BD_CANCELLED);
        }
        e = texture_head(b, texs[k], k);
        if (e != BD_OK) {
            return e;
        }
        if (texs[k].pixels > bk::TEXTURE_ONE_MAX) {
            return fail(b, BD_BUDGET, 3, 0, k);
        }
        tex_bytes += texs[k].pixels;
    }
    if (tex_bytes > bk::TEXTURE_BYTES_MAX) {
        return fail(b, BD_BUDGET, 2);
    }
    // version 2: the PS2 map's object table for the draw states. No .mpk, or one whose layout does not hold: every draw
    // takes the fallback state.
    ps2_object* objs = nullptr;
    uint32_t nobj = 0;
    bool have_objs = false;
    if (s.format == bk::VERSION_2) {
        if (stop(b)) {
            return fail(b, BD_CANCELLED);
        }
        const char* leaf = strrchr(s.folder, '/');
        path_buf mp;
        mp.reset();
        mp.add("ps2data/plan_master/map_ctrl/");
        mp.add(s.folder);
        mp.add("/bin/");
        mp.add(leaf != nullptr ? leaf + 1 : "");
        mp.add(".mpk");
        mp.lower();
        mr::entry me;
        res.ps2_refused = 1;
        if (leaf != nullptr && leaf[1] != '\0' && mp.ok && mr::has(b.ar, mp.p, mp.n, &me)) {
            if (me.size > MPK_FILE_MAX) {
                res.ps2_refused = 3;
            } else {
                const size_t mark = mr::arena_mark(b.mem);
                uint8_t* md = static_cast<uint8_t*>(mr::arena_alloc(b.mem, static_cast<size_t>(me.size) + 1));
                if (md == nullptr) {
                    return fail(b, BD_MEMORY);
                }
                ++res.files;
                const uint32_t r = mr::read(b.ar, me, 0, me.size, md);
                if (r == mr::RD_CANCELLED) {
                    return fail(b, BD_CANCELLED);
                }
                if (r == mr::RD_MEMORY) {
                    return fail(b, BD_MEMORY);
                }
                if (r != mr::RD_OK) {
                    res.ps2_refused = 4;   // a read refusal is a layout refusal: the fallback states
                    mr::arena_reset(b.mem, mark);
                } else {
                    have_objs = ps2_objects(b, md, me.size, &objs, &nobj);
                    res.ps2_refused = have_objs ? 0 : 2;
                }
            }
        }
        res.ps2_state = have_objs ? 1 : 0;
        res.ps2_objects = nobj;
    }
    const uint32_t dsize = s.format == bk::VERSION_2 ? bk::DRAW_SIZE_V2 : bk::DRAW_SIZE;
    // layout: header, vertices, indices, draws, materials, cameras, texture records, then per texture its mip table,
    // name and DDS, each section 16-aligned
    uint32_t ndraw_kept = 0;
    for (uint32_t k = 0; k < ndraw; ++k) {
        ndraw_kept += draws[k].index_count != 0 ? 1u : 0u;
    }
    if (ndraw_kept > bk::DRAW_MAX) {
        return fail(b, BD_LIMIT, 7);
    }
    uint64_t at = bk::HEADER_SIZE;
    const uint64_t vo = at;
    at = align16(static_cast<uint32_t>(at + static_cast<uint64_t>(vcount) * bk::VERTEX_STRIDE));
    const uint64_t io = at;
    at = align16(static_cast<uint32_t>(at + 4ull * icount));
    const uint64_t dof = at;
    at = align16(static_cast<uint32_t>(at + static_cast<uint64_t>(dsize) * ndraw_kept));
    const uint64_t mo = at;
    at = align16(static_cast<uint32_t>(at + static_cast<uint64_t>(bk::MATERIAL_SIZE) * nmat));
    const uint64_t co = at;
    at = align16(static_cast<uint32_t>(at + static_cast<uint64_t>(bk::CAMERA_SIZE) * ncam));
    const uint64_t to = at;
    at = align16(static_cast<uint32_t>(at + static_cast<uint64_t>(bk::TEXTURE_SIZE) * ntex));
    for (uint32_t k = 0; k < ntex; ++k) {
        tex& t = texs[k];
        t.mip_at = static_cast<uint32_t>(at);
        at = align16(static_cast<uint32_t>(at + static_cast<uint64_t>(bk::MIP_SIZE) * (t.levels - t.drop)));
        t.name_at = static_cast<uint32_t>(at);
        at = align16(static_cast<uint32_t>(at + t.import.n + 1));
        t.dds_at = static_cast<uint32_t>(at);
        if (at + DDS_HEADER + t.pixels > bk::FILE_MAX) {
            return fail(b, BD_BUDGET, 1);
        }
        at = align16(static_cast<uint32_t>(at + DDS_HEADER + t.pixels));
    }
    if (at > bk::FILE_MAX) {
        return fail(b, BD_BUDGET, 1);
    }
    const uint32_t size = static_cast<uint32_t>(at);
    res.region = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, static_cast<SIZE_T>(head_bytes) + size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (res.region == nullptr) {
        return fail(b, BD_MEMORY);
    }
    fault_here(2);
    uint8_t* out = res.region + head_bytes;
    // textures: the kept levels straight from the archive into their DDS, then the alpha classes
    for (uint32_t k = 0; k < ntex; ++k) {
        if (stop(b)) {
            return fail(b, BD_CANCELLED);
        }
        tex& t = texs[k];
        uint8_t* data = out + t.dds_at + DDS_HEADER;
        ++res.files;
        e = mr::read(b.ar, t.e, t.links_end + t.keep_off, t.pixels, data);
        if (e != mr::RD_OK) {
            return read_error(b, e, WF_TEXTURE);
        }
        if (t.fmt == FMT_DXT1 || t.fmt == FMT_DXT5 || t.fmt == FMT_ARGB8) {
            uint32_t lv = 0;
            while (((t.width >> lv) > (t.height >> lv) ? (t.width >> lv) : (t.height >> lv)) > 64 &&
                   lv + 1 < t.levels) {
                ++lv;
            }
            const level l = level_at(t, lv);
            const uint8_t* src = nullptr;
            const size_t mark = mr::arena_mark(b.mem);
            if (lv >= t.drop) {
                src = data + (l.offset - t.keep_off);
            } else {
                uint8_t* tmp = static_cast<uint8_t*>(mr::arena_alloc(b.mem, static_cast<size_t>(l.size) + 16));
                if (tmp == nullptr) {
                    return fail(b, BD_MEMORY);
                }
                e = mr::read(b.ar, t.e, t.links_end + l.offset, l.size, tmp);
                if (e != mr::RD_OK) {
                    return read_error(b, e, WF_TEXTURE);
                }
                src = tmp;
            }
            const uint32_t amin = alpha_min(t.fmt, src, l.w, l.h);
            mr::arena_reset(b.mem, mark);
            t.flags = (amin < 255 ? bk::TEX_HAS_ALPHA : 0u) | (amin < 128 ? bk::TEX_CUTOUT : 0u);
        }
        const level top = level_at(t, t.drop);
        const uint32_t levels = t.levels - t.drop;
        uint8_t* h = out + t.dds_at;
        memcpy(h, "DDS ", 4);
        put32(h + 4, 124);
        put32(h + 8, 0x1u | 0x2u | 0x4u | 0x1000u | 0x20000u);
        put32(h + 12, top.h);
        put32(h + 16, top.w);
        put32(h + 28, levels);
        put32(h + 76, 32);
        put32(h + 80, 0x4);
        memcpy(h + 84, "DX10", 4);
        put32(h + 108, 0x1000u | (levels > 1 ? 0x400008u : 0u));
        put32(h + 128, FORMATS[t.fmt].dxgi);
        put32(h + 132, 3);
        put32(h + 140, 1);
        for (uint32_t q = 0; q < levels; ++q) {
            const level l = level_at(t, t.drop + q);
            uint8_t* mrec = out + t.mip_at + bk::MIP_SIZE * q;
            put32(mrec, static_cast<uint32_t>(t.dds_at + DDS_HEADER + (l.offset - t.keep_off)));
            put32(mrec + 4, static_cast<uint32_t>(l.size));
            put32(mrec + 8, static_cast<uint32_t>(l.pitch));
            put16(mrec + 12, static_cast<uint16_t>(l.w));
            put16(mrec + 14, static_cast<uint16_t>(l.h));
        }
        memcpy(out + t.name_at, t.import.p, t.import.n);
        uint8_t* rec = out + to + bk::TEXTURE_SIZE * k;
        const uint32_t tr[16] = {FORMATS[t.fmt].dxgi, top.w, top.h, levels, t.flags, t.dds_at,
                                 static_cast<uint32_t>(DDS_HEADER + t.pixels), t.dds_at + DDS_HEADER,
                                 static_cast<uint32_t>(t.pixels), t.mip_at, t.name_at, t.width, t.height, t.drop,
                                 1, 0};
        memcpy(rec, tr, sizeof(tr));
    }
    // draws: CUTOUT from their texture, empty ones dropped, then sorted
    uint32_t nd = 0;
    bool any_npc = false;
    for (uint32_t k = 0; k < ndraw; ++k) {
        draw d = draws[k];
        const int32_t ti = mats[d.material].tex;
        if (ti >= 0 && (texs[ti].flags & bk::TEX_CUTOUT) != 0) {
            d.flags |= bk::DRAW_CUTOUT;
        }
        if (d.index_count == 0) {
            continue;
        }
        any_npc = any_npc || (d.flags & bk::DRAW_BGNPC) != 0;
        draws[nd++] = d;
    }
    if (s.format == bk::VERSION_2) {
        for (uint32_t k = 0; k < nd; ++k) {
            draw& d = draws[k];
            const used_mat& um = mats[d.material];
            const sc::material& m = scn.mats[um.src];
            const int64_t oi = have_objs ? object_index(scn.inst[d.instance].name, nobj) : -1;
            uint32_t st = 0;
            uint32_t grp = 0;
            double ref = 0.0;
            if (oi < 0) {
                fallback_state(d.flags, &st, &grp, &ref);
                d.object = bk::NO_OBJECT;
                d.ps2_flags = 0;
                d.ps2_bytes = 0;
            } else {
                const ps2_object& o = objs[oi];
                draw_state(o, m.flag, d.extra_flag, static_cast<double>(d.alpha), (um.sw & SW_DISABLE_ZWRITE) != 0, &st,
                           &grp, &ref);
                st |= bk::DRAW_PS2_STATE;
                const uint32_t mask = (o.f >> 24) & 7u;   // F bits 24-26: ordinary objects carry 0b111
                if (mask != 0 && (mask & 1u) == 0) {
                    st |= bk::DRAW_ALT_STATE;
                    ++res.ps2_alt;
                }
                d.object = static_cast<uint32_t>(oi);
                d.ps2_flags = o.f;
                d.ps2_bytes = static_cast<uint32_t>(o.b17) | static_cast<uint32_t>(o.b1c) << 8 |
                              static_cast<uint32_t>(o.b1e) << 16 | static_cast<uint32_t>(o.b1f) << 24;
                ++res.ps2_joined;
            }
            if ((um.flags & 2u) != 0) {
                st |= bk::DRAW_WATER;
            }
            d.flags |= st | grp << bk::GROUP_SHIFT;
            d.group = grp;
            d.ref = ref;
        }
        qsort(draws, nd, sizeof(draw), compare_draws_v2);
    } else {
        qsort(draws, nd, sizeof(draw), compare_draws);
    }
    memcpy(out + vo, vbuf, static_cast<size_t>(vcount) * bk::VERTEX_STRIDE);
    memcpy(out + io, ibuf, 4ull * icount);
    for (uint32_t k = 0; k < nd; ++k) {
        const draw& d = draws[k];
        uint8_t* p = out + dof + dsize * k;
        const uint32_t head[6] = {d.index_start, d.index_count, d.vertex_start, d.vertex_count, d.material, d.flags};
        memcpy(p, head, sizeof(head));
        put16(p + 24, static_cast<uint16_t>(d.instance));
        put16(p + 26, static_cast<uint16_t>(d.segment));
        put32(p + 28, d.extra_flag);
        for (uint32_t a = 0; a < 3; ++a) {
            float lo = 0;
            float hi = 0;
            if (!to_f32(d.lo[a], &lo) || !to_f32(d.hi[a], &hi)) {
                return fail(b, BD_GEOMETRY, GE_FLOAT, 2, k);
            }
            putf(p + 32 + 4 * a, lo);
            putf(p + 44 + 4 * a, hi);
        }
        memcpy(p + 56, &d.render_order, 4);
        if (s.format == bk::VERSION_2) {
            float ref = 0;
            if (!to_f32(d.ref, &ref)) {
                return fail(b, BD_GEOMETRY, GE_FLOAT, 4, k);
            }
            putf(p + 60, ref);
            put32(p + 64, d.object);
            put32(p + 68, d.ps2_flags);
            put32(p + 72, d.ps2_bytes);
            putf(p + 76, d.alpha);
        } else {
            putf(p + 60, d.alpha);
        }
    }
    for (uint32_t k = 0; k < nmat; ++k) {
        const sc::material& m = scn.mats[mats[k].src];
        uint8_t* p = out + mo + bk::MATERIAL_SIZE * k;
        memcpy(p, &mats[k].tex, 4);
        put32(p + 4, mats[k].flags);
        const double v[8] = {m.colour_n == 4 ? m.colour[0] : 1.0, m.colour_n == 4 ? m.colour[1] : 1.0,
                             m.colour_n == 4 ? m.colour[2] : 1.0, m.colour_n == 4 ? m.colour[3] : 1.0,
                             m.alpha_threshold, m.specular, m.cube_intensity, m.cube_factor};
        for (uint32_t q = 0; q < 8; ++q) {
            putf(p + 8 + 4 * q, static_cast<float>(v[q]));
        }
        put32(p + 40, name_crc(m.name));
        put32(p + 44, m.index);
    }
    for (uint32_t k = 0; k < ncam; ++k) {
        const cam& c = cams[k];
        uint8_t* p = out + co + bk::CAMERA_SIZE * k;
        memcpy(p, c.name, 15);
        double view_m[16];
        if (!look_at(c.eye, c.target, view_m)) {
            return fail(b, BD_GEOMETRY, GE_CAMERA, k);
        }
        const double tail[4] = {c.fov_deg * DEG_TO_RAD, c.aspect, c.near_z, c.far_z};
        for (uint32_t q = 0; q < 16; ++q) {
            float f = 0;
            if (!to_f32(view_m[q], &f)) {
                return fail(b, BD_GEOMETRY, GE_CAMERA, k);
            }
            putf(p + 16 + 4 * q, f);
        }
        for (uint32_t q = 0; q < 4; ++q) {
            float f = 0;
            if (!to_f32(tail[q], &f)) {
                return fail(b, BD_GEOMETRY, GE_CAMERA, k);
            }
            putf(p + 80 + 4 * q, f);
        }
    }
    memcpy(out, "BDPK", 4);
    const uint32_t hflags = (any_npc ? bk::HDR_BGNPC : 0u) | (have_objs ? bk::HDR_PS2_STATE : 0u);
    const uint32_t h1[3] = {s.format, bk::HEADER_SIZE, hflags};
    memcpy(out + 4, h1, sizeof(h1));
    put32(out + 16, size);
    const uint32_t h2[7] = {bk::VERTEX_STRIDE, vcount, icount, nd, nmat, ntex, ncam};
    memcpy(out + 24, h2, sizeof(h2));
    const uint32_t h3[6] = {static_cast<uint32_t>(vo), static_cast<uint32_t>(io), static_cast<uint32_t>(dof),
                            static_cast<uint32_t>(mo), static_cast<uint32_t>(to), static_cast<uint32_t>(co)};
    memcpy(out + 52, h3, sizeof(h3));
    for (uint32_t a = 0; a < 3; ++a) {
        float lo = 0;
        float hi = 0;
        if (!to_f32(blo[a], &lo) || !to_f32(bhi[a], &hi)) {
            return fail(b, BD_GEOMETRY, GE_FLOAT, 3);
        }
        putf(out + 76 + 4 * a, lo);
        putf(out + 88 + 4 * a, hi);
    }
    const uint32_t h4[4] = {dsize, bk::MATERIAL_SIZE, bk::TEXTURE_SIZE, bk::CAMERA_SIZE};
    memcpy(out + 100, h4, sizeof(h4));
    memcpy(out + 116, s.map, strlen(s.map));
    memcpy(out + 132, cluster_sha, 8);
    put32(out + 20, bk::crc32(out + bk::HEADER_SIZE, size - bk::HEADER_SIZE, 0));
    res.data = out;
    res.size = size;
    res.draws = nd;
    res.materials = nmat;
    res.textures = ntex;
    return BD_OK;
}

#include "overlay/backdrop_zones.inc"

}  // namespace

uint32_t build(const wchar_t* vbf_path, const spec& s, uint32_t head_bytes, bool (*cancel)(void*), void* ctx,
               result* out)
{
    *out = result{};
    uint32_t idle = 0;
    if (!__atomic_compare_exchange_n(&g_busy, &idle, 1u, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        out->code = BD_BUSY;
        return BD_BUSY;
    }
    const uint64_t t0 = qpc();
    build_ctx& b = g_ctx;
    b = build_ctx{};
    b.r = out;
    b.s = &s;
    b.cancel = cancel;
    b.cctx = ctx;
    b.ar.file = nullptr;
    const uint32_t e = run(b, vbf_path, head_bytes);
    out->bytes_read = b.ar.bytes_read;
    out->bytes_out = b.ar.bytes_out;
    out->peak = b.mem.peak;
    mr::close(b.ar);
    mr::arena_fini(b.mem);
    if (e != BD_OK) {
        if (out->region != nullptr) {
            VirtualFree(out->region, 0, MEM_RELEASE);
        }
        out->region = nullptr;
        out->data = nullptr;
        out->size = 0;
    }
    out->code = e;
    out->ms = ms_since(t0);
    b = build_ctx{};
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
    return e;
}

void recover()
{
    build_ctx& b = g_ctx;
    mr::close(b.ar);
    mr::arena_fini(b.mem);
    if (b.r != nullptr) {
        if (b.r->region != nullptr) {
            VirtualFree(b.r->region, 0, MEM_RELEASE);
        }
        b.r->region = nullptr;
        b.r->data = nullptr;
        b.r->size = 0;
        b.r->code = BD_FAULT;
    }
    if (g_index.valid == 0) {
        mr::index_free(g_index);
    }
    b = build_ctx{};
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
}

void forget_index() { mr::index_free(g_index); }

bool index_cached() { return g_index.valid != 0; }

void test_fault_stage(uint32_t stage) { g_fault_stage = stage; }

uint32_t test_ps2_objects(const uint8_t* d, uint64_t n, uint32_t* out, uint32_t cap)
{
    build_ctx b = {};
    if (!mr::arena_init(b.mem, 64u << 20)) {
        return 0xFFFFFFFFu;
    }
    ps2_object* objs = nullptr;
    uint32_t count = 0;
    const bool ok = ps2_objects(b, d, n, &objs, &count);
    for (uint32_t k = 0; ok && k < count && 2ull * k + 1 < cap; ++k) {
        out[2 * k] = objs[k].f;
        out[2 * k + 1] = static_cast<uint32_t>(objs[k].b17) | static_cast<uint32_t>(objs[k].b1c) << 8 |
                         static_cast<uint32_t>(objs[k].b1e) << 16 | static_cast<uint32_t>(objs[k].b1f) << 24;
    }
    mr::arena_fini(b.mem);
    return ok ? count : 0xFFFFFFFEu;
}

void release(result& r)
{
    if (r.region != nullptr) {
        VirtualFree(r.region, 0, MEM_RELEASE);
    }
    r.region = nullptr;
    r.data = nullptr;
    r.size = 0;
}

uint32_t zone_count() { return ZONE_COUNT; }

const spec* zone_at(uint32_t z) { return z < ZONE_COUNT ? &ZONES[z].row : nullptr; }

const char* zone_key(uint32_t z) { return z < ZONE_COUNT ? ZONES[z].key : "?"; }

uint32_t location_count() { return LOCATION_COUNT; }

int32_t zone_of_location(uint32_t location)
{
    uint32_t lo = 0;
    uint32_t hi = LOCATION_COUNT;
    while (lo < hi) {
        const uint32_t mid = lo + (hi - lo) / 2;
        if (LOCATIONS[mid].location < location) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < LOCATION_COUNT && LOCATIONS[lo].location == location && LOCATIONS[lo].zone < ZONE_COUNT) {
        return static_cast<int32_t>(LOCATIONS[lo].zone);
    }
    return -1;
}

const spec* zone(const char* map)
{
    if (map == nullptr) {
        return nullptr;
    }
    for (uint32_t z = 0; z < ZONE_COUNT; ++z) {
        if (strcmp(ZONES[z].row.map, map) == 0) {
            return &ZONES[z].row;
        }
    }
    return nullptr;
}

const char* code_text(uint32_t c)
{
    switch (c) {
    case BD_OK: return "ok";
    case BD_SPEC: return "bad zone row";
    case BD_ARCHIVE: return "archive not readable";
    case BD_FILE: return "map file missing";
    case BD_READ: return "archive read failed";
    case BD_FILE_SIZE: return "file above its cap";
    case BD_SCENE: return "map cluster refused";
    case BD_TEXTURE_PATH: return "texture not found";
    case BD_TEXTURE: return "texture refused";
    case BD_TABLE: return "pool table refused";
    case BD_SHADER: return "shader variant refused";
    case BD_GEOMETRY: return "geometry refused";
    case BD_LIMIT: return "above a pack limit";
    case BD_BUDGET: return "above the size budget";
    case BD_MEMORY: return "no memory";
    case BD_CANCELLED: return "cancelled";
    case BD_BUSY: return "another build runs";
    case BD_FAULT: return "faulted (recovered)";
    case BD_GUARD: return "fault guard unavailable";
    default: return "?";
    }
}

}  // namespace ilc::overlay::map_build
