// Ivalice Legacy co-op module, host tests only: the status icon sets (ILCT_Ic*, overlay/icons.h): the ILSI v1 reader and
// its refusals, the texture layout, the resample, the cell picked for a box, the vanilla read from a synthetic image,
// and the module's chain (choice, published sets, texture failures).
#include "ilc/bridge_defaults.h"
#include "overlay/icons.h"
#include "session/reader.h"

using namespace ilc;
using namespace ilc::overlay;

namespace {

icons::set g_test_sets[icons::SET_COUNT];
uint8_t g_test_pixels[16];   // never sampled by the host tests

}  // namespace

extern "C" {

uint32_t ILCT_IcHeader(const uint8_t* file, uint32_t n, uint32_t* levels, uint16_t* px8, uint32_t* raw_size)
{
    icons::ilsi_info info{};
    const uint32_t r = icons::ilsi_header(file, n, &info);
    *levels = info.levels;
    for (uint32_t k = 0; k < icons::LEVELS_MAX; ++k) {
        px8[k] = info.px[k];
    }
    *raw_size = info.raw_size;
    return r;
}

uint32_t ILCT_IcDecode(const uint8_t* file, uint32_t n, uint8_t* raw, uint32_t cap, uint8_t* digest)
{
    icons::ilsi_info info{};
    return icons::ilsi_decode(file, n, raw, cap, &info, digest);
}

uint32_t ILCT_IcLayout(const uint16_t* px, uint32_t levels, uint32_t* w, uint32_t* h, uint16_t* y8)
{
    icons::set s{};
    const bool ok = icons::layout(px, levels, &s);
    *w = s.w;
    *h = s.h;
    for (uint32_t k = 0; k < icons::LEVELS_MAX; ++k) {
        y8[k] = s.y[k];
    }
    return ok ? 1u : 0u;
}

void ILCT_IcPackLevel(const uint8_t* level, uint32_t px, uint32_t index, const uint16_t* px_all, uint32_t levels,
                      uint8_t* tex)
{
    icons::set s{};
    if (icons::layout(px_all, levels, &s)) {
        icons::pack_level(level, px, index, s, tex);
    }
}

void ILCT_IcDownsample(const uint8_t* src, uint32_t sp, uint8_t* dst, uint32_t dp)
{
    icons::downsample(src, sp, dst, dp);
}

uint32_t ILCT_IcReadVanilla(uintptr_t image_base, uint8_t* cells, uint32_t* have)
{
    session::game_reader r(image_base);
    return icons::read_vanilla(r, cells, have);
}

// A test set (no pixels) with these levels and art bits, published as `id`.
uint32_t ILCT_IcPublish(uint32_t id, const uint16_t* px, uint32_t levels, uint32_t have)
{
    if (id == 0 || id >= icons::SET_COUNT) {
        return 0;
    }
    icons::set& s = g_test_sets[id];
    s = icons::set{};
    if (!icons::layout(px, levels, &s)) {
        return 0;
    }
    s.have = have;
    s.rgba = g_test_pixels;
    icons::test_publish(id, &s);
    return 1;
}

uint32_t ILCT_IcCellUv(uint32_t id, uint32_t status, float box_px, float* uv)
{
    const icons::set* s = icons::get(id);
    return s != nullptr && icons::cell_uv(*s, status, box_px, uv) ? 1u : 0u;
}

void ILCT_IcConfigure(uint32_t choice)
{
    ilc_settings s = default_settings();
    s.hud_status_icons = static_cast<uint8_t>(choice);
    icons::configure_from_settings(s);
}

uint32_t ILCT_IcDefaultChoice(void) { return default_settings().hud_status_icons; }
void ILCT_IcAttach(const wchar_t* x64_dir, uintptr_t image_base) { icons::attach(x64_dir, image_base); }
void ILCT_IcStep(uint64_t now) { icons::step(now); }
uint32_t ILCT_IcActive(void) { return icons::active(); }
uint32_t ILCT_IcChoice(void) { return icons::choice(); }
void ILCT_IcReset(void) { icons::test_reset(); }
void ILCT_IcTextureFailed(uint32_t id) { icons::note_texture_failed(id); }
uint32_t ILCT_IcLastRefusal(uint32_t id) { return icons::test_last_refusal(id); }

// What step() published for a set: 1 and its layout, art bits and digest, or 0.
uint32_t ILCT_IcSetInfo(uint32_t id, uint32_t* w, uint32_t* h, uint32_t* levels, uint32_t* have, uint8_t* digest,
                        const uint8_t** rgba)
{
    const icons::set* s = icons::get(id);
    if (s == nullptr) {
        return 0;
    }
    *w = s->w;
    *h = s->h;
    *levels = s->levels;
    *have = s->have;
    for (uint32_t k = 0; k < 32; ++k) {
        digest[k] = s->digest[k];
    }
    *rgba = s->rgba;
    return 1;
}

}  // extern "C"
