#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "hud/target_circle.h"

#include <string.h>

#include "control/control.h"
#include "firewall/firewall.h"
#include "hud/circles.h"
#include "hud/world_marks.h"
#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "patch/site_table.h"
#include "runtime/log.h"
#include "runtime/probe.h"
#include "session/game_facts.h"
#include "session/reader.h"
#include "session/session.h"
#include "submit/submit.h"
#include "targets/live.h"
#include "targets/targets_facts.h"

namespace ilc::hud::target_circle {
namespace {

namespace tf = targets::facts;
namespace sf = session::facts;

struct pin {
    uint64_t va;
    uint8_t n;
    uint8_t bytes[96];
};
// 0x290370 and 0x290990 whole (their +0x10F6C/70/72/68 and +0x10EF0 writes); the rest by their first bytes.
constexpr pin PROLOGUES[] = {
    {FN_REQUEST, 89, {0x44, 0x8B, 0xC9, 0x85, 0xD2, 0x74, 0x16, 0x48, 0x8B, 0x0D, 0x02, 0xBB, 0xE0, 0x01, 0x41, 0x8B,
                      0xD1, 0x48, 0x81, 0xC1, 0xA0, 0x7E, 0x00, 0x00, 0xE9, 0xB3, 0xC6, 0xFF, 0xFF, 0x48, 0x8B, 0x05,
                      0xEC, 0xBA, 0xE0, 0x01, 0x33, 0xC9, 0x44, 0x89, 0x88, 0x6C, 0x0F, 0x01, 0x00, 0x48, 0x8B, 0x05,
                      0xDC, 0xBA, 0xE0, 0x01, 0x66, 0x89, 0x88, 0x70, 0x0F, 0x01, 0x00, 0x48, 0x8B, 0x05, 0xCE, 0xBA,
                      0xE0, 0x01, 0x66, 0x44, 0x89, 0x80, 0x72, 0x0F, 0x01, 0x00, 0x48, 0x8B, 0x05, 0xBF, 0xBA, 0xE0,
                      0x01, 0x83, 0x88, 0x68, 0x0F, 0x01, 0x00, 0x08, 0xC3}},
    {FN_RETIRE, 83, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0xE5, 0xB4, 0xE0, 0x01, 0x48, 0x8B, 0x88, 0x00, 0x0F,
                     0x01, 0x00, 0x48, 0x85, 0xC9, 0x74, 0x0C, 0xE8, 0x44, 0xBB, 0xFF, 0xFF, 0x48, 0x8B, 0x05, 0xCD,
                     0xB4, 0xE0, 0x01, 0x83, 0xA0, 0x68, 0x0F, 0x01, 0x00, 0xF7, 0x48, 0x8B, 0x05, 0xBF, 0xB4, 0xE0,
                     0x01, 0x48, 0xC7, 0x80, 0xF0, 0x0E, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x0D, 0xAD,
                     0xB4, 0xE0, 0x01, 0x48, 0x81, 0xC1, 0xA0, 0x7E, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xE9, 0x5D,
                     0xBF, 0xFF, 0xFF}},
    {FN_CLEAR, 16, {0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x85, 0xB4, 0xE0, 0x01, 0x48, 0x85, 0xC0, 0x74, 0x7D}},
    {FN_TARGETABLE, 12, {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xD9, 0xE8, 0x03, 0xC6, 0x0A}},
    {FN_IS_PARTY, 13, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x81, 0xEC, 0xF0, 0x00, 0x00, 0x00}},
    {FN_LOOKUP, 15, {0x48, 0x83, 0xEC, 0x28, 0x85, 0xC9, 0x75, 0x07, 0x33, 0xC0, 0x48, 0x83, 0xC4, 0x28, 0xC3}},
    {FN_CATEGORY, 16, {0x48, 0x85, 0xC9, 0x74, 0x08, 0x0F, 0xB6, 0x41, 0x0E, 0x83, 0xE0, 0x0F, 0xC3, 0x33, 0xC0, 0xC3}},
};

// The bind reads +0xD7C/+0xD78 (0x28DA09), 0x271650 packs TEX0. 0x291893 is TG-03's hook window: not pinned here.
constexpr pin TINT_PINS[] = {
    {0x28DA09, 15, {0x8B, 0x87, 0x7C, 0x0D, 0x00, 0x00, 0x41, 0x0F, 0xB7, 0x50, 0x16, 0x44, 0x8D, 0x0C, 0x48}},
    {0x271691, 21, {0x43, 0x8D, 0x04, 0x51, 0x03, 0xC0, 0x48, 0x63, 0xC8, 0x49, 0x8D, 0x40, 0x20, 0x48, 0xC1, 0xE1,
                    0x25, 0x48, 0x03, 0x4A, 0x30}},
    {KIND_TABLE, 4, {0x04, 0x00, 0x01, 0x00}},
};

counters g_counters;
volatile uint32_t g_attached = 0;
volatile uint32_t g_tint_pins = 0;
volatile int32_t g_force_tint = -1;
volatile uint64_t g_want = 0;      // handle | palette << 32 in one store: a seat change recolours the same handle
volatile uint64_t g_tinted = 0;    // game thread
volatile uint8_t g_stock_palette = PALETTE_NONE;   // co-op thread: P1's palette for the stock circle (per-seat mode)

void set_stock_palette(uint8_t palette) { __atomic_store_n(&g_stock_palette, palette, __ATOMIC_RELEASE); }
volatile uint32_t g_enabled = 1;
volatile int32_t g_force_live = -1;
volatile int32_t g_force_p1 = -1;
volatile int32_t g_last_job = 0;
volatile uint32_t g_site = circles::SITE_UNREADABLE;
volatile uintptr_t g_base = PINNED_BASE;
const game_fns* volatile g_test_fns = nullptr;
volatile uint64_t g_test_ui = 0;
volatile uint32_t g_wanted = 0;   // co-op thread writes, game thread reads

// Co-op thread only.
bool g_in_flight = false;
uint32_t g_ticket = 0;
uint64_t g_pushed_ms = 0;
uint32_t g_pushed = 0;
uint32_t g_epoch_seen = 0;
uint32_t g_last_hover[SEATS] = {};
uint64_t g_since[SEATS] = {};

// Game thread only; status() reads them racily for diagnostics.
volatile uint32_t g_applied = 0;
volatile uint32_t g_applied_epoch = 0;
volatile uint32_t g_kind = 0;

void bump(volatile uint64_t& c) { __atomic_add_fetch(&c, 1, __ATOMIC_RELAXED); }

bool pinned(session::game_reader& r)
{
    for (const pin& p : PROLOGUES) {
        uint8_t now[sizeof(p.bytes)];
        if (!r.read(r.global(p.va), now, p.n) || memcmp(now, p.bytes, p.n) != 0) {
            return false;
        }
    }
    return true;
}

bool tint_pinned(session::game_reader& r)
{
    for (const pin& p : TINT_PINS) {
        uint8_t now[sizeof(p.bytes)];
        if (!r.read(r.global(p.va), now, p.n) || memcmp(now, p.bytes, p.n) != 0) {
            return false;
        }
    }
    return true;
}

bool targets_live()
{
    const int32_t forced = g_force_live;
    if (forced >= 0) {
        return forced != 0;
    }
    return patch::subsystem_live(ILC_SUBSYS_TARGETS_CARDS);
}

bool wanted_now()
{
    return __atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) != 0 && targets_live();
}

uintptr_t at(uint64_t va) { return g_base + (va - PINNED_BASE); }

game_fns live_fns()
{
    const game_fns* test = g_test_fns;
    if (test != nullptr) {
        return *test;
    }
    game_fns f;
    f.request = reinterpret_cast<decltype(f.request)>(at(FN_REQUEST));
    f.retire = reinterpret_cast<decltype(f.retire)>(at(FN_RETIRE));
    f.clear = reinterpret_cast<decltype(f.clear)>(at(FN_CLEAR));
    f.targetable = reinterpret_cast<decltype(f.targetable)>(at(FN_TARGETABLE));
    f.is_party = reinterpret_cast<decltype(f.is_party)>(at(FN_IS_PARTY));
    f.lookup = reinterpret_cast<decltype(f.lookup)>(at(FN_LOOKUP));
    f.category = reinterpret_cast<decltype(f.category)>(at(FN_CATEGORY));
    return f;
}

uint64_t ui_manager()
{
    const uint64_t test = g_test_ui;
    if (test != 0) {
        return test;
    }
    uint64_t ui = 0;
    return load_game(&ui, reinterpret_cast<const void*>(at(UI_PTR)), sizeof(ui)) ? ui : 0;
}

void set_wanted(uint32_t handle, uint8_t palette = PALETTE_NONE)
{
    __atomic_store_n(&g_want, uint64_t{handle} | (uint64_t{palette} << 32), __ATOMIC_RELEASE);
    __atomic_store_n(&g_wanted, handle, __ATOMIC_RELEASE);
}

bool tint_ok()
{
    const int32_t forced = g_force_tint;
    return forced >= 0 ? forced != 0 : __atomic_load_n(&g_tint_pins, __ATOMIC_ACQUIRE) != 0;
}

template <typename T>
bool node_read(uint64_t address, T* out)
{
    *out = 0;
    return address != 0 && load_game(out, reinterpret_cast<const void*>(address), sizeof(T));
}

uint8_t kind_table_palette(uint16_t kind)
{
    int8_t v = 0;
    const uint64_t at_va = g_base + (KIND_TABLE - PINNED_BASE) + (kind > 3 ? 3u : kind);
    return g_test_fns == nullptr && node_read(at_va, &v) && v >= 0 && static_cast<uint32_t>(v) < PALETTES
               ? static_cast<uint8_t>(v)
               : stock_palette(kind);
}

// Both the bind's palette and the TEX0 qword, or the packet pushed before the bind lags a frame.
bool write_palette(uint64_t node, uint64_t texture, uint32_t palette)
{
    uint64_t clut = 0;
    if (!node_read(texture + TEXTURE_CLUT, &clut)) {
        return false;
    }
    const uint32_t row = 0;
    const uint64_t tex0 = tex0_of(clut, palette);
    return store_game(reinterpret_cast<void*>(node + NODE_PALETTE), &palette, 4) &&
           store_game(reinterpret_cast<void*>(node + NODE_PALETTE_ROW), &row, 4) &&
           store_game(reinterpret_cast<void*>(node + NODE_TEX0), &tex0, 8);
}

void tint_step(uint64_t ui)
{
    if (!tint_ok() || ui == 0) {
        return;
    }
    tint_in in = {};
    in.tinted = __atomic_load_n(&g_tinted, __ATOMIC_RELAXED);
    in.applied = g_applied;
    const uint64_t want = __atomic_load_n(&g_want, __ATOMIC_ACQUIRE);
    in.palette = static_cast<uint32_t>(want) == in.applied && in.applied != 0 ? static_cast<uint8_t>(want >> 32)
                                                                               : PALETTE_NONE;
    if (node_read(ui + UI_CIRCLE_NODE, &in.node) && in.node != 0) {
        node_read(in.node + NODE_TEXTURE, &in.texture);
        node_read(in.node + NODE_HANDLE, &in.target);
        node_read(in.node + NODE_VARIANT, &in.variant);
        node_read(in.node + NODE_STATE, &in.state);
    }
    const uint8_t stock = __atomic_load_n(&g_stock_palette, __ATOMIC_ACQUIRE);
    if (in.applied == 0 && stock < PALETTES) {
        in.applied = in.target;   // per-seat circles: the stock circle is P1's own target list
        in.palette = stock;
    }
    const uint8_t act = tint_decide(in);
    if (act == TINT_SEAT && write_palette(in.node, in.texture, in.palette)) {
        __atomic_store_n(&g_tinted, in.node, __ATOMIC_RELAXED);
        return;
    }
    if (act == TINT_STOCK) {
        uint16_t kind = 0;
        node_read(ui + UI_CIRCLE_KIND, &kind);
        write_palette(in.node, in.texture, kind_table_palette(kind));
    }
    if (act != TINT_SEAT && (in.node == 0 || in.node != in.tinted || act == TINT_STOCK)) {
        __atomic_store_n(&g_tinted, uint64_t{0}, __ATOMIC_RELAXED);   // a fading node keeps the seat colour
    }
}

template <typename T>
T ui_field(uint64_t ui, uint32_t offset)
{
    T v = 0;
    return ui != 0 && load_game(&v, reinterpret_cast<const void*>(ui + offset), sizeof(v)) ? v : T{0};
}

// 0x2917E0's own test: the current node shows `handle` and is not fading.
bool node_shows(uint64_t ui, uint32_t handle)
{
    const uint64_t node = ui_field<uint64_t>(ui, UI_CIRCLE_NODE);
    uint32_t shown = 0;
    uint16_t state = NODE_FADING;
    return node != 0 && load_game(&shown, reinterpret_cast<const void*>(node + NODE_HANDLE), sizeof(shown)) &&
           load_game(&state, reinterpret_cast<const void*>(node + NODE_STATE), sizeof(state)) && shown == handle &&
           state < NODE_FADING;
}

// The list is shared with stock requests (P1's target list): ours only while the last request was ours.
bool last_request_ours(uint64_t ui)
{
    return g_applied != 0 && ui_field<uint32_t>(ui, UI_CIRCLE_HANDLE) == g_applied;
}

bool p1_owned()
{
    const int32_t forced = g_force_p1;
    return forced >= 0 ? forced != 0 : firewall::menus_own_p1();
}

int32_t op_circle(const gtq::job& j)
{
    g_last_job = run_job(ui_manager(), static_cast<uint32_t>(j.arg[0]), j.epoch);
    return g_last_job;
}

void forget_flight()
{
    g_in_flight = false;
    g_ticket = 0;
}

void forget_hovers()
{
    memset(g_last_hover, 0, sizeof(g_last_hover));
    memset(g_since, 0, sizeof(g_since));
}

bool held(const session::seat_entry& e)
{
    return (e.flags & session::SEATF_IN_SESSION) != 0 && (e.flags & session::SEATF_ACTOR) != 0 && e.handle != 0 &&
           e.actor != 0;
}

bool seat_handle(const session::session_record& rec, uint32_t handle)
{
    for (uint32_t s = 0; s < session::SEATS; ++s) {
        if (rec.seat[s].handle == handle) {
            return true;
        }
    }
    return false;
}

// Alive, active, shown, and a type the target page lists as a foe.
bool live_foe(session::game_reader& r, const session::session_record& rec, uint32_t handle)
{
    if (handle == 0 || seat_handle(rec, handle)) {
        return false;
    }
    const uintptr_t actor = targets::live_actor(r, handle, true);
    uint64_t flags = 0;
    uintptr_t unit = 0;
    uint8_t type = 0;
    return actor != 0 && r.u64(actor + tf::ACTOR_FLAGS, &flags) && (flags & tf::ACTOR_ACTIVE) != 0 &&
           (flags & tf::ACTOR_HIDDEN) == 0 && r.ptr(actor + tf::ACTOR_UNIT, &unit) && unit != 0 &&
           r.u8(unit + tf::UNIT_TYPE, &type) && foe_type(static_cast<uint8_t>(type & 0x0F));
}

bool still_targets(session::game_reader& r, const session::seat_entry& e, uint32_t target)
{
    uint32_t handle_now = 0;
    uint32_t current = 0;
    const uintptr_t actor = static_cast<uintptr_t>(e.actor);
    return r.u32(actor + sf::ACTOR_HANDLE, &handle_now) && handle_now == e.handle &&
           r.u32(actor + sf::ACTOR_TARGET, &current) && current == target;
}

uint64_t track(uint32_t seat, uint32_t hovered, uint64_t now_ms)
{
    if (seat >= SEATS) {
        return 0;
    }
    if (hovered != g_last_hover[seat]) {
        g_last_hover[seat] = hovered;
        g_since[seat] = hovered != 0 ? (now_ms != 0 ? now_ms : 1) : 0;
    }
    return g_since[seat];
}

}

uint32_t choose(const seat_pick* picks, uint32_t count, uint32_t* seat_out)
{
    uint32_t best = NO_SEAT;
    for (uint32_t s = 0; s < count; ++s) {
        const seat_pick& p = picks[s];
        if (p.hovered != 0 && p.hovered_ok != 0 && (best == NO_SEAT || p.hovered_since > picks[best].hovered_since)) {
            best = s;
        }
    }
    uint32_t handle = best != NO_SEAT ? picks[best].hovered : 0;
    if (best == NO_SEAT) {
        for (uint32_t s = 0; s < count; ++s) {
            const seat_pick& p = picks[s];
            if (p.confirmed != 0 && p.confirmed_ok != 0 &&
                (best == NO_SEAT || p.confirmed_ms > picks[best].confirmed_ms)) {
                best = s;
            }
        }
        handle = best != NO_SEAT ? picks[best].confirmed : 0;
    }
    if (seat_out != nullptr) {
        *seat_out = best;
    }
    return handle;
}

uint16_t kind_for(int32_t party, int32_t category)
{
    if (party != 0) {
        return 1;
    }
    switch (category) {
    case 1:
    case 2:
    case 7:
        return 2;
    case 3:
        return 0;
    default:
        return 1;
    }
}

bool foe_type(uint8_t type)
{
    return type == tf::UNIT_FOE || type == tf::UNIT_MIMIC || type == tf::UNIT_HUNT;
}

// Game thread.
int32_t run_job(uint64_t ui, uint32_t handle, uint32_t epoch)
{
    bump(g_counters.jobs);
    if (ui == 0) {
        g_applied = 0;
        return JOB_NO_UI;
    }
    const game_fns f = live_fns();
    if (g_applied != 0 && g_applied_epoch != epoch) {
        f.clear();
        bump(g_counters.cleared);
        g_applied = 0;
        __atomic_store_n(&g_tinted, uint64_t{0}, __ATOMIC_RELAXED);
    }
    if (handle == 0 || !wanted_now() || __atomic_load_n(&g_wanted, __ATOMIC_ACQUIRE) != handle) {
        return JOB_SUPERSEDED;
    }
    const uint64_t entry = f.lookup(handle);
    if (entry == 0 || f.targetable(handle) == 0 || f.is_party(handle) != 0) {
        if (last_request_ours(ui)) {
            f.retire();
            bump(g_counters.retired);
            g_applied = 0;
        }
        bump(g_counters.refused);
        return JOB_REFUSED;
    }
    if (g_applied == handle && g_applied_epoch == epoch && node_shows(ui, handle)) {
        return JOB_SHOWN;
    }
    const uint16_t kind = kind_for(0, f.category(entry));
    f.request(handle, 0, kind <= KIND_MAX ? kind : 1);
    g_applied = handle;
    g_applied_epoch = epoch;
    g_kind = kind;
    bump(g_counters.requested);
    return JOB_REQUESTED;
}

namespace multi {
void tick_body(uint32_t epoch, uint64_t ui, bool wanted);
uint64_t allocate_low();
bool attach_draw();
}

bool attach(uintptr_t image_base)
{
    g_base = image_base;
    session::game_reader r(image_base);
    uint8_t window[8];
    g_site = r.read(r.global(CIRCLE_SITE), window, sizeof(window)) ? circles::classify(window)
                                                                   : static_cast<uint32_t>(circles::SITE_UNREADABLE);
    if (!pinned(r)) {
        log::post(log::WARNING, "target circle: the game's circle functions differ from the pinned build; off");
        return false;
    }
    const bool tint = tint_pinned(r);
    __atomic_store_n(&g_tint_pins, tint ? 1u : 0u, __ATOMIC_RELEASE);
    if (!tint) {
        log::post(log::WARNING, "target circle: the palette code differs from the pinned build; stock colours");
    }
    if (!gtq::register_op(OP_HUD_CIRCLE, ILC_SITE_SUBSYS_TARGETS_CARDS, op_circle)) {
        log::post(log::WARNING, "target circle: its game-thread operation could not be registered; off");
        return false;
    }
    const uint64_t arena = multi::allocate_low();
    if (arena != 0 && multi::attach_draw()) {
        multi::test_set_arena(arena);
        log::line l;
        l.s("target circle: per-seat circles, arena at ").x(arena);
        log::post(log::INFO, l);
    } else {
        log::post(log::WARNING, "target circle: no 64 KiB region below 4 GiB or MC-08 not registered; one circle");
    }
    if (g_site == circles::SITE_VISION || g_site == circles::SITE_OURS) {
        log::post(log::WARNING, "target circle: the circle list draw test at 0x28c5a0 is rewritten; circles hidden");
    }
    __atomic_store_n(&g_attached, 1u, __ATOMIC_RELEASE);
    return true;
}

bool active() { return __atomic_load_n(&g_attached, __ATOMIC_ACQUIRE) != 0; }

void set_enabled(bool on) { __atomic_store_n(&g_enabled, on ? 1u : 0u, __ATOMIC_RELEASE); }
bool enabled() { return __atomic_load_n(&g_enabled, __ATOMIC_ACQUIRE) != 0; }

void step(uint64_t now_ms)
{
    if (!active()) {
        return;
    }
    if (g_in_flight) {
        const int32_t res = gtq::await_result(g_ticket, g_pushed_ms, JOB_TTL_MS, nullptr);
        if (res != gtq::RESULT_PENDING) {
            if (res != JOB_REQUESTED && res != JOB_REFUSED && res != JOB_SHOWN) {
                g_pushed = 0;   // not run: push again; a refusal waits for the refresh
            }
            forget_flight();
        }
    }
    session::session_record rec;
    const bool multi_on = multi::ready();
    const bool p1 = p1_owned();
    // P1 on the stock menus: its target list owns the shared circle (per-seat circles keep the guests').
    if (!wanted_now() || (!p1 && !multi_on) || !session::read(&rec) || rec.head.epoch == 0 ||
        (rec.head.flags & session::GATE_WORLD) == 0 || control::current_state() != control::STATE_ON) {
        set_wanted(0);   // the tick fades what is applied
        set_stock_palette(PALETTE_NONE);
        for (uint32_t s = 0; s < SEATS; ++s) {
            multi::publish(s, 0, PALETTE_NONE);
        }
        g_pushed = 0;
        forget_hovers();
        return;
    }
    if (rec.head.epoch != g_epoch_seen) {
        g_epoch_seen = rec.head.epoch;
        forget_hovers();
        g_pushed = 0;
    }
    session::game_reader r(g_base);
    seat_pick picks[SEATS];
    memset(picks, 0, sizeof(picks));
    for (uint32_t s = 0; s < SEATS && s < session::SEATS; ++s) {
        const session::seat_entry& e = rec.seat[s];
        submit::aim_view a;
        submit::read_aim(s, now_ms, &a);
        if (!held(e)) {
            track(s, 0, now_ms);
            continue;
        }
        seat_pick& p = picks[s];
        p.hovered = a.hovered;
        p.hovered_since = track(s, a.hovered, now_ms);
        p.hovered_ok = live_foe(r, rec, a.hovered) ? 1 : 0;
        if (a.confirmed_action != 0 && a.confirmed_target != 0) {
            p.confirmed = a.confirmed_target;
            p.confirmed_ms = a.confirmed_ms;
            p.confirmed_ok = live_foe(r, rec, a.confirmed_target) && still_targets(r, e, a.confirmed_target) ? 1 : 0;
        }
    }
    bump(g_counters.samples);
    if (multi_on) {
        for (uint32_t s = 0; s < SEATS; ++s) {
            const seat_pick& p = picks[s];
            const uint32_t h = s == 0 && !p1 ? 0u
                               : p.hovered != 0 && p.hovered_ok != 0 ? p.hovered
                               : p.confirmed_ok != 0 ? p.confirmed : 0u;
            multi::publish(s, h, h != 0 ? world_marks::seat_clut(s) : PALETTE_NONE);
        }
        set_wanted(0);
        set_stock_palette(p1 ? PALETTE_NONE : world_marks::seat_clut(0));   // P1's stock circle in seat 1's palette
        return;
    }
    set_stock_palette(PALETTE_NONE);
    uint32_t seat = NO_SEAT;
    const uint32_t chosen = choose(picks, SEATS, &seat);
    set_wanted(chosen, chosen != 0 && seat < SEATS ? world_marks::seat_clut(seat) : PALETTE_NONE);
    if (chosen == 0 || g_in_flight || (chosen == g_pushed && now_ms - g_pushed_ms < REFRESH_MS)) {
        return;
    }
    const uint64_t args[gtq::ARG_COUNT] = {chosen, 0, 0, 0};
    uint32_t ticket = 0;
    const int32_t st = gtq::push(OP_HUD_CIRCLE, 0xFF, rec.head.epoch, rec.head.generation, JOB_TTL_MS, args, &ticket);
    g_pushed_ms = now_ms;
    if (st == gtq::PUSH_OK) {
        g_in_flight = true;
        g_ticket = ticket;
        g_pushed = chosen;
        bump(g_counters.pushed);
    } else {
        bump(g_counters.push_refused);
    }
}

void stop()
{
    set_wanted(0);
    forget_flight();
    forget_hovers();
    g_pushed = 0;
}

void tick(bool live, uint32_t epoch)
{
    if (!active()) {
        return;
    }
    const game_fns f = live_fns();
    const uint64_t ui = ui_manager();
    multi::tick_body(epoch, ui, live && wanted_now());
    if (g_applied != 0 && epoch != g_applied_epoch) {
        f.clear();
        bump(g_counters.cleared);
        g_applied = 0;
        __atomic_store_n(&g_tinted, uint64_t{0}, __ATOMIC_RELAXED);
        return;
    }
    if (g_applied != 0 && !(live && wanted_now() && __atomic_load_n(&g_wanted, __ATOMIC_ACQUIRE) != 0)) {
        if (last_request_ours(ui)) {
            f.retire();
            bump(g_counters.retired);
        }
        g_applied = 0;
    }
    tint_step(ui);
}

void stale_tick()
{
    if (!active()) {
        return;
    }
    const uint64_t ui = ui_manager();
    if (ui != 0 && last_request_ours(ui)) {
        live_fns().retire();   // no circle left on a foe nobody aims at while the co-op thread is stale
        bump(g_counters.retired);
    }
    g_applied = 0;   // the stock palette goes back
    set_stock_palette(PALETTE_NONE);
    tint_step(ui);
}

uint8_t tint_decide(const tint_in& in)
{
    if (in.node == 0 || in.texture == 0 || in.variant != 0 || in.state >= NODE_FADING) {
        return TINT_NONE;
    }
    if (in.applied != 0 && in.target == in.applied && in.palette < PALETTES) {
        return TINT_SEAT;
    }
    return in.tinted != 0 && in.node == in.tinted ? TINT_STOCK : TINT_NONE;
}

uint8_t stock_palette(uint16_t kind)
{
    constexpr uint8_t TABLE[4] = {4, 0, 1, 0};
    return TABLE[kind > 3 ? 3 : kind];
}

uint64_t tex0_of(uint64_t texture_clut, uint32_t palette)
{
    return texture_clut + (uint64_t{palette} << PALETTE_SHIFT);
}

const counters* stats() { return &g_counters; }

status_view status()
{
    status_view v;
    memset(&v, 0, sizeof(v));
    v.attached = active() ? 1 : 0;
    v.enabled = enabled() ? 1 : 0;
    v.site = static_cast<uint8_t>(g_site);
    v.kind = static_cast<uint8_t>(g_kind);
    v.wanted = __atomic_load_n(&g_wanted, __ATOMIC_ACQUIRE);
    v.applied = g_applied;
    v.applied_epoch = g_applied_epoch;
    v.last_job = g_last_job;
    return v;
}

void test_reset()
{
    memset(const_cast<counters*>(&g_counters), 0, sizeof(counters));
    g_enabled = 1;
    g_force_live = -1;
    g_force_p1 = -1;
    g_force_tint = -1;
    g_want = 0;
    g_tinted = 0;
    g_stock_palette = PALETTE_NONE;
    multi::test_reset();
    g_last_job = 0;
    g_test_fns = nullptr;
    g_test_ui = 0;
    g_wanted = 0;
    g_applied = 0;
    g_applied_epoch = 0;
    g_kind = 0;
    g_epoch_seen = 0;
    g_pushed_ms = 0;
    g_pushed = 0;
    forget_flight();
    forget_hovers();
}

void test_set_fns(const game_fns* fns) { g_test_fns = fns; }
void test_set_attached(bool on) { __atomic_store_n(&g_attached, on ? 1u : 0u, __ATOMIC_RELEASE); }
void test_force_live(int32_t live) { g_force_live = live; }
void test_force_p1_owned(int32_t owned) { g_force_p1 = owned; }
void test_set_tint_ok(int32_t ok) { g_force_tint = ok; }
void test_set_want(uint32_t handle, uint8_t palette) { set_wanted(handle, palette); }
uint32_t test_pins(uint64_t* va, uint32_t* length, uint32_t cap)
{
    uint32_t n = 0;
    for (const pin& p : PROLOGUES) {
        if (n < cap) {
            va[n] = p.va;
            length[n] = p.n;
        }
        ++n;
    }
    for (const pin& p : TINT_PINS) {
        if (n < cap) {
            va[n] = p.va;
            length[n] = p.n;
        }
        ++n;
    }
    return n;
}

bool test_tint_pinned(uintptr_t image_base)
{
    session::game_reader r(image_base);
    return tint_pinned(r);
}
uint64_t test_tinted() { return __atomic_load_n(&g_tinted, __ATOMIC_RELAXED); }
void test_tint(uint64_t ui) { tint_step(ui); }
void test_set_wanted(uint32_t handle) { set_wanted(handle); }
void test_set_ui(uint64_t ui) { g_test_ui = ui; }
bool test_pinned(uintptr_t image_base)
{
    session::game_reader r(image_base);
    return pinned(r);
}
uint64_t test_track(uint32_t seat, uint32_t hovered, uint64_t now_ms) { return track(seat, hovered, now_ms); }


namespace multi {
namespace {

constexpr int32_t find_row(const char* id)
{
    for (uint32_t row = 0; row < patch::SITE_COUNT; ++row) {
        const char* a = patch::SITES[row].id;
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a == *b) {
            return static_cast<int32_t>(row);
        }
    }
    return -1;
}

constexpr int32_t ROW_MC = find_row("MC-08");
static_assert(ROW_MC >= 0 && patch::SITES[ROW_MC].kind == ILC_SITE_KIND_CALL &&
                  patch::SITES[ROW_MC].policy == ILC_SITE_POLICY_PATCH &&
                  patch::SITES[ROW_MC].subsystem == ILC_SITE_SUBSYS_TARGETS_CARDS &&
                  (patch::SITES[ROW_MC].flags & ILC_SITE_FLAG_OPTIONAL) != 0 &&
                  patch::SITES[ROW_MC].rva == DRAW_SITE - PINNED_BASE &&
                  patch::island::is_call_row(static_cast<uint32_t>(ROW_MC)) &&
                  patch::island::callee_rva(static_cast<uint32_t>(ROW_MC)) == DRAW_CALLEE - PINNED_BASE,
              "MC-08: an optional TARGETS_CARDS call row at the call after the stock circle list draw");

volatile uint64_t g_arena = 0;
volatile int32_t g_force_ready = -1;
volatile int32_t g_force_mask = -1;
const list_fns* volatile g_fns = nullptr;
volatile uint64_t g_seat_want[SEATS] = {};   // co-op thread: handle | palette << 32

// Game thread.
seat_list g_seats[SEATS] = {};
uint64_t g_ui = 0;
uint64_t g_tex = 0;
uint32_t g_epoch = 0;
uint32_t g_formatted = 0;
multi_view g_view = {};

uintptr_t va_at(uint64_t va) { return g_base + (va - PINNED_BASE); }

list_fns fns()
{
    const list_fns* test = g_fns;
    if (test != nullptr) {
        return *test;
    }
    list_fns f;
    f.request = reinterpret_cast<decltype(f.request)>(va_at(FN_REQUEST));
    f.update = reinterpret_cast<decltype(f.update)>(va_at(FN_UPDATE));
    f.reap = reinterpret_cast<decltype(f.reap)>(va_at(FN_REAP));
    f.retire = reinterpret_cast<decltype(f.retire)>(va_at(FN_RETIRE));
    f.draw = reinterpret_cast<decltype(f.draw)>(va_at(FN_DRAW));
    f.format = reinterpret_cast<decltype(f.format)>(va_at(FN_FORMAT));
    return f;
}

bool armed_row()
{
    const uint32_t r = static_cast<uint32_t>(ROW_MC);
    return patch::trampoline(r) != nullptr && patch::gate(r) != 0;
}

uint32_t tick_mask()
{
    const int32_t forced = g_force_mask;
    if (forced >= 0) {
        return static_cast<uint32_t>(forced);
    }
    uint32_t m = 0;
    return node_read(va_at(TICK_MASK), &m) ? m : 0u;
}

template <typename T>
bool put(uint64_t address, T v)
{
    return store_game(reinterpret_cast<void*>(address), &v, sizeof(v));
}

void hard_reset(uint64_t ui, uint32_t epoch)
{
    memset(g_seats, 0, sizeof(g_seats));
    const uint64_t arena = __atomic_load_n(&g_arena, __ATOMIC_ACQUIRE);
    fns().format(arena, ARENA_SIZE);
    g_ui = ui;
    g_epoch = epoch;
    g_tex = 0;
    g_formatted = 1;
    ++g_view.resets;
}

// The four fields are swapped in for the one call and put back on every path.
void request_on(uint64_t ui, seat_list& s, uint32_t handle)
{
    ui_fields saved;
    if (!save_fields(ui, &saved)) {
        return;
    }
    ui_fields mine = saved;
    mine.cur = s.cur;
    mine.list = s.list;
    mine.arena = __atomic_load_n(&g_arena, __ATOMIC_ACQUIRE);
    mine.request = saved.request & ~REQUEST_RETRY;
    if (load_fields(ui, mine)) {
        fns().request(ui, handle, 0, KIND);
        ui_fields after;
        if (save_fields(ui, &after)) {
            s.cur = after.cur;
            s.list = after.list;
            s.retry = (after.request & REQUEST_RETRY) != 0 ? 1 : 0;
        }
        ++g_view.requests;
    }
    load_fields(ui, saved);
}

// Reap with our arena swapped in (0x28FA50 frees through [ui+0x10FC0]); a cur that left the list was freed
// (0x28D1C0 zeroes its state, so it would read as live).
void update_and_reap(uint64_t ui, seat_list& s)
{
    if (s.list == 0) {
        s.cur = 0;
        return;
    }
    const list_fns f = fns();
    f.update(s.list);
    uint64_t arena = 0;
    if (node_read(ui + UI_ARENA, &arena) && put<uint64_t>(ui + UI_ARENA, __atomic_load_n(&g_arena, __ATOMIC_ACQUIRE))) {
        s.list = f.reap(s.list);
        put<uint64_t>(ui + UI_ARENA, arena);
    }
    if (s.list == 0 || !on_list(s.list, s.cur)) {
        s.cur = 0;
    }
}

uint8_t paint(seat_list& s, uint8_t palette)
{
    uint8_t n = 0;
    uint64_t node = s.list;
    if (!tint_ok()) {
        palette = PALETTE_NONE;   // the palette route differs: the stock kind's colour stays
    }
    for (uint32_t k = 0; k < WALK && node != 0; ++k, ++n) {
        uint16_t state = NODE_FADING;
        uint64_t texture = 0;
        uint32_t variant = 1;
        if (palette < PALETTES && node_read(node + NODE_STATE, &state) && state < NODE_FADING &&
            node_read(node + NODE_TEXTURE, &texture) && texture != 0 && node_read(node + NODE_VARIANT, &variant) &&
            variant == 0) {
            write_palette(node, texture, palette);
        }
        if (!node_read(node + NODE_NEXT, &node)) {
            break;
        }
    }
    return n;
}

}

bool arena_low(uint64_t base, uint64_t size)
{
    return base != 0 && size != 0 && base <= ARENA_CEILING && size <= ARENA_CEILING - base;
}

bool on_list(uint64_t head, uint64_t cur)
{
    uint64_t node = head;
    for (uint32_t k = 0; k < WALK && node != 0 && cur != 0; ++k) {
        if (node == cur) {
            return true;
        }
        if (!node_read(node + NODE_NEXT, &node)) {
            return false;
        }
    }
    return false;
}

bool save_fields(uint64_t ui, ui_fields* out)
{
    *out = ui_fields{};
    return node_read(ui + UI_CIRCLE_NODE, &out->cur) && node_read(ui + UI_LIST, &out->list) &&
           node_read(ui + UI_ARENA, &out->arena) && node_read(ui + UI_REQUEST, &out->request);
}

bool load_fields(uint64_t ui, const ui_fields& f)
{
    // All four, even after a failed one: the caller's restore puts a partial swap back.
    const bool a = put<uint64_t>(ui + UI_CIRCLE_NODE, f.cur);
    const bool b = put<uint64_t>(ui + UI_LIST, f.list);
    const bool c = put<uint64_t>(ui + UI_ARENA, f.arena);
    const bool d = put<uint32_t>(ui + UI_REQUEST, f.request);
    return a && b && c && d;
}

bool ready()
{
    const int32_t forced = g_force_ready;
    if (forced >= 0) {
        return forced != 0;
    }
    return __atomic_load_n(&g_arena, __ATOMIC_ACQUIRE) != 0 && armed_row();
}

void publish(uint32_t seat, uint32_t handle, uint8_t palette)
{
    if (seat < SEATS) {
        __atomic_store_n(&g_seat_want[seat], uint64_t{handle} | (uint64_t{palette} << 32), __ATOMIC_RELEASE);
    }
}

void tick_body(uint32_t epoch, uint64_t ui, bool wanted)
{
    if (!ready() || ui == 0) {
        return;
    }
    uint64_t tex = 0;
    node_read(ui + UI_TEXTURE, &tex);
    // A changed or cleared entry may be freed, and every seat's nodes hold it at +0xD00.
    bool lists = false;
    for (const seat_list& sl : g_seats) {
        lists = lists || sl.list != 0;
    }
    // Lists built before the entry existed hold nodes the draw skips.
    if (g_formatted == 0 || epoch != g_epoch || ui != g_ui || (g_tex != 0 && tex != g_tex) ||
        (g_tex == 0 && tex != 0 && lists)) {
        hard_reset(ui, epoch);
    }
    if ((tick_mask() & TICK_CIRCLES) == 0) {
        return;
    }
    const game_fns v = live_fns();
    for (uint32_t s = 0; s < SEATS; ++s) {
        seat_list& sl = g_seats[s];
        const uint64_t want = __atomic_load_n(&g_seat_want[s], __ATOMIC_ACQUIRE);
        const uint32_t h = wanted ? static_cast<uint32_t>(want) : 0u;
        const uint8_t palette = static_cast<uint8_t>(want >> 32);
        const bool valid = h != 0 && v.lookup(h) != 0 && v.targetable(h) != 0 && v.is_party(h) == 0;
        if (valid) {
            uint32_t shown = 0;
            uint16_t state = NODE_FADING;
            const bool live = sl.cur != 0 && node_read(sl.cur + NODE_HANDLE, &shown) &&
                              node_read(sl.cur + NODE_STATE, &state) && shown == h && state < NODE_FADING;
            if (!live || sl.retry != 0) {
                request_on(ui, sl, h);
            }
        } else if (sl.cur != 0) {
            fns().retire(sl.list);
            sl.cur = 0;
        }
        update_and_reap(ui, sl);
        g_view.nodes[s] = paint(sl, palette);
    }
    node_read(ui + UI_TEXTURE, &tex);
    if (tex != 0) {
        g_tex = tex;
    }
}

// MC-08: main loop 3D UI segment, right after the stock circle list draw.
int32_t draw_hook(patch::ctx*, uint32_t epoch)
{
    ++g_view.hook_calls;
    const uint64_t ui = ui_manager();
    uint64_t tex = 0;
    if (!ready() || !patch::subsystem_live(ILC_SUBSYS_TARGETS_CARDS) || ui == 0 || ui != g_ui || epoch != g_epoch ||
        !node_read(ui + UI_TEXTURE, &tex) || tex == 0 || tex != g_tex) {
        return patch::RUN_ORIGINAL;
    }
    bool drew = false;
    for (seat_list& sl : g_seats) {
        uint64_t node_tex = 0;
        if (sl.list != 0 && node_read(sl.list + NODE_TEXTURE, &node_tex) && node_tex == g_tex) {
            fns().draw(sl.list);
            drew = true;
        }
    }
    g_view.draws += drew ? 1 : 0;
    return patch::RUN_ORIGINAL;
}

// A 64 KiB region at an explicit address below 4 GiB; none: the feature is off.
uint64_t allocate_low()
{
    constexpr uint64_t GRANULE = 0x10000;   // NOTADDR: the allocation granularity
    for (uint64_t at = ARENA_FLOOR; at + ARENA_REGION <= ARENA_CEILING; at += GRANULE) {
        MEMORY_BASIC_INFORMATION info;
        if (VirtualQuery(reinterpret_cast<void*>(at), &info, sizeof(info)) != sizeof(info)) {
            break;
        }
        if (info.State != MEM_FREE) {
            const uint64_t next = reinterpret_cast<uint64_t>(info.BaseAddress) + info.RegionSize;
            at = ((next + GRANULE - 1) & ~(GRANULE - 1)) - GRANULE;
            continue;
        }
        void* p = VirtualAlloc(reinterpret_cast<void*>(at), ARENA_REGION, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        const uint64_t base = reinterpret_cast<uint64_t>(p);
        if (p != nullptr && arena_low(base, ARENA_REGION)) {
            return base;
        }
        if (p != nullptr) {
            VirtualFree(p, 0, MEM_RELEASE);
        }
    }
    return 0;
}

bool attach_draw()
{
    const uint32_t row = static_cast<uint32_t>(ROW_MC);
    if (!patch::set_handler(row, draw_hook) || !patch::set_site_armed(row, true)) {
        patch::set_site_armed(row, false);
        return false;
    }
    return true;
}

multi_view status()
{
    multi_view v = g_view;
    v.arena = __atomic_load_n(&g_arena, __ATOMIC_ACQUIRE);
    v.ready = ready() ? 1 : 0;
    v.circles_off = g_site == circles::SITE_VISION || g_site == circles::SITE_OURS ? 1 : 0;
    return v;
}

void test_set_fns(const list_fns* f) { g_fns = f; }
void test_set_arena(uint64_t arena) { __atomic_store_n(&g_arena, arena, __ATOMIC_RELEASE); }
void test_force_ready(int32_t r) { g_force_ready = r; }
void test_force_tick_mask(int32_t m) { g_force_mask = m; }
void test_seat_want(uint32_t seat, uint32_t handle, uint8_t palette) { publish(seat, handle, palette); }
void test_seat(uint32_t seat, seat_list* out) { *out = seat < SEATS ? g_seats[seat] : seat_list{}; }
void test_tick(uint32_t epoch) { tick_body(epoch, ui_manager(), true); }
int32_t test_draw_hook(uint32_t epoch) { return draw_hook(nullptr, epoch); }
void test_reset()
{
    memset(g_seats, 0, sizeof(g_seats));
    for (uint32_t s = 0; s < SEATS; ++s) {
        g_seat_want[s] = 0;
    }
    g_view = multi_view{};
    g_ui = 0;
    g_tex = 0;
    g_epoch = 0;
    g_formatted = 0;
    g_force_ready = -1;
    g_force_mask = -1;
    g_fns = nullptr;
}

}

}
