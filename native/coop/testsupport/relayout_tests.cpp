// Host tests only: native HUD relayout, target-circle switch, hud::native and the target circle.
#include <string.h>

#include "hud/circles.h"
#include "hud/native.h"
#include "hud/relayout.h"
#include "hud/target_circle.h"
#include "runtime/tick.h"

using namespace ilc;

extern "C" {

uint32_t ILCT_RelayoutSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t sizes[] = {sizeof(hud::relayout::counters), sizeof(hud::relayout::status_view),
                              sizeof(hud::circles::counters), sizeof(hud::circles::status_view),
                              sizeof(hud::native::counters), sizeof(hud::native::status_view)};
    const uint32_t n = sizeof(sizes) / sizeof(sizes[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = sizes[k];
    }
    return n;
}

void ILCT_RelayoutReset(void) { hud::relayout::test_reset(); }
void ILCT_RelayoutSetSlot(uint64_t va) { hud::relayout::test_set_slot(va); }
uint32_t ILCT_RelayoutEnsure(uint64_t now_ms) { return hud::relayout::ensure_reduced(now_ms); }
int32_t ILCT_RelayoutRestore(void) { return hud::relayout::restore(); }
int32_t ILCT_RelayoutRestoreWaiting(uint32_t wait_ms) { return hud::relayout::restore_waiting(wait_ms); }
int32_t ILCT_RelayoutOwned(void) { return hud::relayout::owned() ? 1 : 0; }
int32_t ILCT_RelayoutHold(int32_t hold) { return hud::relayout::test_hold(hold != 0) ? 1 : 0; }
void ILCT_RelayoutStatus(hud::relayout::status_view* out) { *out = hud::relayout::status(); }
void ILCT_RelayoutStats(hud::relayout::counters* out)
{
    memcpy(out, const_cast<const hud::relayout::counters*>(hud::relayout::stats()), sizeof(*out));
}

void ILCT_CirclesReset(void) { hud::circles::test_reset(); }
void ILCT_CirclesSetSite(uint64_t va) { hud::circles::test_set_site(va); }
void ILCT_CirclesFailCas(int32_t fail) { hud::circles::test_fail_cas(fail != 0); }
uint32_t ILCT_CirclesClassify(const uint8_t* window) { return hud::circles::classify(window); }
uint32_t ILCT_CirclesEnsure(void) { return hud::circles::ensure_off(); }
int32_t ILCT_CirclesRestore(void) { return hud::circles::restore(); }
int32_t ILCT_CirclesOwned(void) { return hud::circles::owned() ? 1 : 0; }
void ILCT_CirclesStatus(hud::circles::status_view* out) { *out = hud::circles::status(); }
void ILCT_CirclesStats(hud::circles::counters* out)
{
    memcpy(out, const_cast<const hud::circles::counters*>(hud::circles::stats()), sizeof(*out));
}

void ILCT_HudNativeReset(void) { hud::native::test_reset(); }
int32_t ILCT_HudNativeAttach(void) { return hud::native::attach() ? 1 : 0; }
void ILCT_HudNativeSetAttached(int32_t on) { hud::native::test_set_attached(on != 0); }
void ILCT_HudNativeForceLive(int32_t live) { hud::native::test_force_live(live); }
void ILCT_HudNativeSetEnabled(int32_t on) { hud::native::set_enabled(on != 0); }
int32_t ILCT_HudNativeWanted(void) { return hud::native::wanted() ? 1 : 0; }
int32_t ILCT_HudNativeRunJob(uint64_t now_ms) { return hud::native::test_run_job(now_ms); }
void ILCT_HudNativeTick(int32_t live) { hud::native::tick(live != 0); }

// The co-op thread stopped beating.
int32_t ILCT_TickRunStale(uint32_t epoch) { return tick::test_run_stale(epoch); }
void ILCT_HudNativeStep(uint64_t now_ms) { hud::native::step(now_ms); }
void ILCT_HudNativeRestoreAtExit(void) { hud::native::restore_at_exit(); }
void ILCT_HudNativeStatus(hud::native::status_view* out) { *out = hud::native::status(); }
void ILCT_HudNativeStats(hud::native::counters* out)
{
    memcpy(out, const_cast<const hud::native::counters*>(hud::native::stats()), sizeof(*out));
}


}  // extern "C"

// Every call to a game function double lands in a log of {function, handle, route, kind}.
namespace {
namespace tc = hud::target_circle;
enum tc_call : uint32_t { TC_REQUEST = 1, TC_RETIRE = 2, TC_CLEAR = 3 };
struct tc_entry {
    uint32_t fn;
    uint32_t handle;
    uint32_t route;
    uint32_t kind;
};
constexpr uint32_t TC_LOG = 64;
constexpr uint32_t TC_HANDLES = 16;
tc_entry g_tc_log[TC_LOG];
uint32_t g_tc_count = 0;
struct tc_actor {
    uint32_t handle;
    int32_t targetable;
    int32_t party;
    int32_t category;
};
tc_actor g_tc_actors[TC_HANDLES];
constexpr uint64_t TC_ENTRY_TAG = 0x5A00000000ull;   // NOTADDR: a fake entry pointer carries the handle

void tc_note(uint32_t fn, uint32_t handle, uint32_t route, uint32_t kind)
{
    if (g_tc_count < TC_LOG) {
        g_tc_log[g_tc_count] = {fn, handle, route, kind};
    }
    ++g_tc_count;
}
const tc_actor* tc_find(uint32_t handle)
{
    for (const tc_actor& a : g_tc_actors) {
        if (a.handle == handle && handle != 0) {
            return &a;
        }
    }
    return nullptr;
}
// The request writes the handle (+0x10F6C) and a current node (+0x10EF0) showing it (+0xD2C, state +0xD54 = 0).
alignas(16) uint8_t g_tc_ui[0x11000];
alignas(16) uint8_t g_tc_node[2][0xE00];   // ours, the stock request's
void tc_ui_put(uint32_t offset, const void* v, uint32_t n) { memcpy(g_tc_ui + offset, v, n); }
void tc_point(uint32_t which, uint32_t handle)
{
    uint8_t* n = g_tc_node[which];
    const uint16_t state = 0;
    memcpy(n + tc::NODE_HANDLE, &handle, 4);
    memcpy(n + tc::NODE_STATE, &state, 2);
    const uint64_t node = reinterpret_cast<uint64_t>(n);
    tc_ui_put(tc::UI_CIRCLE_HANDLE, &handle, 4);
    tc_ui_put(tc::UI_CIRCLE_NODE, &node, 8);
}
void tc_request(uint32_t handle, uint32_t route, uint32_t kind)
{
    tc_note(TC_REQUEST, handle, route, kind);
    tc_point(0, handle);
}
void tc_retire()
{
    tc_note(TC_RETIRE, 0, 0, 0);
    const uint64_t none = 0;
    tc_ui_put(tc::UI_CIRCLE_NODE, &none, 8);
}
void tc_clear()
{
    tc_note(TC_CLEAR, 0, 0, 0);
    const uint64_t none = 0;
    tc_ui_put(tc::UI_CIRCLE_NODE, &none, 8);
}
int32_t tc_targetable(uint32_t handle)
{
    const tc_actor* a = tc_find(handle);
    return a != nullptr ? a->targetable : 1;   // 0x273710 answers 1 for a handle that is no battle unit
}
int32_t tc_is_party(uint32_t handle)
{
    const tc_actor* a = tc_find(handle);
    return a != nullptr ? a->party : 0;
}
uint64_t tc_lookup(uint32_t handle) { return tc_find(handle) != nullptr ? TC_ENTRY_TAG | handle : 0; }
int32_t tc_category(uint64_t entry)
{
    if (entry == 0) {
        return 0;
    }
    const tc_actor* a = tc_find(static_cast<uint32_t>(entry));
    return a != nullptr ? a->category : 0;
}
const tc::game_fns g_tc_fns = {tc_request, tc_retire, tc_clear, tc_targetable, tc_is_party, tc_lookup, tc_category};
}

extern "C" {

uint32_t ILCT_TcSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t sizes[] = {sizeof(tc::seat_pick), sizeof(tc::status_view), sizeof(tc::counters), sizeof(tc_entry)};
    const uint32_t n = sizeof(sizes) / sizeof(sizes[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = sizes[k];
    }
    return n;
}
void ILCT_TcReset(void)
{
    tc::test_reset();
    memset(g_tc_log, 0, sizeof(g_tc_log));
    memset(g_tc_actors, 0, sizeof(g_tc_actors));
    memset(g_tc_ui, 0, sizeof(g_tc_ui));
    g_tc_count = 0;
}
void ILCT_TcUseDoubles(int32_t on) { tc::test_set_fns(on != 0 ? &g_tc_fns : nullptr); }
int32_t ILCT_TcActor(uint32_t slot, uint32_t handle, int32_t targetable, int32_t party, int32_t category)
{
    if (slot >= TC_HANDLES) {
        return 0;
    }
    g_tc_actors[slot] = {handle, targetable, party, category};
    return 1;
}
uint32_t ILCT_TcLog(tc_entry* out, uint32_t cap)
{
    for (uint32_t k = 0; k < g_tc_count && k < cap && k < TC_LOG; ++k) {
        out[k] = g_tc_log[k];
    }
    return g_tc_count;
}
void ILCT_TcClearLog(void) { g_tc_count = 0; }
uint32_t ILCT_TcChoose(const tc::seat_pick* picks, uint32_t count, uint32_t* seat_out)
{
    return tc::choose(picks, count, seat_out);
}
uint32_t ILCT_TcKindFor(int32_t party, int32_t category) { return tc::kind_for(party, category); }
int32_t ILCT_TcFoeType(uint32_t type) { return tc::foe_type(static_cast<uint8_t>(type)) ? 1 : 0; }
uint64_t ILCT_TcTrack(uint32_t seat, uint32_t hovered, uint64_t now_ms) { return tc::test_track(seat, hovered, now_ms); }
void ILCT_TcSetAttached(int32_t on) { tc::test_set_attached(on != 0); }
void ILCT_TcForceLive(int32_t live) { tc::test_force_live(live); }
void ILCT_TcForceP1Owned(int32_t owned) { tc::test_force_p1_owned(owned); }
uint32_t ILCT_TcTintDecide(const tc::tint_in* in) { return tc::tint_decide(*in); }
uint32_t ILCT_TcStockPalette(uint32_t kind) { return tc::stock_palette(static_cast<uint16_t>(kind)); }
uint64_t ILCT_TcTex0(uint64_t clut, uint32_t palette) { return tc::tex0_of(clut, palette); }
void ILCT_TcSetTintOk(int32_t ok) { tc::test_set_tint_ok(ok); }
void ILCT_TcSetWant(uint32_t handle, uint32_t palette) { tc::test_set_want(handle, static_cast<uint8_t>(palette)); }
uint64_t ILCT_TcTinted(void) { return tc::test_tinted(); }
void ILCT_TcTint(uint64_t ui) { tc::test_tint(ui); }
void ILCT_TcStaleTick(void) { tc::stale_tick(); }
uint32_t ILCT_TcPins(uint64_t* va, uint32_t* length, uint32_t cap) { return tc::test_pins(va, length, cap); }
int32_t ILCT_TcTintPinned(uint64_t base) { return tc::test_tint_pinned(static_cast<uintptr_t>(base)) ? 1 : 0; }
uint64_t ILCT_TcUiBuffer(void) { return reinterpret_cast<uint64_t>(g_tc_ui); }
// P1's target list.
void ILCT_TcStockRequest(uint32_t handle) { tc_point(1, handle); }
// 3 and up = fading out.
void ILCT_TcNodeState(uint32_t state)
{
    uint64_t node = 0;
    memcpy(&node, g_tc_ui + tc::UI_CIRCLE_NODE, 8);
    if (node != 0) {
        const uint16_t s = static_cast<uint16_t>(state);
        memcpy(reinterpret_cast<uint8_t*>(node) + tc::NODE_STATE, &s, 2);
    }
}
void ILCT_TcSetEnabled(int32_t on) { tc::set_enabled(on != 0); }
int32_t ILCT_TcEnabledNow(void) { return tc::enabled() ? 1 : 0; }
void ILCT_TcSetWanted(uint32_t handle) { tc::test_set_wanted(handle); }
void ILCT_TcSetUi(uint64_t ui) { tc::test_set_ui(ui); }
int32_t ILCT_TcPinned(uint64_t base) { return tc::test_pinned(static_cast<uintptr_t>(base)) ? 1 : 0; }
int32_t ILCT_TcRunJob(uint64_t ui, uint32_t handle, uint32_t epoch) { return tc::run_job(ui, handle, epoch); }
void ILCT_TcTick(int32_t live, uint32_t epoch) { tc::tick(live != 0, epoch); }
void ILCT_TcStop(void) { tc::stop(); }
void ILCT_TcStep(uint64_t now_ms) { tc::step(now_ms); }
int32_t ILCT_TcAttach(uint64_t base) { return tc::attach(static_cast<uintptr_t>(base)) ? 1 : 0; }
void ILCT_TcStatus(tc::status_view* out) { *out = tc::status(); }
void ILCT_TcStats(tc::counters* out)
{
    memcpy(out, const_cast<const tc::counters*>(tc::stats()), sizeof(*out));
}

}  // extern "C"

// Per-seat circles: list function doubles over real buffers.
namespace {
namespace mc = hud::target_circle::multi;
enum mc_call : uint32_t { MC_REQUEST = 1, MC_UPDATE = 2, MC_REAP = 3, MC_RETIRE = 4, MC_DRAW = 5, MC_FORMAT = 6 };
struct mc_entry {
    uint32_t fn;
    uint32_t handle;
    uint64_t head;       // request: the list field at the call
    uint64_t arena;      // [ui+0x10FC0] at the call
};
constexpr uint32_t MC_LOG = 64;
mc_entry g_mc_log[MC_LOG];
uint32_t g_mc_count = 0;
alignas(16) uint8_t g_mc_nodes[8][0xE00];
uint32_t g_mc_next = 0;
uint32_t g_mc_retry = 0;
uint32_t g_mc_no_tex = 0;
uint64_t g_mc_tex = 0x7E57;

template <typename T>
T mc_get(uint64_t at)
{
    T v;
    memcpy(&v, reinterpret_cast<const void*>(at), sizeof(v));
    return v;
}
template <typename T>
void mc_set(uint64_t at, T v)
{
    memcpy(reinterpret_cast<void*>(at), &v, sizeof(v));
}
void mc_note(uint32_t fn, uint32_t handle, uint64_t head, uint64_t arena)
{
    if (g_mc_count < MC_LOG) {
        g_mc_log[g_mc_count] = {fn, handle, head, arena};
    }
    ++g_mc_count;
}
uint64_t mc_ui() { return reinterpret_cast<uint64_t>(g_tc_ui); }

// 0x2917E0: same handle no-op, live retarget, else a new node at the tail.
void mc_request(uint64_t ui, uint32_t handle, uint32_t, int32_t)
{
    mc_note(MC_REQUEST, handle, mc_get<uint64_t>(ui + mc::UI_LIST), mc_get<uint64_t>(ui + mc::UI_ARENA));
    mc_set<uint32_t>(ui + mc::UI_REQUEST, mc_get<uint32_t>(ui + mc::UI_REQUEST) & ~mc::REQUEST_RETRY);
    const uint64_t cur = mc_get<uint64_t>(ui + tc::UI_CIRCLE_NODE);
    if (cur != 0 && mc_get<uint16_t>(cur + tc::NODE_STATE) < tc::NODE_FADING) {
        mc_set<uint32_t>(cur + tc::NODE_HANDLE, handle);
        return;
    }
    if (g_mc_retry != 0 || g_mc_next >= 8) {
        mc_set<uint32_t>(ui + mc::UI_REQUEST, mc_get<uint32_t>(ui + mc::UI_REQUEST) | mc::REQUEST_RETRY);
        return;
    }
    uint8_t* n = g_mc_nodes[g_mc_next++];
    memset(n, 0, 0xE00);
    const uint64_t node = reinterpret_cast<uint64_t>(n);
    mc_set<uint32_t>(node + tc::NODE_HANDLE, handle);
    mc_set<uint16_t>(node + tc::NODE_STATE, 1);
    mc_set<uint64_t>(node + tc::NODE_TEXTURE, reinterpret_cast<uint64_t>(&g_mc_tex) - tc::TEXTURE_CLUT);
    uint64_t head = mc_get<uint64_t>(ui + mc::UI_LIST);
    if (head == 0) {
        mc_set<uint64_t>(ui + mc::UI_LIST, node);
    } else {
        while (mc_get<uint64_t>(head + mc::NODE_NEXT) != 0) {
            head = mc_get<uint64_t>(head + mc::NODE_NEXT);
        }
        mc_set<uint64_t>(head + mc::NODE_NEXT, node);
    }
    mc_set<uint64_t>(ui + tc::UI_CIRCLE_NODE, node);
    if (g_mc_no_tex == 0) {
        mc_set<uint64_t>(ui + mc::UI_TEXTURE, reinterpret_cast<uint64_t>(&g_mc_tex) - tc::TEXTURE_CLUT);
    }
}
void mc_update(uint64_t head) { mc_note(MC_UPDATE, 0, head, 0); }
uint64_t mc_reap(uint64_t head)
{
    mc_note(MC_REAP, 0, head, mc_get<uint64_t>(mc_ui() + mc::UI_ARENA));
    uint64_t first = 0;
    uint64_t prev = 0;
    for (uint64_t node = head; node != 0;) {
        const uint64_t next = mc_get<uint64_t>(node + mc::NODE_NEXT);
        if (mc_get<uint16_t>(node + tc::NODE_STATE) == 5) {
            mc_set<uint16_t>(node + tc::NODE_STATE, 0);
            mc_set<uint64_t>(node + mc::NODE_NEXT, 0);
            if (prev != 0) {
                mc_set<uint64_t>(prev + mc::NODE_NEXT, next);
            }
        } else {
            first = first != 0 ? first : node;
            prev = node;
        }
        node = next;
    }
    return first;
}
void mc_retire(uint64_t head)
{
    mc_note(MC_RETIRE, 0, head, 0);
    for (uint64_t node = head; node != 0; node = mc_get<uint64_t>(node + mc::NODE_NEXT)) {
        mc_set<uint16_t>(node + tc::NODE_STATE, 4);
    }
}
void mc_draw(uint64_t head) { mc_note(MC_DRAW, 0, head, 0); }
void mc_format(uint64_t arena, uint32_t size) { mc_note(MC_FORMAT, size, 0, arena); }
const mc::list_fns g_mc_fns = {mc_request, mc_update, mc_reap, mc_retire, mc_draw, mc_format};
}

extern "C" {
void ILCT_McUseDoubles(int32_t on)
{
    mc::test_set_fns(on != 0 ? &g_mc_fns : nullptr);
    g_mc_count = 0;
    g_mc_next = 0;
    g_mc_retry = 0;
    g_mc_no_tex = 0;
    memset(g_mc_nodes, 0, sizeof(g_mc_nodes));
}
void ILCT_McSetArena(uint64_t arena) { mc::test_set_arena(arena); }
void ILCT_McForceReady(int32_t r) { mc::test_force_ready(r); }
void ILCT_McForceMask(int32_t m) { mc::test_force_tick_mask(m); }
void ILCT_McWant(uint32_t seat, uint32_t handle, uint32_t palette) { mc::test_seat_want(seat, handle, static_cast<uint8_t>(palette)); }
void ILCT_McSeat(uint32_t seat, mc::seat_list* out) { mc::test_seat(seat, out); }
void ILCT_McTick(uint32_t epoch) { mc::test_tick(epoch); }
int32_t ILCT_McDraw(uint32_t epoch) { return mc::test_draw_hook(epoch); }
uint32_t ILCT_McLog(mc_entry* out, uint32_t cap)
{
    for (uint32_t k = 0; k < g_mc_count && k < cap && k < MC_LOG; ++k) {
        out[k] = g_mc_log[k];
    }
    const uint32_t n = g_mc_count;
    g_mc_count = 0;
    return n;
}
int32_t ILCT_McArenaLow(uint64_t base, uint64_t size) { return mc::arena_low(base, size) ? 1 : 0; }
void ILCT_McSetRetry(int32_t on) { g_mc_retry = on != 0 ? 1u : 0u; }
void ILCT_McSetNoTex(int32_t on) { g_mc_no_tex = on != 0 ? 1u : 0u; }
void ILCT_McStatus(mc::multi_view* out) { *out = mc::status(); }
uint64_t ILCT_McTexClut(void) { return g_mc_tex; }
uint64_t ILCT_McTexEntry(void) { return reinterpret_cast<uint64_t>(&g_mc_tex) - tc::TEXTURE_CLUT; }
}  // extern "C"
