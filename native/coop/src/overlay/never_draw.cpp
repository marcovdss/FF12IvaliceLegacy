// Never-draw switch DN-01 (see never_draw.h).
#include "overlay/never_draw.h"

#include "patch/patch_engine.h"
#include "runtime/probe.h"

namespace ilc::overlay::never_draw {
namespace {

namespace nf = facts;

constexpr bool same_id(const char* a, const char* b)
{
    while (*a != '\0' && *a == *b) {
        ++a;
        ++b;
    }
    return *a == *b;
}

constexpr int32_t find_row(const char* id)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        if (same_id(patch::SITES[row].id, id)) {
            return static_cast<int32_t>(row);
        }
    }
    return -1;
}

constexpr int32_t ROW_DN = find_row("DN-01");
static_assert(ROW_DN >= 0 && patch::SITES[ROW_DN].kind == ILC_SITE_KIND_DETOUR &&
                  patch::SITES[ROW_DN].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[ROW_DN].subsystem == ILC_SITE_SUBSYS_RENDER &&
                  patch::SITES[ROW_DN].rva == nf::SITE - nf::PINNED_BASE,
              "DN-01: a RENDER detour at the window draw's switch point");

// seq: odd while the writer is inside, only ever grows. `window` 0 = empty.
struct slot {
    volatile uint32_t seq;
    volatile uint32_t mode;
    volatile uint64_t window;
    volatile uint64_t handler;
};

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
slot g_slots[SLOTS] = {};
volatile uint32_t g_used = 0;   // bit per non-empty slot: the detour's fast path
counters g_counters = {};
volatile int32_t g_force_ready = -1;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - nf::PINNED_BASE); }

bool load_u64(uint64_t address, uint64_t* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(*out));
}

// The live stage window's parents (up to the root), or none when the window is absent or not the stage window.
uint32_t stage_ancestors(uint64_t* out)
{
    uint64_t owner = 0;
    uint64_t stage = 0;
    uint64_t handler = 0;
    if (!load_u64(game(nf::STAGE_OWNER_PTR), &owner) || !load_u64(owner + nf::STAGE_SLOT, &stage) ||
        !load_u64(stage, &handler) || handler != game(nf::STAGE_HANDLER)) {
        return 0;
    }
    uint32_t n = 0;
    uint64_t w = stage;
    while (n < nf::PARENT_DEPTH_MAX && load_u64(w + nf::WINDOW_PARENT, &w) && w != 0) {
        out[n++] = w;
    }
    return n;
}

bool refused(const entry& e, const uint64_t* ancestors, uint32_t n)
{
    if (e.handler == game(nf::STAGE_HANDLER)) {
        return true;
    }
    for (uint32_t k = 0; e.mode == MODE_SUBTREE && k < n; ++k) {
        if (e.window == ancestors[k]) {
            return true;
        }
    }
    return false;
}

void write_slot(uint32_t k, const entry& e)
{
    slot& s = g_slots[k];
    if (s.window == e.window && s.handler == e.handler && s.mode == e.mode) {
        return;
    }
    if (e.window == 0) {
        __atomic_and_fetch(&g_used, ~(1u << k), __ATOMIC_RELEASE);
    }
    const uint32_t odd = (s.seq + 1u) | 1u;
    __atomic_store_n(&s.seq, odd, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    s.window = e.window;
    s.handler = e.handler;
    s.mode = e.mode;
    __atomic_store_n(&s.seq, odd + 1u, __ATOMIC_RELEASE);
    if (e.window != 0) {
        __atomic_or_fetch(&g_used, 1u << k, __ATOMIC_RELEASE);
    }
    bump(g_counters.publishes);
}

bool read_slot(uint32_t k, uint64_t window, entry* out)
{
    const slot& s = g_slots[k];
    const uint32_t first = __atomic_load_n(&s.seq, __ATOMIC_ACQUIRE);
    if ((first & 1u) != 0 || s.window != window) {
        return false;
    }
    out->window = window;
    out->handler = s.handler;
    out->mode = s.mode;
    out->reserved = 0;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return __atomic_load_n(&s.seq, __ATOMIC_RELAXED) == first && s.window == window;
}

uint32_t lookup(uint64_t window, uint64_t handler_now)
{
    entry e;
    return find(window, &e) ? decide(&e, handler_now) : MODE_NONE;
}

// DN-01 (game main-loop thread, every gated window, both passes). [rbx] is the window the draw is walking: the gate at
// 0x245E88 read its flags already.
int32_t dn01(patch::ctx* c, uint32_t)
{
    if (__atomic_load_n(&g_used, __ATOMIC_ACQUIRE) == 0) {
        return patch::RUN_ORIGINAL;
    }
    const uint64_t w = c->rbx;
    entry e;
    if (w == 0 || !find(w, &e)) {
        return patch::RUN_ORIGINAL;
    }
    const uint64_t handler = *reinterpret_cast<volatile const uint64_t*>(w);
    switch (decide(&e, handler)) {
    case MODE_OWN:
        bump(g_counters.skipped_own);
        c->resume = game(nf::RESUME_OWN);
        return patch::RESUME;
    case MODE_SUBTREE:
        bump(g_counters.skipped_subtree);
        c->resume = game(nf::RESUME_SUBTREE);
        return patch::RESUME;
    default:
        bump(g_counters.stale);
        return patch::RUN_ORIGINAL;
    }
}

}  // namespace

uint32_t decide(const entry* found, uint64_t handler_now)
{
    if (found == nullptr || found->window == 0 || found->handler == 0 || found->handler != handler_now) {
        return MODE_NONE;
    }
    return found->mode == MODE_OWN || found->mode == MODE_SUBTREE ? found->mode : MODE_NONE;
}

bool set(uint32_t who, const entry* entries, uint32_t n)
{
    if (who >= OWNER_COUNT) {
        return false;
    }
    bool fits = n <= SLOTS_PER_OWNER;
    if (fits && n != 0) {
        uint64_t ancestors[nf::PARENT_DEPTH_MAX];
        const uint32_t depth = stage_ancestors(ancestors);
        for (uint32_t k = 0; fits && k < n; ++k) {
            fits = !refused(entries[k], ancestors, depth);
        }
    }
    for (uint32_t k = 0; k < SLOTS_PER_OWNER; ++k) {
        const entry none = {};
        write_slot(who * SLOTS_PER_OWNER + k, fits && k < n ? entries[k] : none);
    }
    return fits;
}

void clear(uint32_t who)
{
    set(who, nullptr, 0);
}

uint32_t count(uint32_t who)
{
    if (who >= OWNER_COUNT) {
        return 0;
    }
    const uint32_t used = __atomic_load_n(&g_used, __ATOMIC_ACQUIRE) >> (who * SLOTS_PER_OWNER);
    return static_cast<uint32_t>(__builtin_popcount(used & ((1u << SLOTS_PER_OWNER) - 1u)));
}

bool find(uint64_t window, entry* out)
{
    uint32_t used = __atomic_load_n(&g_used, __ATOMIC_ACQUIRE);
    while (used != 0) {
        const uint32_t k = static_cast<uint32_t>(__builtin_ctz(used));
        used &= used - 1u;
        if (read_slot(k, window, out)) {
            return true;
        }
    }
    return false;
}

bool ready()
{
    const int32_t forced = __atomic_load_n(&g_force_ready, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    const uint32_t row = static_cast<uint32_t>(ROW_DN);
    return patch::trampoline(row) != nullptr && patch::gate(row) != 0 && patch::subsystem_live(ILC_SUBSYS_RENDER);
}

void attach(uintptr_t image_base)
{
    g_base = image_base;
    const uint32_t row = static_cast<uint32_t>(ROW_DN);
    if (!patch::set_handler(row, dn01) || !patch::set_site_armed(row, true)) {
        patch::set_site_armed(row, false);
    }
}

const counters* stats()
{
    return &g_counters;
}

// ---- host tests ----
void test_reset()
{
    for (uint32_t k = 0; k < SLOTS; ++k) {
        g_slots[k].window = 0;
        g_slots[k].handler = 0;
        g_slots[k].mode = 0;
        g_slots[k].seq = 0;
    }
    g_used = 0;
    volatile uint64_t* field = &g_counters.skipped_own;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    g_force_ready = -1;
}

uint32_t test_lookup(uint64_t window, uint64_t handler_now)
{
    return lookup(window, handler_now);
}

void test_poke_seq(uint32_t k, uint32_t seq)
{
    if (k < SLOTS) {
        __atomic_store_n(&g_slots[k].seq, seq, __ATOMIC_RELEASE);
    }
}

uint32_t test_seq(uint32_t k)
{
    return k < SLOTS ? __atomic_load_n(&g_slots[k].seq, __ATOMIC_ACQUIRE) : 0;
}

void test_force_ready(int32_t state)
{
    __atomic_store_n(&g_force_ready, state, __ATOMIC_RELEASE);
}

int32_t test_handler(patch::ctx* c)
{
    return dn01(c, 1);
}

void test_set_base(uintptr_t image_base)
{
    g_base = image_base;
}

}  // namespace ilc::overlay::never_draw
