// Ivalice Legacy co-op overlay: the status icon sets (see icons.h).
#include "overlay/icons.h"

#include "input/sha256.h"
#include "overlay/theme_internal.h"
#include "runtime/log.h"
#include "session/reader.h"

namespace ilc::overlay::icons {
namespace {

// ---- the vanilla read's facts (FFXII_TZA.exe 1.0.4.0, VAs at the pinned base 0x120000) --------------------------------
constexpr uintptr_t UI_ATLASES = 0x209AC30;      // VA: pointer to the UI texture table (world_marks.h UI_ATLASES)
constexpr uint32_t ATLAS_PARTYTOP = 0x360;       // the partytop_4_c entry (getter 0x35d470)
constexpr uint32_t ENTRY_PICTURE = 0x20;         // entry: the TIM2 picture header
constexpr uint32_t PIC_USERDATA = 0x30;          // "eXt\0", the sprite table
constexpr uint32_t PAGE_STATUS = 3;              // partytop_4_c page 3 sheet 0, cell = status bit
constexpr uint16_t PARTYTOP_W = 1024;
constexpr uint16_t PARTYTOP_H = 512;
constexpr uint32_t CLUT_BYTES = 256 * 4;
constexpr uint32_t PIC_HEADER = 0x18;            // the fixed part of a TIM2 picture header
constexpr char PARTYTOP_NAME[] = "partytop_4_c";

constexpr uint32_t CELL_BYTES = CELL_MAX * CELL_MAX * 4;

void copy(void* dst, const void* src, uint32_t n)
{
    uint8_t* d = static_cast<uint8_t*>(dst);
    const uint8_t* s = static_cast<const uint8_t*>(src);
    for (uint32_t k = 0; k < n; ++k) {
        d[k] = s[k];
    }
}

void zero(void* dst, uint32_t n)
{
    uint8_t* d = static_cast<uint8_t*>(dst);
    for (uint32_t k = 0; k < n; ++k) {
        d[k] = 0;
    }
}

uint16_t u16_at(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t u32_at(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
           static_cast<uint32_t>(p[3]) << 24;
}

uint32_t level_bytes(uint32_t px) { return ROWS * px * COLS * px * 4; }

// Statuses whose cell has no ink (a 6 x 6 blank, a cleared cell) are not drawn from the set: their token is.
uint32_t have_mask(const uint8_t* level, uint32_t px)
{
    uint32_t have = 0;
    const uint32_t pitch = COLS * px * 4;
    for (uint32_t id = 0; id < COUNT; ++id) {
        const uint32_t x0 = (id % COLS) * px;
        const uint32_t y0 = (id / COLS) * px;
        uint32_t ink = 0;
        for (uint32_t y = 0; y < px; ++y) {
            const uint8_t* row = level + (y0 + y) * pitch + x0 * 4;
            for (uint32_t x = 0; x < px; ++x) {
                ink += row[x * 4 + 3] >= 0x40 ? 1u : 0u;
            }
        }
        if (ink * 64 >= px * px) {   // at least 1/64 of the cell
            have |= 1u << id;
        }
    }
    return have;
}

// ---- module state ------------------------------------------------------------------------------------------------------
constexpr uint32_t PATH_MAX_W = 1024;
wchar_t g_path[PATH_MAX_W] = {};                 // the improved set's file (empty: none)
uintptr_t g_base = 0;
volatile uint32_t g_choice = ILC_STATUS_ICONS_IMPROVED;
const set* volatile g_sets[SET_COUNT] = {};
volatile uint32_t g_active = SET_NONE;
volatile uint32_t g_texture_failed = 0;          // bit per set id, set by the render thread
uint32_t g_texture_logged = 0;
uint32_t g_refusal[SET_COUNT] = {};              // the last refusal per set (co-op thread)
bool g_improved_tried = false;
uint64_t g_vanilla_next = 0;
uint8_t g_vanilla_seen[32] = {};                 // digest of the last good read not yet confirmed
bool g_vanilla_seen_ok = false;
uint32_t g_vanilla_logged = 0xFFFFFFFFu;         // the refusal last logged for vanilla
uint32_t g_active_logged = 0xFFFFFFFFu;
set g_set_storage[SET_COUNT] = {};

uintptr_t image_base() { return g_base != 0 ? g_base : static_cast<uintptr_t>(0x120000); }

void hex8(log::line& l, const uint8_t* d)
{
    static const char digits[] = "0123456789abcdef";
    char s[17];
    for (uint32_t k = 0; k < 8; ++k) {
        s[2 * k] = digits[d[k] >> 4];
        s[2 * k + 1] = digits[d[k] & 15];
    }
    s[16] = '\0';
    l.s(s);
}

const char* set_name(uint32_t id)
{
    switch (id) {
    case SET_VANILLA: return "vanilla";
    case SET_IMPROVED: return "improved vanilla";
    default: return "theme icons and letter tokens";
    }
}

// A finished texture block from levels of `raw` (the ILSI layout: level after level), into a new buffer.
const set* publish_levels(uint32_t id, const uint8_t* raw, const uint16_t* px, uint32_t levels, const uint8_t digest[32],
                          uint32_t* why)
{
    set& s = g_set_storage[id];
    zero(&s, sizeof(s));
    if (!layout(px, levels, &s)) {
        *why = BAD_LEVELS;
        return nullptr;
    }
    uint8_t* tex = static_cast<uint8_t*>(theme::alloc(static_cast<uint64_t>(s.w) * s.h * 4));
    if (tex == nullptr) {
        *why = NO_MEMORY;
        return nullptr;
    }
    uint32_t at = 0;
    for (uint32_t k = 0; k < levels; ++k) {
        pack_level(raw + at, px[k], k, s, tex);
        at += level_bytes(px[k]);
    }
    s.have = have_mask(raw, px[0]);
    copy(s.digest, digest, 32);
    s.rgba = tex;
    *why = OK;
    return &s;
}

void load_improved()
{
    g_improved_tried = true;
    uint32_t why = NO_FILE;
    if (g_path[0] != L'\0') {
        uint8_t* file = nullptr;
        uint32_t n = 0;
        const uint32_t r = theme::read_file(g_path, FILE_MAX, &file, &n);
        why = r == theme::OK ? OK : (r == theme::NO_FILE ? NO_FILE : (r == theme::TOO_LARGE ? TOO_LARGE : READ_FAILED));
        if (why == OK) {
            ilsi_info info{};
            why = ilsi_header(file, n, &info);
            uint8_t* raw = why == OK ? static_cast<uint8_t*>(theme::alloc(info.raw_size)) : nullptr;
            if (why == OK && raw == nullptr) {
                why = NO_MEMORY;
            }
            uint8_t digest[32] = {};
            if (why == OK) {
                why = ilsi_decode(file, n, raw, info.raw_size, &info, digest);
            }
            if (why == OK) {
                const set* s = publish_levels(SET_IMPROVED, raw, info.px, info.levels, digest, &why);
                if (s != nullptr) {
                    __atomic_store_n(&g_sets[SET_IMPROVED], s, __ATOMIC_RELEASE);
                    log::line l;
                    l.s("Status icons: improved vanilla set loaded (").u(static_cast<uint32_t>(__builtin_popcount(s->have)))
                        .s(" icons, ").u(info.levels).s(" sizes, sha256 ");
                    hex8(l, digest);
                    l.s("...)");
                    log::post(log::INFO, l);
                }
            }
            theme::release(raw);
            theme::release(file);
        }
    }
    g_refusal[SET_IMPROVED] = why;
    if (why != OK) {
        log::line l;
        l.s("Status icons: the improved vanilla set was not used (").s(refusal_text(why)).s(")");
        log::post(why == NO_FILE ? log::INFO : log::WARNING, l);
    }
}

void try_vanilla(uint64_t now)
{
    if (now < g_vanilla_next) {
        return;
    }
    g_vanilla_next = now + VANILLA_RETRY_MS;
    uint8_t* cells = static_cast<uint8_t*>(theme::alloc(static_cast<uint64_t>(COUNT) * CELL_BYTES));
    uint32_t why = cells == nullptr ? NO_MEMORY : OK;
    uint8_t* raw = nullptr;
    if (why == OK) {
        session::game_reader r(image_base());
        uint32_t have = 0;
        why = read_vanilla(r, cells, &have);
    }
    if (why == OK) {
        // Published only when two reads in a row give the same cells: a read torn by the game loading the page never
        // becomes the drawn set. The confirming read follows VANILLA_CONFIRM_MS later.
        uint8_t now_digest[32];
        sha256(cells, static_cast<size_t>(COUNT) * CELL_BYTES, now_digest);
        uint32_t diff = g_vanilla_seen_ok ? 0u : 1u;
        for (uint32_t k = 0; k < 32; ++k) {
            diff |= static_cast<uint32_t>(now_digest[k] ^ g_vanilla_seen[k]);
        }
        if (diff != 0) {
            copy(g_vanilla_seen, now_digest, 32);
            g_vanilla_seen_ok = true;
            g_vanilla_next = now + VANILLA_CONFIRM_MS;
            why = UNCONFIRMED;
        }
    } else {
        g_vanilla_seen_ok = false;
    }
    if (why == OK) {
        // The ILSI layout (level after level, cells in an 8 x 4 grid) made from the 64-pixel cells.
        uint32_t total = 0;
        for (uint32_t k = 0; k < VANILLA_LEVELS; ++k) {
            total += level_bytes(VANILLA_PX[k]);
        }
        raw = static_cast<uint8_t*>(theme::alloc(total));
        uint8_t* cell = static_cast<uint8_t*>(theme::alloc(CELL_BYTES));
        if (raw == nullptr || cell == nullptr) {
            why = NO_MEMORY;
        } else {
            uint32_t at = 0;
            for (uint32_t k = 0; k < VANILLA_LEVELS; ++k) {
                const uint32_t px = VANILLA_PX[k];
                const uint32_t pitch = COLS * px * 4;
                for (uint32_t id = 0; id < COUNT; ++id) {
                    downsample(cells + id * CELL_BYTES, CELL_MAX, cell, px);
                    for (uint32_t y = 0; y < px; ++y) {
                        copy(raw + at + ((id / COLS) * px + y) * pitch + (id % COLS) * px * 4, cell + y * px * 4, px * 4);
                    }
                }
                at += level_bytes(px);
            }
            uint8_t digest[32];
            sha256(cells, static_cast<size_t>(COUNT) * CELL_BYTES, digest);
            const set* s = publish_levels(SET_VANILLA, raw, VANILLA_PX, VANILLA_LEVELS, digest, &why);
            if (s != nullptr) {
                __atomic_store_n(&g_sets[SET_VANILLA], s, __ATOMIC_RELEASE);
                log::line l;
                l.s("Status icons: vanilla icons read from the game (").u(static_cast<uint32_t>(__builtin_popcount(s->have)))
                    .s(" icons, cells sha256 ");
                hex8(l, digest);
                l.s("...)");
                log::post(log::INFO, l);
            }
        }
        theme::release(cell);
    }
    theme::release(raw);
    theme::release(cells);
    g_refusal[SET_VANILLA] = why;
    if (why != OK && why != UNCONFIRMED && why != g_vanilla_logged) {
        g_vanilla_logged = why;
        log::line l;
        l.s("Status icons: the game's own icons are not readable yet (").s(refusal_text(why)).s("); retrying");
        log::post(why == NOT_LOADED ? log::INFO : log::WARNING, l);
    }
}

bool usable(uint32_t id)
{
    return __atomic_load_n(&g_sets[id], __ATOMIC_ACQUIRE) != nullptr &&
           (__atomic_load_n(&g_texture_failed, __ATOMIC_ACQUIRE) & (1u << id)) == 0;
}

}  // namespace

const char* refusal_text(uint32_t r)
{
    switch (r) {
    case OK: return "ok";
    case NO_FILE: return "not installed";
    case READ_FAILED: return "the file could not be read";
    case TOO_LARGE: return "the file is too large";
    case BAD_HEADER: return "not an ILSI v1 file of 32 icons in 8 x 4";
    case BAD_LEVELS: return "bad icon sizes";
    case BAD_SIZES: return "the sizes do not add up";
    case BAD_RLE: return "the packed pixels do not unpack to the stated size";
    case BAD_DIGEST: return "the SHA-256 does not match";
    case NO_MEMORY: return "out of memory";
    case NOT_LOADED: return "the game's sprite page is not loaded";
    case NOT_PARTYTOP: return "the texture entry is not partytop_4_c";
    case BAD_PICTURE: return "the sprite page is not the one expected";
    case BAD_TABLE: return "the sprite table is out of bounds";
    case BAD_PIXELS: return "the sprite page's pixels are not readable as icons";
    case NO_TEXTURE: return "the GPU texture could not be made";
    case UNCONFIRMED: return "read once, waiting for a second identical read";
    default: return "unknown";
    }
}

// ---- pure ----------------------------------------------------------------------------------------------------------------
uint32_t ilsi_header(const uint8_t* file, uint32_t n, ilsi_info* info)
{
    zero(info, sizeof(*info));
    if (file == nullptr || n < 14 || file[0] != 'I' || file[1] != 'L' || file[2] != 'S' || file[3] != 'I') {
        return BAD_HEADER;
    }
    const uint32_t version = u16_at(file + 4);
    const uint32_t count = u16_at(file + 6);
    const uint32_t levels = u16_at(file + 8);
    if (version != 1 || count != COUNT || u16_at(file + 10) != COLS || u16_at(file + 12) != ROWS || levels < 1 ||
        levels > LEVELS_MAX) {
        return BAD_HEADER;
    }
    const uint32_t header = 14 + 2 * levels + 8 + 32;
    if (n < header) {
        return BAD_SIZES;
    }
    uint64_t raw = 0;
    for (uint32_t k = 0; k < levels; ++k) {
        const uint32_t px = u16_at(file + 14 + 2 * k);
        if (px < CELL_MIN || px > CELL_MAX || (k > 0 && px >= info->px[k - 1])) {
            return BAD_LEVELS;
        }
        info->px[k] = static_cast<uint16_t>(px);
        raw += level_bytes(px);
    }
    info->levels = levels;
    info->raw_size = u32_at(file + 14 + 2 * levels);
    info->rle_size = u32_at(file + 18 + 2 * levels);
    if (raw > RAW_MAX || info->raw_size != raw || static_cast<uint64_t>(header) + info->rle_size != n) {
        return BAD_SIZES;
    }
    return OK;
}

uint32_t ilsi_decode(const uint8_t* file, uint32_t n, uint8_t* raw, uint32_t raw_cap, ilsi_info* info,
                     uint8_t digest[32])
{
    const uint32_t h = ilsi_header(file, n, info);
    if (h != OK) {
        return h;
    }
    if (raw == nullptr || raw_cap < info->raw_size) {
        return NO_MEMORY;
    }
    const uint32_t header = 14 + 2 * info->levels + 8 + 32;
    const uint8_t* p = file + header;
    const uint8_t* end = p + info->rle_size;
    uint32_t out = 0;
    while (p < end) {
        if (*p == 0) {
            if (p + 1 >= end || p[1] == 0 || out + p[1] > info->raw_size) {
                return BAD_RLE;
            }
            for (uint32_t k = 0; k < p[1]; ++k) {
                raw[out++] = 0;
            }
            p += 2;
        } else {
            if (out >= info->raw_size) {
                return BAD_RLE;
            }
            raw[out++] = *p++;
        }
    }
    if (out != info->raw_size) {
        return BAD_RLE;
    }
    uint8_t got[32];
    sha256(raw, info->raw_size, got);
    const uint8_t* want = file + 14 + 2 * info->levels + 8;
    uint32_t diff = 0;
    for (uint32_t k = 0; k < 32; ++k) {
        diff |= static_cast<uint32_t>(got[k] ^ want[k]);
    }
    if (digest != nullptr) {
        copy(digest, got, 32);
    }
    return diff == 0 ? OK : BAD_DIGEST;
}

bool layout(const uint16_t* px, uint32_t levels, set* s)
{
    if (levels < 1 || levels > LEVELS_MAX) {
        return false;
    }
    uint32_t y = 0;
    for (uint32_t k = 0; k < levels; ++k) {
        if (px[k] < CELL_MIN || px[k] > CELL_MAX) {
            return false;
        }
        s->px[k] = px[k];
        s->y[k] = static_cast<uint16_t>(y);
        y += ROWS * (px[k] + 2 * GUTTER);
    }
    if (y > TEX_H_MAX) {
        return false;
    }
    s->levels = levels;
    s->w = TEX_W;
    s->h = y;
    return true;
}

void pack_level(const uint8_t* level, uint32_t px, uint32_t index, const set& s, uint8_t* tex)
{
    const uint32_t pitch = COLS * px * 4;
    const uint32_t tpitch = s.w * 4;
    const uint32_t step = px + 2 * GUTTER;
    for (uint32_t id = 0; id < COUNT; ++id) {
        const uint32_t tx = (id % COLS) * step + GUTTER;
        const uint32_t ty = s.y[index] + (id / COLS) * step + GUTTER;
        for (uint32_t y = 0; y < px; ++y) {
            copy(tex + (ty + y) * tpitch + tx * 4, level + ((id / COLS) * px + y) * pitch + (id % COLS) * px * 4, px * 4);
        }
    }
}

void downsample(const uint8_t* src, uint32_t sp, uint8_t* dst, uint32_t dp)
{
    if (dp == 0 || sp == 0) {
        return;
    }
    if (dp >= sp) {
        copy(dst, src, sp * sp * 4);
        return;
    }
    // Each destination pixel covers [d * sp / dp, (d + 1) * sp / dp) source pixels; weights in 1/dp units (exact).
    for (uint32_t dy = 0; dy < dp; ++dy) {
        for (uint32_t dx = 0; dx < dp; ++dx) {
            uint64_t acc[4] = {0, 0, 0, 0};
            const uint32_t y0 = dy * sp, y1 = (dy + 1) * sp;   // in source pixels x dp
            const uint32_t x0 = dx * sp, x1 = (dx + 1) * sp;
            for (uint32_t sy = y0 / dp; sy * dp < y1 && sy < sp; ++sy) {
                const uint32_t lo_y = sy * dp > y0 ? sy * dp : y0;
                const uint32_t hi_y = (sy + 1) * dp < y1 ? (sy + 1) * dp : y1;
                const uint32_t wy = hi_y - lo_y;
                for (uint32_t sx = x0 / dp; sx * dp < x1 && sx < sp; ++sx) {
                    const uint32_t lo_x = sx * dp > x0 ? sx * dp : x0;
                    const uint32_t hi_x = (sx + 1) * dp < x1 ? (sx + 1) * dp : x1;
                    const uint64_t w = static_cast<uint64_t>(wy) * (hi_x - lo_x);
                    const uint8_t* p = src + (sy * sp + sx) * 4;
                    for (uint32_t c = 0; c < 4; ++c) {
                        acc[c] += w * p[c];
                    }
                }
            }
            const uint64_t total = static_cast<uint64_t>(sp) * sp;   // (sp / dp)^2 source pixels, in dp^2 units
            uint8_t* q = dst + (dy * dp + dx) * 4;
            for (uint32_t c = 0; c < 4; ++c) {
                q[c] = static_cast<uint8_t>((acc[c] + total / 2) / total);
            }
        }
    }
}

bool cell_uv(const set& s, uint32_t id, float box_px, float uv[4])
{
    if (id >= COUNT || (s.have & (1u << id)) == 0 || s.levels == 0 || s.w == 0 || s.h == 0) {
        return false;
    }
    uint32_t k = 0;   // the largest level, unless a smaller one still covers the box
    for (uint32_t j = 1; j < s.levels; ++j) {
        if (static_cast<float>(s.px[j]) + 0.01f >= box_px) {
            k = j;
        }
    }
    const uint32_t px = s.px[k];
    const uint32_t step = px + 2 * GUTTER;
    const float x = static_cast<float>((id % COLS) * step + GUTTER);
    const float y = static_cast<float>(s.y[k] + (id / COLS) * step + GUTTER);
    uv[0] = x / static_cast<float>(s.w);
    uv[1] = y / static_cast<float>(s.h);
    uv[2] = (x + static_cast<float>(px)) / static_cast<float>(s.w);
    uv[3] = (y + static_cast<float>(px)) / static_cast<float>(s.h);
    return true;
}

uint32_t read_vanilla(session::game_reader& r, uint8_t* cells, uint32_t* have)
{
    *have = 0;
    uintptr_t table = 0;
    uintptr_t entry = 0;
    uintptr_t pic = 0;
    if (!r.ptr(r.global(UI_ATLASES), &table) || table == 0 || !r.ptr(table + ATLAS_PARTYTOP, &entry) || entry == 0) {
        return NOT_LOADED;
    }
    char name[sizeof(PARTYTOP_NAME)] = {};
    if (!r.read(entry, name, sizeof(name))) {
        return NOT_LOADED;
    }
    for (uint32_t k = 0; k < sizeof(PARTYTOP_NAME); ++k) {
        if (name[k] != PARTYTOP_NAME[k]) {
            return NOT_PARTYTOP;
        }
    }
    if (!r.ptr(entry + ENTRY_PICTURE, &pic) || pic == 0) {
        return NOT_LOADED;
    }
    uint8_t h[PIC_HEADER];
    if (!r.read(pic, h, sizeof(h))) {
        return BAD_PICTURE;
    }
    const uint32_t total = u32_at(h), clut_size = u32_at(h + 4), img_size = u32_at(h + 8);
    const uint32_t hdr_size = u16_at(h + 12), clut_colors = u16_at(h + 14);
    const uint32_t clut_type = h[0x12], img_type = h[0x13];
    const uint32_t w = u16_at(h + 0x14), hgt = u16_at(h + 0x16);
    const uint32_t cluts = clut_colors / 256;
    if (img_type != 5 || w != PARTYTOP_W || hgt != PARTYTOP_H || img_size < w * hgt || hdr_size <= PIC_USERDATA + 0x16 ||
        hdr_size > 0x10000 || clut_colors % 256 != 0 || cluts == 0 || clut_size < cluts * CLUT_BYTES ||
        static_cast<uint64_t>(hdr_size) + img_size + clut_size != total) {
        return BAD_PICTURE;
    }
    const uintptr_t ud = pic + PIC_USERDATA;
    uint8_t ext[0x16];
    if (!r.read(ud, ext, sizeof(ext)) || ext[0] != 'e' || ext[1] != 'X' || ext[2] != 't' || ext[3] != 0) {
        return BAD_PICTURE;
    }
    const uint32_t ud_size = hdr_size - PIC_USERDATA;
    const uint32_t frame_off = u16_at(ext + 0x10), clutgrp_off = u16_at(ext + 0x12);
    if (frame_off >= ud_size || clutgrp_off >= frame_off || clutgrp_off < 0x14) {
        return BAD_TABLE;
    }
    const uint32_t nframes = (ud_size - frame_off) / 8;
    uint16_t a_page = 0, a_sheet = 0;
    // A[page] (the page's first sheet entry), then A[A[page] + 0] (the first frame of sheet 0).
    if (0x14 + 2 * (PAGE_STATUS + 1) > clutgrp_off || !r.u16(ud + 0x14 + 2 * PAGE_STATUS, &a_page) ||
        0x14 + 2 * (static_cast<uint32_t>(a_page) + 1) > clutgrp_off || !r.u16(ud + 0x14 + 2 * a_page, &a_sheet) ||
        static_cast<uint32_t>(a_sheet) + COUNT > nframes) {
        return BAD_TABLE;
    }
    const uint32_t groups = frame_off - clutgrp_off;
    const uintptr_t pixels = pic + hdr_size;
    const uintptr_t clut_base = pixels + img_size;
    zero(cells, COUNT * CELL_BYTES);
    uint8_t row[CELL_MAX];
    uint8_t clut[CLUT_BYTES];
    uint32_t inked = 0;
    for (uint32_t id = 0; id < COUNT; ++id) {
        uint8_t f[8];
        if (!r.read(ud + frame_off + (static_cast<uint32_t>(a_sheet) + id) * 8, f, sizeof(f))) {
            return BAD_TABLE;
        }
        const uint32_t u = u16_at(f), v = u16_at(f + 2), packed = u32_at(f + 4);
        const uint32_t fw = packed & 0xFFF, fh = (packed >> 12) & 0xFFF, pal = packed >> 24;
        if (fw == 0 || fh == 0 || fw > CELL_MAX || fh > CELL_MAX || u + fw > w || v + fh > hgt) {
            return BAD_TABLE;
        }
        uint8_t group = 0;
        if ((pal >> 4) >= groups || !r.u8(ud + clutgrp_off + (pal >> 4), &group)) {
            return BAD_TABLE;
        }
        const uint32_t ci = static_cast<uint32_t>(group) + (pal & 15);
        if (ci >= cluts || !r.read(clut_base + ci * CLUT_BYTES, clut, sizeof(clut))) {
            return BAD_TABLE;
        }
        // PS2 order (CSM1): entries 8..15 and 16..23 of every 32 swap places, unless clut_type bit 7 says linear.
        uint8_t lin[CLUT_BYTES];
        for (uint32_t e = 0; e < 256; ++e) {
            uint32_t src = e;
            if ((clut_type & 0x80) == 0) {
                const uint32_t b = (e >> 3) & 3;
                src = (e & ~0x18u) | ((b == 1 ? 2u : (b == 2 ? 1u : b)) << 3);
            }
            const uint8_t* c = clut + src * 4;
            if (c[3] > 0x80) {
                return BAD_PIXELS;   // not a PS2 CLUT (alpha 0..0x80): memory that is not the sprite page
            }
            const uint32_t a = c[3] * 2u > 255u ? 255u : c[3] * 2u;
            lin[e * 4 + 0] = static_cast<uint8_t>((c[0] * a + 127) / 255);   // premultiplied
            lin[e * 4 + 1] = static_cast<uint8_t>((c[1] * a + 127) / 255);
            lin[e * 4 + 2] = static_cast<uint8_t>((c[2] * a + 127) / 255);
            lin[e * 4 + 3] = static_cast<uint8_t>(a);
        }
        const uint32_t ox = (CELL_MAX - fw) / 2, oy = (CELL_MAX - fh) / 2;   // the art centred in the square cell
        uint8_t* cell = cells + id * CELL_BYTES;
        for (uint32_t y = 0; y < fh; ++y) {
            if (!r.read(pixels + static_cast<uintptr_t>(v + y) * w + u, row, fw)) {
                return BAD_PIXELS;
            }
            for (uint32_t x = 0; x < fw; ++x) {
                copy(cell + ((oy + y) * CELL_MAX + ox + x) * 4, lin + row[x] * 4, 4);
            }
        }
        if (fw >= 16 && fh >= 16) {
            uint32_t ink = 0;
            for (uint32_t p = 0; p < CELL_MAX * CELL_MAX; ++p) {
                ink += cell[p * 4 + 3] >= 0x40 ? 1u : 0u;
            }
            if (ink * 64 >= CELL_MAX * CELL_MAX) {
                *have |= 1u << id;
                ++inked;
            }
        }
    }
    return inked >= COUNT / 2 ? OK : BAD_PIXELS;
}

// ---- module ----------------------------------------------------------------------------------------------------------------
void attach(const wchar_t* x64_dir, uintptr_t image_base_)
{
    g_base = image_base_;
    g_path[0] = L'\0';
    if (x64_dir == nullptr || x64_dir[0] == L'\0') {
        return;
    }
    static const wchar_t relative[] = L"\\scripts\\config\\IvaliceLegacy\\icons\\improved-vanilla\\status-icons.atlas";
    constexpr uint32_t rel = sizeof(relative) / sizeof(wchar_t);
    uint32_t n = 0;
    while (x64_dir[n] != L'\0' && n + rel < PATH_MAX_W) {
        g_path[n] = x64_dir[n];
        ++n;
    }
    if (x64_dir[n] != L'\0') {
        g_path[0] = L'\0';
        return;
    }
    for (uint32_t k = 0; k < rel; ++k) {
        g_path[n + k] = relative[k];
    }
}

void configure_from_settings(const ilc_settings& s)
{
    const uint32_t c = s.hud_status_icons <= ILC_ENUM_MAX(ILC_STATUS_ICON_SETS) ? static_cast<uint32_t>(s.hud_status_icons)
                                                                             : static_cast<uint32_t>(ILC_STATUS_ICONS_IMPROVED);
    __atomic_store_n(&g_choice, c, __ATOMIC_RELEASE);
}

void step(uint64_t now_ms)
{
    const uint32_t c = __atomic_load_n(&g_choice, __ATOMIC_ACQUIRE);
    if (c == ILC_STATUS_ICONS_IMPROVED && !g_improved_tried) {
        load_improved();
    }
    const bool want_vanilla = c == ILC_STATUS_ICONS_VANILLA || (c == ILC_STATUS_ICONS_IMPROVED && !usable(SET_IMPROVED));
    if (want_vanilla && __atomic_load_n(&g_sets[SET_VANILLA], __ATOMIC_ACQUIRE) == nullptr) {
        try_vanilla(now_ms);
    }
    const uint32_t failed = __atomic_load_n(&g_texture_failed, __ATOMIC_ACQUIRE);
    for (uint32_t id = SET_VANILLA; id < SET_COUNT; ++id) {
        if ((failed & ~g_texture_logged & (1u << id)) != 0) {
            g_texture_logged |= 1u << id;
            g_refusal[id] = NO_TEXTURE;
            log::line l;
            l.s("Status icons: the ").s(set_name(id)).s(" set was not used (").s(refusal_text(NO_TEXTURE)).s(")");
            log::post(log::WARNING, l);
        }
    }
    uint32_t a = SET_NONE;
    if (c == ILC_STATUS_ICONS_IMPROVED && usable(SET_IMPROVED)) {
        a = SET_IMPROVED;
    } else if (c != ILC_STATUS_ICONS_OURS && usable(SET_VANILLA)) {
        a = SET_VANILLA;
    }
    __atomic_store_n(&g_active, a, __ATOMIC_RELEASE);
    if (a != g_active_logged) {
        // A change of the drawn set: always when a set is drawn, as a verbose line when it is the theme / tokens.
        g_active_logged = a;
        log::line l;
        l.s("Status icons: drawing ").s(set_name(a));
        log::post(log::INFO, l, a == SET_NONE);
    }
}

uint32_t choice()
{
    return __atomic_load_n(&g_choice, __ATOMIC_ACQUIRE);
}

uint32_t active()
{
    return __atomic_load_n(&g_active, __ATOMIC_ACQUIRE);
}

const set* get(uint32_t id)
{
    return id > SET_NONE && id < SET_COUNT ? __atomic_load_n(&g_sets[id], __ATOMIC_ACQUIRE) : nullptr;
}

void note_texture_failed(uint32_t id)
{
    if (id > SET_NONE && id < SET_COUNT) {
        __atomic_fetch_or(&g_texture_failed, 1u << id, __ATOMIC_ACQ_REL);
    }
}

void test_reset()
{
    __atomic_store_n(&g_choice, static_cast<uint32_t>(ILC_STATUS_ICONS_IMPROVED), __ATOMIC_RELEASE);
    for (uint32_t id = 0; id < SET_COUNT; ++id) {
        __atomic_store_n(&g_sets[id], static_cast<const set*>(nullptr), __ATOMIC_RELEASE);
        g_refusal[id] = OK;
    }
    __atomic_store_n(&g_active, static_cast<uint32_t>(SET_NONE), __ATOMIC_RELEASE);
    __atomic_store_n(&g_texture_failed, 0u, __ATOMIC_RELEASE);
    g_texture_logged = 0;
    g_improved_tried = false;
    g_vanilla_next = 0;
    g_vanilla_seen_ok = false;
    g_vanilla_logged = 0xFFFFFFFFu;
    g_active_logged = 0xFFFFFFFFu;
}

void test_publish(uint32_t id, const set* s)
{
    if (id > SET_NONE && id < SET_COUNT) {
        __atomic_store_n(&g_sets[id], s, __ATOMIC_RELEASE);
    }
}

uint32_t test_last_refusal(uint32_t id)
{
    return id < SET_COUNT ? g_refusal[id] : OK;
}

}  // namespace ilc::overlay::icons
