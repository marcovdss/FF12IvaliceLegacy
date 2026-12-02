// Host tests only: the main menu's anti-aliasing.
#include <string.h>

#include "ilc/bridge_defaults.h"
#include "overlay/menu_aa.h"
#include "runtime/guard.h"

using namespace ilc;
namespace aa = ilc::overlay::menu_aa;

namespace {
uint32_t g_enqueued = 0;
void s_enqueue() { ++g_enqueued; }
}

extern "C" {

uint32_t ILCT_AaSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(aa::gates), sizeof(aa::counters), sizeof(aa::status_view)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}
void ILCT_AaReset(void)
{
    aa::test_reset();
    aa::test_set_enqueue(s_enqueue);
    g_enqueued = 0;
}
void ILCT_AaBase(uint64_t base) { aa::test_set_base(static_cast<uintptr_t>(base)); }
void ILCT_AaForce(int32_t pins, int32_t gates)
{
    aa::test_force_pins(pins);
    aa::test_force_gates(gates);
}
// 0xFFFF: the defaults unchanged. Returns choice().
uint32_t ILCT_AaConfigure(uint32_t v)
{
    ilc_settings s = default_settings();
    if (v != 0xFFFF) {
        s.menu_aa = static_cast<uint8_t>(v);
    }
    aa::configure_from_settings(s);
    return aa::choice();
}
// Returns the enqueues so far.
uint32_t ILCT_AaAfter(void)
{
    guard::attach();
    aa::after_copies();
    return g_enqueued;
}
void ILCT_AaMenuClosed(void) { aa::menu_closed(); }
void ILCT_AaStep(uint64_t now)
{
    guard::attach();
    aa::step(now);
}
void ILCT_AaGates(aa::gates* out)
{
    guard::attach();
    *out = aa::test_read_gates();
}
uint32_t ILCT_AaAllow(const aa::gates* g) { return aa::gates_allow(*g) ? 1u : 0u; }
void ILCT_AaStats(aa::counters* out) { memcpy(out, const_cast<aa::counters*>(aa::stats()), sizeof(*out)); }
void ILCT_AaStatus(aa::status_view* out) { *out = aa::status(); }

}  // extern "C"
