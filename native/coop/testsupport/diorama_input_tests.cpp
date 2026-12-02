// Host tests only: the main menu's input.
#include <string.h>

#include "overlay/diorama_input.h"
#include "runtime/guard.h"

using namespace ilc;
using namespace ilc::overlay;
namespace di = ilc::overlay::diorama_input;

namespace {

// Ids are di::call_id.
constexpr uint32_t LOG_CAP = 32;
uint32_t g_ids[LOG_CAP];
uint64_t g_a[LOG_CAP];
uint64_t g_b[LOG_CAP];
uint64_t g_c[LOG_CAP];
uint32_t g_n = 0;
int32_t g_notify_result = 0;
di::queue g_q = {};

void rec(uint32_t id, uint64_t a, uint64_t b, uint64_t c)
{
    if (g_n < LOG_CAP) {
        g_ids[g_n] = id;
        g_a[g_n] = a;
        g_b[g_n] = b;
        g_c[g_n] = c;
        ++g_n;
    }
}

int32_t s_notify(uint64_t w, uint64_t e, uint64_t v)
{
    rec(di::CALL_NOTIFY, w, e, v);
    return e == di::facts::EV_CONFIRM ? g_notify_result : 0;
}
void s_row(int32_t r) { rec(di::CALL_PANEL_ROW, static_cast<uint64_t>(static_cast<int64_t>(r)), 0, 0); }
void s_mode(int32_t m, int32_t r)
{
    rec(di::CALL_PANEL_MODE, static_cast<uint64_t>(static_cast<int64_t>(m)), static_cast<uint64_t>(static_cast<int64_t>(r)), 0);
}
void s_toggle(uint64_t p, uint64_t r) { rec(di::CALL_TOGGLE, p, r, 0); }
void s_memory(int32_t m, int32_t k, int32_t v)
{
    rec(di::CALL_MEMORY, static_cast<uint64_t>(m), static_cast<uint64_t>(k), static_cast<uint64_t>(static_cast<int64_t>(v)));
}
int32_t s_sound(uint32_t id)
{
    rec(di::CALL_SOUND, id, 0, 0);
    return 0;
}

const di::test_calls STUBS = {s_notify, s_row, s_mode, s_toggle, s_memory, s_sound};

}

extern "C" {

uint32_t ILCT_DinSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(di::ing_in), sizeof(di::hand_in), sizeof(di::view), sizeof(di::boxes),
                          sizeof(di::driver), sizeof(di::plan), sizeof(di::counters), sizeof(di::status_view),
                          sizeof(di::cursor_view), sizeof(di::pad_in), sizeof(di::hold_state),
                          sizeof(di::swap_order)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}

uint32_t ILCT_DinIngGate(const di::ing_in* in) { return di::ing_gate(*in); }
uint32_t ILCT_DinHandGate(const di::hand_in* in) { return di::hand_gate(*in); }
di::hold_state g_hold = {};
void ILCT_DinHoldReset(void) { g_hold = di::hold_state{}; }
uint32_t ILCT_DinCommands(const di::pad_in* in, uint64_t now, uint8_t* out) { return di::commands_of(*in, g_hold, now, out); }

void ILCT_DinQReset(void) { g_q = di::queue{}; }
int32_t ILCT_DinQPush(uint32_t cmd, uint64_t now) { return di::push(g_q, static_cast<uint8_t>(cmd), now) ? 1 : 0; }
uint32_t ILCT_DinQExpire(uint64_t now) { return di::expire(g_q, now); }
uint32_t ILCT_DinQFront(void) { return di::front(g_q); }
void ILCT_DinQPop(void) { di::pop(g_q); }
uint32_t ILCT_DinQCount(void) { return g_q.n; }

void ILCT_DinSync(di::driver* d, const di::view* v, const di::boxes* b) { di::sync(*d, *v, *b); }
void ILCT_DinPlan(di::driver* d, const di::view* v, const di::boxes* b, uint32_t cmd, uint64_t now, di::plan* out)
{
    di::plan_command(*d, *v, *b, static_cast<uint8_t>(cmd), now, out);
}
uint32_t ILCT_DinPage(const di::view* v) { return di::page_of(*v); }
int32_t ILCT_DinCloseOk(const di::view* v) { return di::close_ok(*v) ? 1 : 0; }
int32_t ILCT_DinEligible(const di::view* v, uint32_t row, uint32_t text)
{
    return di::eligible(*v, row, static_cast<uint16_t>(text)) ? 1 : 0;
}
void ILCT_DinBoxesOf(const diorama::party_record* p, di::boxes* out) { di::boxes_of(p, out); }
int32_t ILCT_DinToggleOk(const di::view* v, uint32_t row) { return di::toggle_ok(*v, row) ? 1 : 0; }
int32_t ILCT_DinToggleRefused(const di::view* v, uint32_t row) { return di::toggle_refused(*v, row) ? 1 : 0; }
int32_t ILCT_DinJoinFits(const di::view* v, uint32_t row) { return di::join_fits(*v, row) ? 1 : 0; }
int32_t ILCT_DinRowOf(const di::view* v, uint32_t member) { return di::row_of(*v, static_cast<uint16_t>(member)); }
int32_t ILCT_DinToggleRow(const di::view* v, uint32_t member) { return di::toggle_row(*v, static_cast<uint16_t>(member)); }
uint32_t ILCT_DinSwapOrder(const di::view* v, uint32_t a, uint32_t b, di::swap_order* out)
{
    return di::swap_order_of(*v, static_cast<uint16_t>(a), static_cast<uint16_t>(b), out);
}
void ILCT_DinPending(di::driver* d, const di::view* v, const di::boxes* b, uint64_t now, di::plan* out)
{
    di::plan_pending(*d, *v, *b, now, out);
}
void ILCT_DinPaused(di::driver* d) { di::paused(*d); }
int32_t ILCT_DinSeatLive(uint32_t frame, uint32_t actions) { return di::seat_live(frame, actions) ? 1 : 0; }

void ILCT_DinReset(void)
{
    di::test_reset();
    g_n = 0;
    g_notify_result = 0;
}
void ILCT_DinSetBase(uint64_t base) { di::test_set_base(static_cast<uintptr_t>(base)); }
// 1 = recorders, 0 = the game's; a confirm notify returns `confirm_result`.
void ILCT_DinUseStubs(int32_t on, int32_t confirm_result)
{
    g_notify_result = confirm_result;
    di::test_set_calls(on != 0 ? &STUBS : nullptr);
}
void ILCT_DinForceArmed(int32_t s) { di::test_force_armed(s); }
void ILCT_DinForceCoop(int32_t s) { di::test_force_coop(s); }
void ILCT_DinForceDrawing(int32_t s) { di::test_force_drawing(s); }
void ILCT_DinForcePad(int32_t s) { di::test_force_pad(s); }
void ILCT_DinPushInput(const di::pad_in* in) { di::test_push_input(*in); }
// 1 RESUME (*resume set), 0 RUN_ORIGINAL.
int32_t ILCT_DinIng(uint64_t* resume)
{
    guard::attach();
    patch::ctx c = {};
    const int32_t r = di::test_ing(&c);
    *resume = c.resume;
    return r == patch::RESUME ? 1 : 0;
}
int32_t ILCT_DinIngUnpaused(uint64_t* resume)
{
    guard::attach();
    patch::ctx c = {};
    const int32_t r = di::test_ing_unpaused(&c);
    *resume = c.resume;
    return r == patch::RESUME ? 1 : 0;
}
int32_t ILCT_DinHand(uint64_t rcx, uint64_t* resume)
{
    guard::attach();
    patch::ctx c = {};
    c.rcx = rcx;
    const int32_t r = di::test_hand(&c);
    *resume = c.resume;
    return r == patch::RESUME ? 1 : 0;
}
int32_t ILCT_DinView(di::view* out)
{
    guard::attach();
    return di::test_view(out) ? 1 : 0;
}
uint32_t ILCT_DinOursOf(uint64_t window, int32_t focus_rules)
{
    guard::attach();
    return di::test_ours_of(window, focus_rules != 0);
}
void ILCT_DinDriver(di::driver* out) { di::test_driver(out); }
// Cleared after the read.
uint32_t ILCT_DinCalls(uint32_t* ids, uint64_t* a, uint64_t* b, uint64_t* c, uint32_t cap)
{
    const uint32_t n = g_n < cap ? g_n : cap;
    memcpy(ids, g_ids, n * sizeof(uint32_t));
    memcpy(a, g_a, n * sizeof(uint64_t));
    memcpy(b, g_b, n * sizeof(uint64_t));
    memcpy(c, g_c, n * sizeof(uint64_t));
    g_n = 0;
    return n;
}
void ILCT_DinStats(di::counters* out)
{
    memcpy(out, const_cast<di::counters*>(di::stats()), sizeof(*out));
}
void ILCT_DinStatus(di::status_view* out) { *out = di::status(); }
int32_t ILCT_DinCursor(uint64_t now, di::cursor_view* out) { return di::cursor(now, out) ? 1 : 0; }
void ILCT_DinStep(uint64_t now) { di::step(now); }
uint64_t ILCT_DinNow(void) { return patch::now_ms(); }

}  // extern "C"
