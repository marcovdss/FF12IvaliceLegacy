// Menu backdrop scene pack loader (see backdrop_pack.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/backdrop_pack.h"

#include <string.h>

#include "overlay/map_build.h"
#include "runtime/guard.h"
#include "runtime/log.h"

namespace ilc::overlay::backdrop::pack {
namespace {

constexpr uint32_t PATH_MAX_CHARS = 640;
constexpr uint32_t HEAD_BYTES = 256;         // the record before the file bytes, keeps them 16-aligned
constexpr uint32_t WORKER_STACK = 64 * 1024;
constexpr wchar_t PACK_DIR[] = L"\\scripts\\config\\IvaliceLegacy\\backdrops\\";
static_assert(sizeof(loaded) <= HEAD_BYTES, "the pack record fits before its bytes");

constexpr uint32_t NO_ZONE = 0xFFFFFFFFu;

// The zone row's "menu" view as the pose a pack file without its own "menu" record is drawn from.
bool zone_pose(const map_build::spec& z, bdpk::pose* out)
{
    for (uint32_t k = 0; k < z.view_count; ++k) {
        const map_build::view& v = z.views[k];
        if (strcmp(v.name, "menu") == 0) {
            for (uint32_t a = 0; a < 3; ++a) {
                out->eye[a] = static_cast<float>(v.eye[a]);
                out->target[a] = static_cast<float>(v.target[a]);
            }
            out->fov_deg = static_cast<float>(v.fov_deg);
            return true;
        }
    }
    return false;
}

counters g_counters = {};
volatile uint32_t g_want = 0;          // (gen << 1) | on
volatile uint32_t g_want_location = 0;
volatile uint32_t g_want_zone = NO_ZONE;   // map_build's zone index
volatile uint32_t g_failed_gen = 0;
loaded* volatile g_ready = nullptr;    // the checked pack for the render thread
loaded* volatile g_retired = nullptr;  // the render thread's finished packs
volatile uint32_t g_resident = 0;
volatile uint32_t g_forget_zone = 0;   // zone + 1: the kept pack to free (0 none)

wchar_t g_root[PATH_MAX_CHARS] = {};   // ...\x64\scripts\config\IvaliceLegacy\backdrops\ (empty: unknown)
wchar_t g_vbf[PATH_MAX_CHARS] = {};    // ...\x64\..\FFXII_TZA.vbf (empty: unknown)
constexpr wchar_t VBF_NAME[] = L"\\..\\FFXII_TZA.vbf";
volatile int32_t g_inline = 0;

struct job {
    uint32_t gen;
    wchar_t path[PATH_MAX_CHARS];
    char map[bdpk::NAME_MAX + 1];
    uint32_t zone;
    bdpk::pose pose;
    bool has_pose;
    loaded* result;
    uint32_t why;
    uint32_t detail;
    uint32_t ms;
    uint32_t size;
    map_build::result built;   // the build's outcome; its region, when kept, becomes `result`
    uint32_t source;
    uint32_t location;
    volatile uint32_t done;
};
job g_job = {};
HANDLE g_thread = nullptr;
volatile uint32_t g_busy = 0;          // a worker owns g_job
uint32_t g_started_gen = 0;            // the generation a read was started for

// Co-op thread: the last load as status() reports it.
volatile uint32_t g_state = PS_IDLE;
status_view g_status = {};
build_view g_build = {};
SRWLOCK g_status_lock = SRWLOCK_INIT;

// Co-op thread only: the built pack kept after its upload, and when it was kept.
loaded* g_kept = nullptr;
uint64_t g_kept_ms = 0;
uint64_t g_now_ms = 0;
uint32_t g_reused = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

void free_pack(loaded* p)
{
    if (p != nullptr) {
        VirtualFree(p, 0, MEM_RELEASE);
        __atomic_sub_fetch(&g_resident, 1u, __ATOMIC_ACQ_REL);
        bump(g_counters.freed);
    }
}

// A pack the co-op thread got back: a built one is kept for the next open, any other is freed.
void keep_or_free(loaded* p)
{
    if (p == nullptr) {
        return;
    }
    if (p->source != 1) {
        free_pack(p);
        return;
    }
    if (g_kept != nullptr && g_kept != p) {
        free_pack(g_kept);
    }
    g_kept = p;
    g_kept_ms = g_now_ms;
}

uint64_t qpc_now()
{
    LARGE_INTEGER v;
    return QueryPerformanceCounter(&v) ? static_cast<uint64_t>(v.QuadPart) : 0;
}

uint32_t elapsed_ms(uint64_t from)
{
    LARGE_INTEGER hz;
    if (!QueryPerformanceFrequency(&hz) || hz.QuadPart <= 0) {
        return 0;
    }
    const uint64_t d = (qpc_now() - from) * 1000ull / static_cast<uint64_t>(hz.QuadPart);
    return d > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(d);
}

bool unwanted(void* p)
{
    const uint32_t w = wanted();
    return !on(w) || gen_of(w) != static_cast<const job*>(p)->gen;
}

struct build_call {
    job* j;
    const map_build::spec* z;
};

void guarded_build(void* p)
{
    build_call& c = *static_cast<build_call*>(p);
    map_build::build(g_vbf, *c.z, HEAD_BYTES, unwanted, c.j, &c.j->built);
}

// The pack built in memory from the game's archive inside the fault guard, checked like a file. False: try the
// developer pack file (a fault counts as a refusal).
bool run_build(job& j, uint64_t t0)
{
    const map_build::spec* z = map_build::zone_at(j.zone);
    if (z == nullptr || g_vbf[0] == L'\0') {
        return false;
    }
    map_build::result& r = j.built;
    build_call call = {&j, z};
    const int32_t g = guard::attach() ? guard::call_filtered(guarded_build, &call) : guard::NOT_READY;
    if (g == guard::FAULTED) {
        map_build::recover();
        return false;
    }
    if (g != guard::RETURNED) {
        r = map_build::result{};
        r.code = map_build::BD_GUARD;
        return false;
    }
    const uint32_t e = r.code;
    if (e == map_build::BD_CANCELLED) {
        j.why = PW_CANCELLED;
        j.ms = elapsed_ms(t0);
        return true;
    }
    if (e != map_build::BD_OK) {
        return false;
    }
    __atomic_add_fetch(&g_resident, 1u, __ATOMIC_ACQ_REL);
    loaded* p = reinterpret_cast<loaded*>(r.region);
    p->data = r.data;
    p->size = r.size;
    p->gen = j.gen;
    p->next = nullptr;
    p->location = j.location;
    p->zone = j.zone;
    p->source = 1;
    p->ms = 0;
    p->reused = 0;
    r.region = nullptr;
    r.data = nullptr;
    j.size = p->size;
    j.source = 1;
    const uint32_t pe = bdpk::parse(p->data, p->size, j.map, j.has_pose ? &j.pose : nullptr, &p->info);
    j.ms = elapsed_ms(t0);
    if (pe != bdpk::PK_OK) {
        free_pack(p);
        j.why = PW_BAD;
        j.detail = pe;
        return true;
    }
    j.result = p;
    return true;
}

// The worker's whole job: build from the archive (else read the developer pack file), check, keep or free.
void run(job& j)
{
    const uint64_t t0 = qpc_now();
    j.result = nullptr;
    j.why = PW_NONE;
    j.detail = 0;
    j.size = 0;
    j.source = 0;
    if (run_build(j, t0)) {
        return;
    }
    const bool archive_missing = j.built.code == map_build::BD_ARCHIVE && j.built.detail == 1;
    const bool build_refused = j.built.code != map_build::BD_OK && !archive_missing;
    HANDLE f = CreateFileW(j.path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        j.why = e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? PW_NO_FILE : PW_READ;
        if (j.why == PW_NO_FILE && build_refused) {
            j.why = PW_BUILD;
            j.detail = j.built.code;
        }
        j.ms = elapsed_ms(t0);
        return;
    }
    j.source = 2;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 0) {
        CloseHandle(f);
        j.why = PW_READ;
        j.ms = elapsed_ms(t0);
        return;
    }
    if (size.QuadPart > bdpk::FILE_MAX) {
        CloseHandle(f);
        j.why = PW_TOO_LARGE;
        j.size = size.QuadPart > 0xFFFFFFFFll ? 0xFFFFFFFFu : static_cast<uint32_t>(size.QuadPart);
        j.ms = elapsed_ms(t0);
        return;
    }
    const uint32_t n = static_cast<uint32_t>(size.QuadPart);
    j.size = n;
    void* region = VirtualAlloc(nullptr, static_cast<SIZE_T>(HEAD_BYTES) + n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (region == nullptr) {
        CloseHandle(f);
        j.why = PW_NO_MEMORY;
        j.ms = elapsed_ms(t0);
        return;
    }
    __atomic_add_fetch(&g_resident, 1u, __ATOMIC_ACQ_REL);
    loaded* p = static_cast<loaded*>(region);
    p->data = static_cast<uint8_t*>(region) + HEAD_BYTES;
    p->size = n;
    p->gen = j.gen;
    p->next = nullptr;
    p->location = j.location;
    p->zone = j.zone;
    p->source = 2;
    p->ms = 0;
    p->reused = 0;
    uint32_t total = 0;
    bool ok = true;
    while (ok && total < n) {
        DWORD got = 0;
        const DWORD want = n - total > (8u << 20) ? (8u << 20) : n - total;
        ok = ReadFile(f, p->data + total, want, &got, nullptr) != 0 && got != 0;
        total += got;
    }
    CloseHandle(f);
    if (!ok || total != n) {
        free_pack(p);
        j.why = PW_READ;
        j.ms = elapsed_ms(t0);
        return;
    }
    const uint32_t e = bdpk::parse(p->data, n, j.map, j.has_pose ? &j.pose : nullptr, &p->info);
    j.ms = elapsed_ms(t0);
    if (e != bdpk::PK_OK) {
        free_pack(p);
        j.why = PW_BAD;
        j.detail = e;
        return;
    }
    j.result = p;
}

DWORD WINAPI worker(void*)
{
    run(g_job);
    __atomic_store_n(&g_job.done, 1u, __ATOMIC_RELEASE);
    return 0;
}

bool set_want(uint32_t on_bit)
{
    uint32_t w = __atomic_load_n(&g_want, __ATOMIC_ACQUIRE);
    for (;;) {
        if ((w & 1u) == on_bit) {
            return false;
        }
        const uint32_t next = (((w >> 1) + 1) << 1) | on_bit;
        if (__atomic_compare_exchange_n(&g_want, &w, next, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            return true;
        }
    }
}

void publish_status(const job& j, uint32_t st)
{
    AcquireSRWLockExclusive(&g_status_lock);
    g_status.state = st;
    g_status.gen = j.gen;
    g_status.why = j.why;
    g_status.detail = j.detail;
    g_status.ms = j.ms;
    g_status.size = j.size;
    memcpy(g_status.map, j.map, sizeof(g_status.map));
    const bdpk::info none = {};
    const bdpk::info& i = j.result != nullptr ? j.result->info : none;
    g_status.draws = i.draw_count;
    g_status.textures = i.texture_count;
    g_status.texture_bytes = i.texture_bytes;
    g_status.camera_source = i.cam.source;
    g_build.source = j.result != nullptr ? j.source : 0;
    g_build.code = j.built.code;
    g_build.detail = j.built.detail;
    g_build.sub = j.built.sub;
    g_build.index = j.built.index;
    g_build.ms = j.built.ms;
    g_build.files = j.built.files;
    g_build.bytes_read = j.built.bytes_read;
    g_build.reused = g_reused;
    g_build.kept = g_kept != nullptr ? 1u : 0u;
    ReleaseSRWLockExclusive(&g_status_lock);
    __atomic_store_n(&g_state, st, __ATOMIC_RELEASE);
}

void log_result(const job& j)
{
    log::line l;
    l.s("menu backdrop: scene pack ").s(j.map).s(" (zone ").s(map_build::zone_key(j.zone)).s(", location ")
        .u(j.location).s(")");
    if (j.result != nullptr) {
        const bdpk::info& i = j.result->info;
        l.s(j.source == 1 ? " built from the game files (" : " loaded from its file (");
        l.u(j.size).s(" bytes, ").u(i.draw_count).s(" draws, ").u(i.texture_count).s(" textures, ")
            .u(i.texture_bytes).s(" texture bytes, camera ").s(i.cam.source == 1 ? "from the pack" : "built in")
            .s(") in ").u(j.ms).s(" ms");
        if (j.source == 2 && j.built.code != map_build::BD_OK) {
            l.s("; build ").u(j.built.code).s(" ").s(map_build::code_text(j.built.code));
        }
        if (j.source == 1 && j.built.ps2_refused >= 2) {
            l.s("; PS2 map table ").s(j.built.ps2_refused == 2   ? "layout refused"
                                      : j.built.ps2_refused == 3 ? "too large"
                                                                 : "read failed")
                .s(", draws in the fallback state");
        }
        log::post(log::INFO, l);
        return;
    }
    l.s(" refused (why ").u(j.why).s(" ").s(why_text(j.why));
    if (j.why == PW_BAD) {
        l.s(": ").s(bdpk::error_text(j.detail));
    }
    if (j.why == PW_TOO_LARGE) {
        l.s(": ").u(j.size).s(" bytes");
    }
    if (j.built.code != map_build::BD_OK) {
        l.s("; build ").u(j.built.code).s(" ").s(map_build::code_text(j.built.code)).s(" ").u(j.built.detail).s("/")
            .u(j.built.sub).s("/").u(j.built.index);
    }
    if (j.why == PW_NO_ZONE) {
        l.s("), black for this open");
    } else {
        l.s("), black for this open: scripts/config/IvaliceLegacy/backdrops/").s(j.map).s(".bdpk");
    }
    log::post(log::WARNING, l);
}

void collect()
{
    if (g_thread != nullptr) {
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    const uint32_t w = wanted();
    if (g_job.result != nullptr) {
        g_job.result->ms = g_job.ms;
        if (on(w) && gen_of(w) == g_job.gen) {
            bump(g_counters.loaded);
            log_result(g_job);
            publish_status(g_job, PS_READY);
            __atomic_store_n(&g_ready, g_job.result, __ATOMIC_RELEASE);
        } else {
            bump(g_counters.discarded);
            publish_status(g_job, PS_IDLE);
            keep_or_free(g_job.result);
        }
        g_job.result = nullptr;
    } else if (g_job.why == PW_CANCELLED) {
        bump(g_counters.discarded);
        publish_status(g_job, PS_IDLE);
    } else {
        bump(g_counters.refused);
        __atomic_store_n(&g_failed_gen, g_job.gen, __ATOMIC_RELEASE);
        log_result(g_job);
        publish_status(g_job, PS_FAILED);
    }
    __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
}

void refuse_now(uint32_t gen, uint32_t why, const char* map, uint32_t zone)
{
    char name[bdpk::NAME_MAX + 1] = {};
    for (uint32_t k = 0; k < bdpk::NAME_MAX && map[k] != '\0'; ++k) {
        name[k] = map[k];
    }
    g_job.gen = gen;
    g_job.why = why;
    g_job.detail = 0;
    g_job.ms = 0;
    g_job.size = 0;
    g_job.result = nullptr;
    g_job.built = map_build::result{};
    g_job.zone = zone;
    g_job.location = __atomic_load_n(&g_want_location, __ATOMIC_ACQUIRE);
    memcpy(g_job.map, name, sizeof(g_job.map));
    bump(g_counters.refused);
    __atomic_store_n(&g_failed_gen, gen, __ATOMIC_RELEASE);
    log_result(g_job);
    publish_status(g_job, PS_FAILED);
}

// The kept pack serves this open: published as if the worker had just built it.
void reuse(uint32_t gen, loaded* p)
{
    job& j = g_job;
    j = job{};
    j.gen = gen;
    memcpy(j.map, p->info.map, sizeof(j.map));
    j.location = p->location;
    j.zone = p->zone;
    j.size = p->size;
    j.source = 1;
    j.result = p;
    p->gen = gen;
    p->next = nullptr;
    p->ms = 0;
    p->reused = 1;
    ++g_reused;
    bump(g_counters.loaded);
    log::line l;
    l.s("menu backdrop: scene pack ").s(j.map).s(" (zone ").s(map_build::zone_key(j.zone)).s(", location ")
        .u(__atomic_load_n(&g_want_location, __ATOMIC_ACQUIRE)).s(") kept from the last open (").u(p->size)
        .s(" bytes)");
    log::post(log::INFO, l);
    publish_status(j, PS_READY);
    __atomic_store_n(&g_ready, p, __ATOMIC_RELEASE);
    j.result = nullptr;
}

void start(uint32_t gen)
{
    g_started_gen = gen;
    const uint32_t z = __atomic_load_n(&g_want_zone, __ATOMIC_ACQUIRE);
    const map_build::spec* zn = map_build::zone_at(z);
    if (zn == nullptr) {
        refuse_now(gen, PW_NO_ZONE, "?", z);
        return;
    }
    if (g_root[0] == L'\0') {
        refuse_now(gen, PW_NO_FOLDER, zn->map, z);
        return;
    }
    const uint32_t location = __atomic_load_n(&g_want_location, __ATOMIC_ACQUIRE);
    if (g_kept != nullptr) {
        loaded* k = g_kept;
        g_kept = nullptr;
        if (k->zone == z && strncmp(k->info.map, zn->map, bdpk::NAME_MAX) == 0) {
            k->location = location;
            reuse(gen, k);
            return;
        }
        free_pack(k);
    }
    job& j = g_job;
    j = job{};
    j.gen = gen;
    j.location = location;
    j.zone = z;
    for (uint32_t k = 0; k < bdpk::NAME_MAX && zn->map[k] != '\0'; ++k) {
        j.map[k] = zn->map[k];
    }
    j.has_pose = zone_pose(*zn, &j.pose);
    uint32_t n = 0;
    while (g_root[n] != L'\0' && n < PATH_MAX_CHARS - 32) {
        j.path[n] = g_root[n];
        ++n;
    }
    for (uint32_t k = 0; j.map[k] != '\0'; ++k) {
        j.path[n++] = static_cast<wchar_t>(j.map[k]);
    }
    static const wchar_t EXT[] = L".bdpk";
    for (uint32_t k = 0; EXT[k] != L'\0'; ++k) {
        j.path[n++] = EXT[k];
    }
    j.path[n] = L'\0';
    bump(g_counters.started);
    __atomic_store_n(&g_state, PS_READING, __ATOMIC_RELEASE);
    __atomic_store_n(&g_busy, 1u, __ATOMIC_RELEASE);
    if (__atomic_load_n(&g_inline, __ATOMIC_ACQUIRE) != 0) {
        run(j);
        __atomic_store_n(&j.done, 1u, __ATOMIC_RELEASE);
        collect();
        return;
    }
    g_thread = CreateThread(nullptr, WORKER_STACK, worker, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (g_thread == nullptr) {
        __atomic_store_n(&g_busy, 0u, __ATOMIC_RELEASE);
        refuse_now(gen, PW_THREAD, j.map, j.zone);
        return;
    }
    SetThreadPriority(g_thread, THREAD_PRIORITY_BELOW_NORMAL);
}

}  // namespace

void attach(const wchar_t* x64_dir)
{
    g_root[0] = L'\0';
    g_vbf[0] = L'\0';
    if (x64_dir == nullptr || x64_dir[0] == L'\0') {
        return;
    }
    uint32_t n = 0;
    while (x64_dir[n] != L'\0' && n < PATH_MAX_CHARS - 96) {
        g_root[n] = x64_dir[n];
        g_vbf[n] = x64_dir[n];
        ++n;
    }
    if (x64_dir[n] != L'\0') {
        g_root[0] = L'\0';   // too long: no folder
        g_vbf[0] = L'\0';
        return;
    }
    for (uint32_t k = 0; k < sizeof(PACK_DIR) / sizeof(wchar_t); ++k) {
        g_root[n + k] = PACK_DIR[k];
    }
    for (uint32_t k = 0; k < sizeof(VBF_NAME) / sizeof(wchar_t); ++k) {
        g_vbf[n + k] = VBF_NAME[k];
    }
}

void want(uint32_t location)
{
    if (on(wanted())) {
        return;
    }
    const int32_t z = map_build::zone_of_location(location);
    __atomic_store_n(&g_want_zone, z >= 0 ? static_cast<uint32_t>(z) : NO_ZONE, __ATOMIC_RELEASE);
    __atomic_store_n(&g_want_location, location, __ATOMIC_RELEASE);
    if (set_want(1u)) {
        bump(g_counters.wanted);
    }
}

void drop()
{
    if (set_want(0u)) {
        bump(g_counters.dropped);
    }
}

void drop_gen(uint32_t gen)
{
    uint32_t w = (gen << 1) | 1u;
    if (__atomic_compare_exchange_n(&g_want, &w, (gen + 1) << 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        bump(g_counters.dropped);
    }
}

void forget_kept(uint32_t zone)
{
    __atomic_store_n(&g_forget_zone, zone + 1, __ATOMIC_RELEASE);
}

uint32_t wanted() { return __atomic_load_n(&g_want, __ATOMIC_ACQUIRE); }
uint32_t wanted_location() { return __atomic_load_n(&g_want_location, __ATOMIC_ACQUIRE); }
uint32_t failed_gen() { return __atomic_load_n(&g_failed_gen, __ATOMIC_ACQUIRE); }

void step(uint64_t now_ms)
{
    g_now_ms = now_ms;
    if (__atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) != 0 && __atomic_load_n(&g_job.done, __ATOMIC_ACQUIRE) != 0) {
        collect();
    }
    const uint32_t w = wanted();
    loaded* ready = __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE);
    if (ready != nullptr && (!on(w) || gen_of(w) != ready->gen) &&
        __atomic_compare_exchange_n(&g_ready, &ready, static_cast<loaded*>(nullptr), false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
        keep_or_free(ready);
        if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == PS_READY) {
            __atomic_store_n(&g_state, PS_IDLE, __ATOMIC_RELEASE);
        }
    }
    loaded* done = __atomic_exchange_n(&g_retired, static_cast<loaded*>(nullptr), __ATOMIC_ACQ_REL);
    while (done != nullptr) {
        loaded* next = done->next;
        keep_or_free(done);
        done = next;
    }
    const uint32_t forget = __atomic_exchange_n(&g_forget_zone, 0u, __ATOMIC_ACQ_REL);
    if (forget != 0 && g_kept != nullptr && g_kept->zone == forget - 1) {
        free_pack(g_kept);
        g_kept = nullptr;
    }
    if (g_kept != nullptr && now_ms >= g_kept_ms && now_ms - g_kept_ms > KEEP_MS) {
        free_pack(g_kept);
        g_kept = nullptr;
    }
    if (on(w) && __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) == 0 && g_started_gen != gen_of(w) &&
        __atomic_load_n(&g_ready, __ATOMIC_ACQUIRE) == nullptr) {
        start(gen_of(w));
    }
}

loaded* take(uint32_t gen)
{
    // Owned before it is read: the co-op thread frees an unwanted pack straight out of g_ready.
    loaded* p = __atomic_exchange_n(&g_ready, static_cast<loaded*>(nullptr), __ATOMIC_ACQ_REL);
    if (p != nullptr && p->gen != gen) {
        retire(p);
        return nullptr;
    }
    return p;
}

void retire(loaded* p)
{
    if (p == nullptr) {
        return;
    }
    loaded* head = __atomic_load_n(&g_retired, __ATOMIC_ACQUIRE);
    do {
        p->next = head;
    } while (!__atomic_compare_exchange_n(&g_retired, &head, p, true, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
}

const counters* stats() { return &g_counters; }

status_view status()
{
    AcquireSRWLockExclusive(&g_status_lock);
    status_view v = g_status;
    ReleaseSRWLockExclusive(&g_status_lock);
    v.state = __atomic_load_n(&g_state, __ATOMIC_ACQUIRE);
    return v;
}

build_view build_status()
{
    AcquireSRWLockExclusive(&g_status_lock);
    const build_view v = g_build;
    ReleaseSRWLockExclusive(&g_status_lock);
    return v;
}

const char* why_text(uint32_t why)
{
    switch (why) {
    case PW_NONE: return "none";
    case PW_NO_FOLDER: return "game folder unknown";
    case PW_NO_FILE: return "no pack file";
    case PW_READ: return "read failed";
    case PW_TOO_LARGE: return "pack too large";
    case PW_NO_MEMORY: return "no memory";
    case PW_THREAD: return "worker thread did not start";
    case PW_BAD: return "bad pack";
    case PW_NO_ZONE: return "the location is in no zone";
    case PW_CANCELLED: return "build cancelled";
    case PW_BUILD: return "could not build from the game files";
    default: return "?";
    }
}

// ---- host tests ----
void test_reset()
{
    if (g_thread != nullptr) {
        WaitForSingleObject(g_thread, 10000);
    }
    if (__atomic_load_n(&g_busy, __ATOMIC_ACQUIRE) != 0) {
        collect();
    }
    free_pack(__atomic_exchange_n(&g_ready, static_cast<loaded*>(nullptr), __ATOMIC_ACQ_REL));
    free_pack(g_kept);
    g_kept = nullptr;
    g_kept_ms = 0;
    g_now_ms = 0;
    g_reused = 0;
    loaded* done = __atomic_exchange_n(&g_retired, static_cast<loaded*>(nullptr), __ATOMIC_ACQ_REL);
    while (done != nullptr) {
        loaded* next = done->next;
        free_pack(done);
        done = next;
    }
    volatile uint64_t* field = &g_counters.wanted;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    g_want = 0;
    g_forget_zone = 0;
    g_want_location = 0;
    g_want_zone = NO_ZONE;
    g_failed_gen = 0;
    g_started_gen = 0;
    g_inline = 0;
    g_state = PS_IDLE;
    g_status = status_view{};
    g_build = build_view{};
    g_job = job{};
}

void test_set_root(const wchar_t* x64_dir) { attach(x64_dir); }
void test_inline(int32_t v) { __atomic_store_n(&g_inline, v, __ATOMIC_RELEASE); }
uint32_t test_resident() { return __atomic_load_n(&g_resident, __ATOMIC_ACQUIRE); }
uint32_t test_worker_busy() { return __atomic_load_n(&g_busy, __ATOMIC_ACQUIRE); }

}  // namespace ilc::overlay::backdrop::pack
