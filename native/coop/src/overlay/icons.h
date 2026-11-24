// Ivalice Legacy co-op overlay: the status icon sets (0.1.61, the Mod Menu's "Status icons" option).
//
// The option (settings hud_status_icons, ilc_status_icons):
//   OURS      the HUD theme's own status icons (marks::status_icon), the letter tokens where the theme has none;
//   VANILLA   the game's own status icons, decoded at run time from the partytop_4_c sprite page the game has loaded
//             (page 3 sheet 0, cell = status bit). Nothing of the game's art is in the package;
//   IMPROVED  Ivalice Legacy's own redrawn set in the vanilla look, read from the package
//             (x64/scripts/config/IvaliceLegacy/icons/improved-vanilla/status-icons.atlas, ILSI v1 below).
// The chain: IMPROVED -> VANILLA -> tokens, VANILLA -> tokens. A set that cannot be used (missing, refused, a GPU texture
// that could not be made) hands over to the next one; a status the drawn set has no art for (vanilla HP Critical) is a
// letter token. Never a crash, never a stall: every read of game memory goes through the fault-safe probe.
//
// ILSI v1, little endian:
//   char[4] "ILSI"; u16 version 1; u16 count 32; u16 levels (1..8); u16 cols 8; u16 rows 4; u16 level_px[levels]
//   (largest first, 8..64); u32 raw_size (<= 2 MiB, = the levels' bytes); u32 rle_size; u8[32] SHA-256 of the raw bytes;
//   then rle_size bytes of zero-run RLE (0 then a run length 1..255; any other byte is itself) of the raw bytes:
//   per level, (rows * px) x (cols * px) RGBA8 premultiplied pixels, row-major, cell of bit i at ((i % 8) px, (i / 8) px).
//   Refused (one hook.log line, the next set drawn): bad magic, version, count, cols, rows or levels; a level outside
//   8..64 or not below the one before; raw_size not the levels' bytes or above 2 MiB; a file size other than the header
//   plus rle_size; an RLE stream that does not decode to exactly raw_size; a digest mismatch.
//
// The vanilla read [V static: the node builder 0x29f4c0 and the node draw 0x366a30 read the same table]:
//   [0x209ac30] + 0x360 -> the partytop_4_c texture entry (name "partytop_4_c" at entry + 0; the getter 0x35d470);
//   entry + 0x20 -> the TIM2 picture header: u32 total, clut_size, img_size; u16 hdr_size, clut_colors; u8 pic_fmt, mip,
//   clut_type, img_type (5 = 8-bit indexed); u16 w, h (1024 x 512). The sprite table is the header's user data
//   ("eXt\0" at + 0x30): ud + 0x10 u16 frame_off, + 0x12 u16 clutgrp_off, + 0x14 u16 A[]; the frame of (page, sheet,
//   cell) = ud + frame_off + (A[A[page] + sheet] + cell) * 8: u16 u, u16 v, u32 (w : 12 | h : 12 | palette : 8); its CLUT =
//   clutgrp[palette >> 4] + (palette & 15). Pixels at header + hdr_size (w bytes per row), CLUTs at + img_size (256 x
//   RGBA, CSM1 order unless clut_type bit 7, PS2 alpha 0..0x80). [U] that the pixel bytes stay in memory after the game
//   made its GPU texture: the decode refuses a CLUT alpha above 0x80 and a page without art, and hook.log names the
//   SHA-256 of the decoded cells so a Cheat Engine look can compare it with the offline extract.
//
// The texture both sets are drawn from: every level one block under the other (largest first), each cell with a 1-pixel
// transparent gutter so bilinear sampling never bleeds a neighbour in. RGBA8 premultiplied, one mip.
//
// Threads. attach() at the boot; configure_from_settings() and step() on the co-op thread (the file read, the decode,
// the hook.log lines); active(), get() and note_texture_failed() on the render thread. A set is written once, then
// published with a release store and never changed or freed, so the render thread needs no lock.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc::session {
class game_reader;
}

namespace ilc::overlay::icons {

enum set_id : uint32_t { SET_NONE = 0, SET_VANILLA = 1, SET_IMPROVED = 2, SET_COUNT = 3 };

constexpr uint32_t COUNT = 32;
constexpr uint32_t COLS = 8;
constexpr uint32_t ROWS = 4;
constexpr uint32_t LEVELS_MAX = 8;
constexpr uint32_t CELL_MIN = 8;
constexpr uint32_t CELL_MAX = 64;
constexpr uint32_t GUTTER = 1;
constexpr uint32_t RAW_MAX = 2u << 20;
constexpr uint32_t HEADER_MAX = 14 + 2 * LEVELS_MAX + 8 + 32;
constexpr uint32_t FILE_MAX = HEADER_MAX + 2 * RAW_MAX;        // the RLE never more than doubles
constexpr uint32_t TEX_W = COLS * (CELL_MAX + 2 * GUTTER);     // 528
constexpr uint32_t TEX_H_MAX = 2048;
constexpr uint64_t VANILLA_RETRY_MS = 3000;                    // the game's sprite page is read again this often
constexpr uint64_t VANILLA_CONFIRM_MS = 250;                   // the confirming read after a first good one
constexpr uint32_t VANILLA_LEVELS = 4;
constexpr uint16_t VANILLA_PX[VANILLA_LEVELS] = {64, 32, 22, 18};   // the levels made from the 64-pixel cells

// Why a set was refused (hook.log; 0 = used).
enum refusal : uint32_t {
    OK = 0,
    NO_FILE = 1,          // the file is not there (the set is not installed)
    READ_FAILED = 2,
    TOO_LARGE = 3,
    BAD_HEADER = 4,       // magic, version, count, cols, rows or levels
    BAD_LEVELS = 5,       // a level outside 8..64 or not below the one before
    BAD_SIZES = 6,        // raw_size or the file size
    BAD_RLE = 7,          // the RLE stream does not decode to exactly raw_size
    BAD_DIGEST = 8,
    NO_MEMORY = 9,
    NOT_LOADED = 10,      // vanilla: the texture registry or the partytop_4_c entry is not there yet
    NOT_PARTYTOP = 11,    // vanilla: the entry is not partytop_4_c
    BAD_PICTURE = 12,     // vanilla: the TIM2 picture header is not the one expected
    BAD_TABLE = 13,       // vanilla: the sprite table or a cell is out of bounds
    BAD_PIXELS = 14,      // vanilla: a CLUT alpha above 0x80, or no art at all
    NO_TEXTURE = 15,      // the render thread could not make the GPU texture
    UNCONFIRMED = 16,     // vanilla: one good read; published when the next read gives the same cells
};
const char* refusal_text(uint32_t r);

struct set {
    uint32_t w, h;              // texture pixels (RGBA8 premultiplied, pitch w * 4)
    uint32_t levels;
    uint16_t px[LEVELS_MAX];    // cell edge per level, largest first
    uint16_t y[LEVELS_MAX];     // top of the level's block in the texture
    uint32_t have;              // bit per status the set has art for
    uint8_t digest[32];         // SHA-256 of the raw (IMPROVED) or decoded 64-pixel cells (VANILLA)
    const uint8_t* rgba;
};

// ---- pure (host tests) -------------------------------------------------------------------------------------------------
struct ilsi_info {
    uint32_t levels;
    uint16_t px[LEVELS_MAX];
    uint32_t raw_size;
    uint32_t rle_size;
};
// Checks the header and the sizes: OK and info, or the refusal.
uint32_t ilsi_header(const uint8_t* file, uint32_t n, ilsi_info* info);
// The whole file into `raw` (raw_cap >= info.raw_size): OK, or the refusal (RLE, digest).
uint32_t ilsi_decode(const uint8_t* file, uint32_t n, uint8_t* raw, uint32_t raw_cap, ilsi_info* info,
                     uint8_t digest[32]);
// The texture layout for these levels: w, h, levels, px, y. False when it does not fit TEX_H_MAX.
bool layout(const uint16_t* px, uint32_t levels, set* s);
// One level (rows * px) x (cols * px) RGBA into the texture at its block, with gutters.
void pack_level(const uint8_t* level, uint32_t px, uint32_t index, const set& s, uint8_t* tex);
// An area-weighted resample of one square premultiplied RGBA cell (sp x sp -> dp x dp, dp <= sp).
void downsample(const uint8_t* src, uint32_t sp, uint8_t* dst, uint32_t dp);
// The UVs of status `id`'s cell at the level for a box of box_px pixels (the smallest level >= box_px, else the
// largest). False when the set has no art for it.
bool cell_uv(const set& s, uint32_t id, float box_px, float uv[4]);
// The 32 vanilla cells, 64 x 64 each (the art centred), premultiplied RGBA, decoded from the game's partytop_4_c page:
// OK and `have`, or the refusal. cells: COUNT * 64 * 64 * 4 bytes.
uint32_t read_vanilla(session::game_reader& r, uint8_t* cells, uint32_t* have);

// ---- module ------------------------------------------------------------------------------------------------------------
// Boot: where the package's improved set lives (x64_dir nullptr: none) and the game image (the vanilla read).
void attach(const wchar_t* x64_dir, uintptr_t image_base);
void configure_from_settings(const ilc_settings& s);
void step(uint64_t now_ms);                       // co-op thread
uint32_t choice();                                // ilc_status_icons the applied settings ask for
uint32_t active();                                // any thread: the set the overlay draws (SET_NONE: theme / tokens)
const set* get(uint32_t id);                      // a published set, or nullptr
void note_texture_failed(uint32_t id);            // render thread: the set's texture could not be made

// ---- host tests --------------------------------------------------------------------------------------------------------
void test_reset();
void test_publish(uint32_t id, const set* s);     // as if step() had loaded the set (s must outlive the test)
uint32_t test_last_refusal(uint32_t id);

}  // namespace ilc::overlay::icons
