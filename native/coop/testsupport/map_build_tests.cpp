// Host tests only: the menu backdrop's pack builder. Every decoder runs on a copy that ends at a PAGE_NOACCESS page.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <string.h>

#include "input/sha256.h"
#include "overlay/backdrop_pack.h"
#include "overlay/map_build.h"
#include "overlay/map_inflate.h"
#include "overlay/map_phyre.h"
#include "overlay/map_reader.h"
#include "overlay/map_scene.h"
#include "runtime/guard.h"

namespace mb = ilc::overlay::map_build;
namespace mr = ilc::overlay::map_reader;
namespace mp = ilc::overlay::map_phyre;
namespace ms = ilc::overlay::map_scene;
namespace mi = ilc::overlay::map_inflate;
namespace pk = ilc::overlay::backdrop::pack;

namespace {

constexpr SIZE_T PAGE = 4096;

struct guarded {
    uint8_t* region;
    uint8_t* data;
    SIZE_T total;
};

bool guard(guarded& g, const void* src, SIZE_T size)
{
    const SIZE_T body = (size + PAGE - 1) / PAGE * PAGE;
    g.total = body + PAGE;
    g.region = static_cast<uint8_t*>(VirtualAlloc(nullptr, g.total, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    DWORD old = 0;
    if (g.region == nullptr || !VirtualProtect(g.region + body, PAGE, PAGE_NOACCESS, &old)) {
        if (g.region != nullptr) {
            VirtualFree(g.region, 0, MEM_RELEASE);
        }
        g.region = nullptr;
        return false;
    }
    g.data = g.region + body - size;
    if (src != nullptr && size != 0) {
        memcpy(g.data, src, size);
    }
    return true;
}

void unguard(guarded& g)
{
    if (g.region != nullptr) {
        VirtualFree(g.region, 0, MEM_RELEASE);
    }
    g.region = nullptr;
}

struct cancel_ctx {
    uint32_t polls;
    uint32_t after;   // 0: never
};

bool cancel_after(void* p)
{
    cancel_ctx* c = static_cast<cancel_ctx*>(p);
    ++c->polls;
    return c->after != 0 && c->polls >= c->after;
}

}

extern "C" {

struct mb_view {
    char name[16];
    double eye[3];
    double target[3];
    double fov_deg, near_z, far_z;
};

struct mb_info {
    uint32_t code, detail, sub, index, ms, files, size, draws, materials, textures, culled, cut_triangles, polls,
        reserved;
    uint32_t ps2_state, ps2_objects, ps2_joined, ps2_alt, ps2_refused, pad;
    uint64_t bytes_read, bytes_out, peak;
};

void fill_info(const mb::result& r, mb_info* info)
{
    *info = mb_info{};
    info->code = r.code;
    info->detail = r.detail;
    info->sub = r.sub;
    info->index = r.index;
    info->ms = r.ms;
    info->files = r.files;
    info->size = r.size;
    info->draws = r.draws;
    info->materials = r.materials;
    info->textures = r.textures;
    info->culled = r.culled;
    info->cut_triangles = r.cut_triangles;
    info->ps2_state = r.ps2_state;
    info->ps2_objects = r.ps2_objects;
    info->ps2_joined = r.ps2_joined;
    info->ps2_alt = r.ps2_alt;
    info->ps2_refused = r.ps2_refused;
    info->bytes_read = r.bytes_read;
    info->bytes_out = r.bytes_out;
    info->peak = r.peak;
}

// At most 16 names of at most 31 characters.
uint32_t split_names(const char* list, char (*names)[32], const char** ptrs)
{
    uint32_t n = 0;
    if (list == nullptr || list[0] == '\0') {
        return 0;
    }
    uint32_t at = 0;
    for (const char* p = list;; ++p) {
        if (*p == ',' || *p == '\0') {
            names[n][at] = '\0';
            ptrs[n] = names[n];
            ++n;
            at = 0;
            if (*p == '\0' || n == 16) {
                break;
            }
        } else if (at < 31) {
            names[n][at++] = *p;
        }
    }
    return n;
}

uint32_t ILCT_MbInflate(const uint8_t* in, uint32_t n, uint8_t* out, uint32_t cap,
                                              uint32_t* produced)
{
    guarded gi = {};
    guarded go = {};
    if (!guard(gi, in, n) || !guard(go, nullptr, cap)) {
        unguard(gi);
        return 0xFFFFFFFFu;
    }
    static uint8_t work[mi::WORK_SIZE] alignas(16);
    size_t got = 0;
    const uint32_t e = mi::zlib_decode(gi.data, n, go.data, cap, &got, work);
    memcpy(out, go.data, got);
    *produced = static_cast<uint32_t>(got);
    unguard(gi);
    unguard(go);
    return e;
}

uint32_t ILCT_MbAdler(const uint8_t* p, uint32_t n) { return mi::adler32(p, n, 1); }

void ILCT_MbMd5(const uint8_t* p, uint32_t n, uint8_t* out) { mr::md5(p, n, out); }

// Returns the map_reader error; *size = the file's size.
uint32_t ILCT_MbVbfRead(const wchar_t* vbf, const char* name, uint64_t off, uint64_t n,
                                              uint8_t* out, uint64_t cap, uint64_t* size, uint32_t* has)
{
    mr::arena mem;
    if (!mr::arena_init(mem, 64u << 20)) {
        return mr::RD_MEMORY;
    }
    mr::archive a;
    mr::index x = {};
    uint32_t e = mr::open(a, mem, x, vbf, nullptr, nullptr);
    *size = 0;
    *has = 0;
    if (e == mr::RD_OK) {
        mr::entry en;
        if (!mr::find(a, name, strlen(name), &en)) {
            e = 0x100;
        } else {
            *size = en.size;
            *has = mr::has(a, name, strlen(name), &en) ? 1 : 0;
            if (n == UINT64_MAX) {
                n = en.size - (off < en.size ? off : en.size);
            }
            if (n <= cap) {
                e = mr::read(a, en, off, n, out);
            } else {
                e = 0x101;
            }
        }
    }
    mr::close(a);
    mr::index_free(x);
    mr::arena_fini(mem);
    return e;
}

uint32_t ILCT_MbClusterParse(const uint8_t* d, uint64_t n, uint64_t file_size, uint32_t buffers,
                                                   uint64_t* out4)
{
    guarded g = {};
    if (!guard(g, d, static_cast<SIZE_T>(n))) {
        return 0xFFFFFFFFu;
    }
    mr::arena mem;
    if (!mr::arena_init(mem, 128u << 20)) {
        unguard(g);
        return 0xFFFFFFFFu;
    }
    mp::cluster c;
    const uint32_t e = mp::parse(c, mem, g.data, n, file_size, buffers != 0);
    out4[0] = c.links_end;
    out4[1] = c.block_count;
    out4[2] = c.olink_total;
    out4[3] = c.alink_total;
    uint64_t need = 0;
    out4[4] = mp::prefix_size(g.data, n, file_size, &need) ? 1 : 0;
    out4[5] = need;
    mr::arena_fini(mem);
    unguard(g);
    return e;
}

uint32_t ILCT_MbSceneLoad(const uint8_t* d, uint64_t n, uint32_t* out8)
{
    guarded g = {};
    if (!guard(g, d, static_cast<SIZE_T>(n))) {
        return 0xFFFFFFFFu;
    }
    mr::arena mem;
    if (!mr::arena_init(mem, 160u << 20)) {
        unguard(g);
        return 0xFFFFFFFFu;
    }
    ms::scene s;
    ms::fault f;
    const uint32_t e = ms::load(s, mem, g.data, n, &f, nullptr, nullptr);
    out8[0] = f.code;
    out8[1] = f.detail;
    out8[2] = f.index;
    out8[3] = s.inst_count;
    out8[4] = s.seg_count;
    out8[5] = s.stream_count;
    out8[6] = s.mat_count;
    out8[7] = s.cam.present ? 1 : 0;
    mr::arena_fini(mem);
    unguard(g);
    return e;
}

// cull and drop: comma-separated names. format: the pack version. Copied to out when it fits.
uint32_t ILCT_MbBuildEx(const wchar_t* vbf, const char* map, const char* folder, uint32_t max_tex,
                                              uint32_t keep_bgnpc, const double* cuts, uint32_t ncut,
                                              const mb_view* views, uint32_t nview, const char* cull,
                                              uint32_t format, const char* drop, uint32_t cancel_at, uint8_t* out,
                                              uint32_t cap, mb_info* info)
{
    mb::box boxes[16];
    mb::view vs[16];
    char cull_names[16][32] = {};
    const char* cull_ptrs[16];
    char drop_names[16][32] = {};
    const char* drop_ptrs[16];
    for (uint32_t k = 0; k < ncut && k < 16; ++k) {
        boxes[k] = {cuts[6 * k], cuts[6 * k + 1], cuts[6 * k + 2], cuts[6 * k + 3], cuts[6 * k + 4], cuts[6 * k + 5]};
    }
    for (uint32_t k = 0; k < nview && k < 16; ++k) {
        vs[k].name = views[k].name;
        memcpy(vs[k].eye, views[k].eye, sizeof(vs[k].eye));
        memcpy(vs[k].target, views[k].target, sizeof(vs[k].target));
        vs[k].fov_deg = views[k].fov_deg;
        vs[k].near_z = views[k].near_z;
        vs[k].far_z = views[k].far_z;
    }
    const uint32_t ncull = split_names(cull, cull_names, cull_ptrs);
    const uint32_t ndrop = split_names(drop, drop_names, drop_ptrs);
    mb::spec s = {map, folder, max_tex, keep_bgnpc, boxes, ncut < 16 ? ncut : 16, vs, nview < 16 ? nview : 16,
                  cull_ptrs, ncull, format, drop_ptrs, ndrop, 0.0};
    cancel_ctx cc = {0, cancel_at};
    mb::result r;
    const uint32_t e = mb::build(vbf, s, 256, cancel_after, &cc, &r);
    fill_info(r, info);
    info->polls = cc.polls;
    if (e == mb::BD_OK && out != nullptr && r.size <= cap) {
        memcpy(out, r.data, r.size);
    }
    mb::release(r);
    return e;
}

// Version 1, no drops.
uint32_t ILCT_MbBuild(const wchar_t* vbf, const char* map, const char* folder, uint32_t max_tex,
                                            uint32_t keep_bgnpc, const double* cuts, uint32_t ncut,
                                            const mb_view* views, uint32_t nview, const char* cull,
                                            uint32_t cancel_at, uint8_t* out, uint32_t cap, mb_info* info)
{
    return ILCT_MbBuildEx(vbf, map, folder, max_tex, keep_bgnpc, cuts, ncut, views, nview, cull, 1, "", cancel_at, out,
                          cap, info);
}

void copy_text(char* out, const char* in, uint32_t cap)
{
    uint32_t k = 0;
    for (; k + 1 < cap && in[k] != '\0'; ++k) {
        out[k] = in[k];
    }
    out[k] = '\0';
}

uint32_t build_row(const wchar_t* vbf, const mb::spec* s, uint8_t* out, uint32_t cap, mb_info* info)
{
    *info = mb_info{};
    if (s == nullptr) {
        return 0xFFFFFFFFu;
    }
    mb::result r;
    const uint32_t e = mb::build(vbf, *s, 256, nullptr, nullptr, &r);
    fill_info(r, info);
    if (e == mb::BD_OK && out != nullptr && r.size <= cap) {
        memcpy(out, r.data, r.size);
    }
    mb::release(r);
    return e;
}

uint32_t ILCT_MbBuildZone(const wchar_t* vbf, const char* map, uint8_t* out, uint32_t cap,
                                                mb_info* info)
{
    return build_row(vbf, mb::zone(map), out, cap, info);
}

uint32_t ILCT_MbBuildZoneAt(const wchar_t* vbf, uint32_t z, uint8_t* out, uint32_t cap, mb_info* info)
{
    return build_row(vbf, mb::zone_at(z), out, cap, info);
}

uint32_t ILCT_MbZoneCount(void) { return mb::zone_count() | (mb::location_count() << 16); }
uint32_t ILCT_MbZoneRow(uint32_t z, char* key, char* map, char* folder, uint32_t* opts)
{
    const mb::spec* s = mb::zone_at(z);
    if (s == nullptr) {
        return 0;
    }
    copy_text(key, mb::zone_key(z), 32);
    copy_text(map, s->map, 16);
    copy_text(folder, s->folder, 64);
    opts[0] = s->max_tex;
    opts[1] = s->keep_bgnpc;
    opts[2] = s->format;
    opts[3] = s->cut_count;
    opts[4] = s->view_count;
    opts[5] = s->cull_count;
    opts[6] = s->drop_count;
    return 1;
}
int32_t ILCT_MbZoneOfLocation(uint32_t location) { return mb::zone_of_location(location); }

uint32_t ILCT_MbPs2Objects(const uint8_t* d, uint64_t n, uint32_t* out, uint32_t cap)
{
    guarded g = {};
    if (!guard(g, d, static_cast<SIZE_T>(n))) {
        return 0xFFFFFFFFu;
    }
    const uint32_t r = mb::test_ps2_objects(g.data, n, out, cap);
    unguard(g);
    return r;
}

void ILCT_MbFault(uint64_t corrupt_at, uint8_t mask, uint32_t fail_call)
{
    mr::test_fault(corrupt_at, mask, fail_call);
}

void ILCT_MbPackReset(void) { pk::test_reset(); }
void ILCT_MbPackWant(uint32_t location) { pk::want(location); }
void ILCT_MbPackDrop(void) { pk::drop(); }
uint32_t ILCT_MbPackTake(uint32_t gen, uint8_t* digest)
{
    pk::loaded* p = pk::take(gen);
    if (p == nullptr) {
        return 0;
    }
    ilc::sha256(p->data, p->size, digest);
    const uint32_t n = p->size;
    pk::retire(p);
    return n;
}
void ILCT_MbPackBuildStatus(pk::build_view* out) { *out = pk::build_status(); }

// Fault at `stage` (0 none) inside guard::call_filtered; recover() after a fault. *code = the build's code.
struct guarded_job {
    const wchar_t* vbf;
    const mb::spec* spec;
    mb::result r;
};
void guarded_zone(void* p)
{
    guarded_job& j = *static_cast<guarded_job*>(p);
    mb::build(j.vbf, *j.spec, 256, nullptr, nullptr, &j.r);
}
int32_t ILCT_MbGuardedBuild(const wchar_t* vbf, const char* map, uint32_t stage, uint32_t* code)
{
    guarded_job j = {vbf, mb::zone(map), {}};
    if (j.spec == nullptr || !ilc::guard::attach()) {
        return -1;
    }
    mb::test_fault_stage(stage);
    const int32_t g = ilc::guard::call_filtered(guarded_zone, &j);
    mb::test_fault_stage(0);
    if (g == ilc::guard::FAULTED) {
        mb::recover();
    }
    *code = j.r.code;
    mb::release(j.r);
    return g;
}
void ILCT_MbFaultStage(uint32_t stage) { mb::test_fault_stage(stage); }
uint32_t ILCT_MbGuardFilter(uint64_t rip) { return ilc::guard::test_filter_takes(rip) ? 1 : 0; }
void ILCT_MbForgetIndex(void) { mb::forget_index(); }
uint32_t ILCT_MbIndexCached(void) { return mb::index_cached() ? 1 : 0; }

// Both guard slots at once: a worker faults in call_filtered while this thread faults in call().
// Returns (worker result << 8) | this thread's result.
volatile uintptr_t g_null = 0;
void fault_now(void*) { *reinterpret_cast<volatile uint32_t*>(g_null) = 1; }
void slow_fault(void*)
{
    Sleep(150);
    fault_now(nullptr);
}
DWORD WINAPI slot1_thread(void* out)
{
    *static_cast<int32_t*>(out) = ilc::guard::call_filtered(slow_fault, nullptr);
    return 0;
}
uint32_t ILCT_MbGuardBoth(void)
{
    if (!ilc::guard::attach()) {
        return 0xFFFFFFFFu;
    }
    int32_t worker = -1;
    HANDLE t = CreateThread(nullptr, 0, slot1_thread, &worker, 0, nullptr);
    if (t == nullptr) {
        return 0xFFFFFFFEu;
    }
    Sleep(20);
    const int32_t mine = ilc::guard::call(fault_now, nullptr);
    WaitForSingleObject(t, 5000);
    CloseHandle(t);
    return (static_cast<uint32_t>(worker) << 8) | static_cast<uint32_t>(mine);
}
uint64_t ILCT_MbOwnCode(void) { return reinterpret_cast<uint64_t>(&fault_now); }

// '\n'-separated paths.
void ILCT_MbTrace(uint32_t on) { mr::test_trace(on); }
uint32_t ILCT_MbTracedNames(const wchar_t* vbf, char* out, uint32_t cap)
{
    mr::arena mem;
    if (!mr::arena_init(mem, 8u << 20)) {
        return 0;
    }
    mr::archive a;
    mr::index x = {};
    uint32_t n = 0;
    if (mr::open(a, mem, x, vbf, nullptr, nullptr) == mr::RD_OK) {
        uint32_t ids[1024];
        const uint32_t k = mr::test_traced(ids, 1024);
        for (uint32_t q = 0; q < k && q < 1024; ++q) {
            const char* name = nullptr;
            size_t len = 0;
            if (mr::name_of(a, ids[q], &name, &len) && n + len + 1 < cap) {
                memcpy(out + n, name, len);
                n += static_cast<uint32_t>(len);
                out[n++] = '\n';
            }
        }
    }
    mr::close(a);
    mr::index_free(x);
    mr::arena_fini(mem);
    return n;
}

uint32_t ILCT_MbInfoSize(void) { return sizeof(mb_info) | (sizeof(mb_view) << 12) | (sizeof(pk::build_view) << 24); }

}  // extern "C"
