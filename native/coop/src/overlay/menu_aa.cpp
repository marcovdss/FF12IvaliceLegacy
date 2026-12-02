// Main menu anti-aliasing (see menu_aa.h).
#include "overlay/menu_aa.h"

#include "patch/patch_engine.h"
#include "patch/site_table.h"
#include "runtime/log.h"
#include "runtime/probe.h"

namespace ilc::overlay::menu_aa {
namespace {

namespace af = facts;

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

constexpr const char* PIN_IDS[] = {"AA-01@", "AA-01", "AA-V1", "AA-V1b", "AA-V2", "AA-V2b", "AA-V5", "AA-V6",
                                   "AA-V7", "AA-V7b"};
constexpr uint32_t PINS = sizeof(PIN_IDS) / sizeof(PIN_IDS[0]);
constexpr uint64_t PIN_VA[PINS] = {af::PRECEDENT, af::ENQUEUE, 0x1F3090, 0x1F3110, 0x191DA0, 0x191E20, 0x1925D0,
                                   0x18F8F0, 0x1F314E, 0x1F318F};
constexpr bool pins_listed()
{
    for (uint32_t k = 0; k < PINS; ++k) {
        const int32_t row = find_row(PIN_IDS[k]);
        if (row < 0 || patch::SITES[row].kind != ILC_SITE_KIND_VERIFY || patch::SITES[row].policy != ILC_SITE_POLICY_INFO ||
            patch::SITES[row].rva != PIN_VA[k] - af::PINNED_BASE) {
            return false;
        }
    }
    return true;
}
static_assert(pins_listed(), "AA-01@, AA-01, AA-V1(b), AA-V2(b), AA-V5..AA-V7(b): INFO rows of the pass and its gates");

// The precedent's pinned call at +0x16 is E8 rel32 to ENQUEUE.
constexpr bool precedent_names_the_enqueue()
{
    const patch::site& s = patch::SITES[find_row("AA-01@")];
    const uint32_t at = af::PRECEDENT_CALL;
    if (s.length < at + 5 || static_cast<uint8_t>(s.expected[at]) != 0xE8) {
        return false;
    }
    uint32_t rel = 0;
    for (uint32_t k = 0; k < 4; ++k) {
        rel |= static_cast<uint32_t>(static_cast<uint8_t>(s.expected[at + 1 + k])) << (8 * k);
    }
    const int64_t target = static_cast<int64_t>(af::PRECEDENT + at + 5) + static_cast<int32_t>(rel);
    return target == static_cast<int64_t>(af::ENQUEUE);
}
static_assert(precedent_names_the_enqueue(), "AA-01@ +0x16 calls 0x17FD70");

constexpr uint32_t PIN_BYTES_MAX = 128;   // patch::CHECKED_MAX
constexpr uint64_t PIN_RECHECK_MS = 5000;

uintptr_t g_base = 0x120000;   // NOTADDR: the pinned image base until attach
counters g_counters = {};
volatile uint32_t g_choice = ILC_MENU_AA_GAME;
volatile int32_t g_force_pins = -1;
volatile int32_t g_force_gates = -1;
volatile uint32_t g_pins = 0;          // 0 unknown, 1 stock, 2 off
volatile int32_t g_pin_row = -1;
void (*volatile g_test_enqueue)() = nullptr;
uint64_t g_pins_ms = 0;
// Game thread: the open's gates, published once per open under g_snap_seq.
volatile uint32_t g_open_pending = 1;
volatile uint32_t g_snap_seq = 0;
gates g_snap = {};
// Co-op thread.
uint32_t g_logged_seq = 0;
uint32_t g_logged_choice = 0xFF;
uint32_t g_logged_pins = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

uint64_t game(uint64_t va) { return g_base + (va - af::PINNED_BASE); }

template <typename T>
bool load_at(uint64_t address, T* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

bool row_stock(int32_t row)
{
    const patch::site& s = patch::SITES[row];
    uint8_t bytes[PIN_BYTES_MAX];
    if (s.length > sizeof(bytes) || !read_game(bytes, reinterpret_cast<const void*>(g_base + s.rva), s.length)) {
        return false;
    }
    for (uint32_t i = 0; i < s.length; ++i) {
        if (bytes[i] != static_cast<uint8_t>(s.expected[i])) {
            return false;
        }
    }
    return true;
}

bool pins_ok()
{
    const int32_t forced = __atomic_load_n(&g_force_pins, __ATOMIC_ACQUIRE);
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_pins, __ATOMIC_ACQUIRE) == 1;
}

gates read_gates()
{
    gates g = {};
    uint64_t settings = 0;
    bool ok = load_at(game(af::PP_GLOBAL), &g.pp) && g.pp != 0;
    uint64_t cc_object = 0;
    ok = ok && load_at(g.pp + af::PP_CC, &g.cc) && load_at(g.pp + af::PP_BLUR, &g.blur) &&
         load_at(g.pp + af::PP_AA, &g.aa) && load_at(g.pp + af::PP_AA_READY, &g.aa_ready) &&
         load_at(g.pp + af::PP_CC_AT_END, &g.cc_at_end) && load_at(g.pp + af::PP_SMAA, &g.smaa) &&
         load_at(g.pp + af::PP_CC_OBJECT, &cc_object) && load_at(game(af::SCREEN_FLAG), &g.screen);
    g.cc_object = cc_object != 0 ? 1 : 0;
    uint64_t list = 0;
    g.list_read = load_at(game(af::ORDERED_LIST), &list) && list != 0 && load_at(list + af::LIST_MASK, &g.list_mask)
                      ? 1
                      : 0;
    if (load_at(game(af::SETTINGS_GLOBAL), &settings) && settings != 0) {
        load_at(settings + af::SET_MSAA, &g.msaa);
        load_at(settings + af::SET_POST_AA, &g.post_aa);
    }
    g.read = ok ? 1u : 0u;
    return g;
}

const char* choice_name(uint32_t c) { return c == ILC_MENU_AA_GAME ? "game" : "off"; }

}  // namespace

bool gates_allow(const gates& g)
{
    return g.read != 0 && g.pp != 0 && g.cc == 1 && g.cc_object != 0 && g.cc_at_end == 0;
}

void attach(uintptr_t image_base) { g_base = image_base; }

void configure_from_settings(const ilc_settings& s)
{
    __atomic_store_n(&g_choice, s.menu_aa == ILC_MENU_AA_GAME ? 1u : 0u, __ATOMIC_RELEASE);
}

uint8_t choice() { return static_cast<uint8_t>(__atomic_load_n(&g_choice, __ATOMIC_ACQUIRE)); }

// ---- game thread ----
void after_copies()
{
    const bool on = choice() == ILC_MENU_AA_GAME;
    const bool open = __atomic_exchange_n(&g_open_pending, 0u, __ATOMIC_ACQ_REL) != 0;
    const int32_t forced = __atomic_load_n(&g_force_gates, __ATOMIC_ACQUIRE);
    gates g = {};
    if ((on && forced < 0) || open) {
        g = read_gates();
    }
    if (open) {
        __atomic_add_fetch(&g_snap_seq, 1u, __ATOMIC_ACQ_REL);
        g_snap = g;
        __atomic_add_fetch(&g_snap_seq, 1u, __ATOMIC_ACQ_REL);
        bump(g_counters.opens);
    }
    if (!on) {
        return;
    }
    if (!pins_ok()) {
        bump(g_counters.refused_pins);
        return;
    }
    if (forced >= 0 ? forced == 0 : !gates_allow(g)) {
        bump(g_counters.refused_gates);
        return;
    }
    void (*fn)() = __atomic_load_n(&g_test_enqueue, __ATOMIC_ACQUIRE);
    if (fn == nullptr) {
        fn = reinterpret_cast<void (*)()>(game(af::ENQUEUE));
    }
    fn();
    bump(g_counters.enqueued);
}

void menu_closed() { __atomic_store_n(&g_open_pending, 1u, __ATOMIC_RELEASE); }

// ---- co-op thread ----
void step(uint64_t now_ms)
{
    if (__atomic_load_n(&g_pins, __ATOMIC_ACQUIRE) == 0 || now_ms - g_pins_ms >= PIN_RECHECK_MS) {
        g_pins_ms = now_ms;
        int32_t bad = -1;
        for (uint32_t k = 0; k < PINS && bad < 0; ++k) {
            const int32_t row = find_row(PIN_IDS[k]);
            if (!row_stock(row)) {
                bad = row;
            }
        }
        __atomic_store_n(&g_pin_row, bad, __ATOMIC_RELAXED);
        __atomic_store_n(&g_pins, bad < 0 ? 1u : 2u, __ATOMIC_RELEASE);
    }
    const uint32_t c = choice();
    const uint32_t pins = __atomic_load_n(&g_pins, __ATOMIC_ACQUIRE);
    if (c != g_logged_choice || pins != g_logged_pins) {
        g_logged_choice = c;
        g_logged_pins = pins;
        log::line l;
        l.s("menu anti-aliasing: ").s(choice_name(c));
        if (pins == 2) {
            const int32_t row = __atomic_load_n(&g_pin_row, __ATOMIC_RELAXED);
            l.s(" (off: ").s(row >= 0 ? patch::SITES[row].id : "?").s(" is not stock, no pass is enqueued)");
        }
        log::post(pins == 2 && c != ILC_MENU_AA_OFF ? log::WARNING : log::INFO, l);
    }
    const uint32_t s1 = __atomic_load_n(&g_snap_seq, __ATOMIC_ACQUIRE);
    if ((s1 & 1u) != 0 || s1 == g_logged_seq) {
        return;
    }
    const gates g = g_snap;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&g_snap_seq, __ATOMIC_ACQUIRE) != s1) {
        return;
    }
    g_logged_seq = s1;
    log::line l;
    l.s("menu AA open: ").s(choice_name(c)).s(", ").s(gates_allow(g) ? "gates ok" : "gates refuse").s(", pins ")
        .u(pins).s("; pp 180=").u(g.cc).s(" 19a=").u(g.blur).s(" 3e8=").u(g.aa).s(" 3e9=").u(g.aa_ready).s(" 4a0=").u(g.cc_at_end).s(" 4a3=")
        .u(g.smaa).s(" 2f8=").u(g.cc_object).s(", screen ").u(g.screen).s(", MSAA ").u(g.msaa).s(" PostAA ")
        .u(g.post_aa).s(", mask ").x(g.list_mask).s(g.list_read != 0 ? "" : "?").s("; enqueued ")
        .u(__atomic_load_n(&g_counters.enqueued, __ATOMIC_RELAXED));
    log::post(log::INFO, l);
}

const counters* stats() { return &g_counters; }

status_view status()
{
    status_view v = {};
    v.choice = choice();
    v.pins = static_cast<uint8_t>(__atomic_load_n(&g_pins, __ATOMIC_ACQUIRE));
    v.pin_row = __atomic_load_n(&g_pin_row, __ATOMIC_RELAXED);
    for (uint32_t tries = 0; tries < 4; ++tries) {
        const uint32_t s1 = __atomic_load_n(&g_snap_seq, __ATOMIC_ACQUIRE);
        v.last = g_snap;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if ((s1 & 1u) == 0 && __atomic_load_n(&g_snap_seq, __ATOMIC_ACQUIRE) == s1) {
            return v;
        }
    }
    v.last = gates{};   // the game thread kept writing it: nothing rather than a torn copy
    return v;
}

// ---- host tests ----
void test_reset()
{
    volatile uint64_t* field = &g_counters.enqueued;
    for (uint32_t k = 0; k < sizeof(counters) / sizeof(uint64_t); ++k) {
        field[k] = 0;
    }
    g_choice = ILC_MENU_AA_GAME;
    g_force_pins = -1;
    g_force_gates = -1;
    g_pins = 0;
    g_pin_row = -1;
    g_test_enqueue = nullptr;
    g_pins_ms = 0;
    g_open_pending = 1;
    g_snap_seq = 0;
    g_snap = gates{};
    g_logged_seq = 0;
    g_logged_choice = 0xFF;
    g_logged_pins = 0;
}

void test_set_base(uintptr_t image_base) { g_base = image_base; }
void test_force_pins(int32_t ok) { __atomic_store_n(&g_force_pins, ok, __ATOMIC_RELEASE); }
void test_force_gates(int32_t ok) { __atomic_store_n(&g_force_gates, ok, __ATOMIC_RELEASE); }
void test_set_enqueue(void (*fn)()) { __atomic_store_n(&g_test_enqueue, fn, __ATOMIC_RELEASE); }
void test_set_choice(uint8_t c) { __atomic_store_n(&g_choice, c == ILC_MENU_AA_GAME ? 1u : 0u, __ATOMIC_RELEASE); }
gates test_read_gates() { return read_gates(); }

}  // namespace ilc::overlay::menu_aa
