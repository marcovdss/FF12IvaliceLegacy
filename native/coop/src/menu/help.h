// Resolves an id as 0x2F9860 does: bank = id / 1000 (< 28), index = id % 1000; loaded if [0x2EC3D80 + bank * 8] != 0;
// header = [0x2F973C0 + bank * 8], index < u32 [header + 4]; directory = u32 [header + 0x14]; list = u32 [directory + 4];
// text = u32 [list + 4 + index * 4]. Action help is bank 4. Items use their action's (+7) help; +8 is a name text link.
// Tokens start with 0x0F: 0x29 colour run (low three bits count values, 0 = one), 0x3C colour switch, 0x3F icon.
#pragma once

#include <stdint.h>

#include "session/reader.h"

namespace ilc::menu {

constexpr uint32_t HELP_BANKS = 28;
constexpr uint32_t HELP_BANK_SIZE = 1000;
constexpr uint32_t HELP_RAW_CAP = 192;   // the longest help line seen is under 100 bytes

// 0 for an unknown token or empty input. Stops at the first 0.
uint32_t strip_help_tokens(const uint8_t* in, uint32_t n, uint8_t* out, uint32_t cap);

// Row +0x00.
bool action_help_id(session::game_reader& r, uint32_t action, uint32_t* id);

// 0 when the game would give its empty string.
uintptr_t help_text_at(session::game_reader& r, uint32_t id);

// At most cap - 1 bytes, NUL-terminated; 0 = none.
uint32_t read_help(session::game_reader& r, uintptr_t at, uint8_t* out, uint32_t cap);

// *where = the text's address (a cache key), 0 when none.
uint32_t action_help(session::game_reader& r, uint32_t action, uint8_t* out, uint32_t cap, uintptr_t* where);

// Whole when it fits, else cut at the last space leaving room for "..." (hard cut without a space).
uint32_t fit_text(const char* in, char* out, uint32_t cap);

}
