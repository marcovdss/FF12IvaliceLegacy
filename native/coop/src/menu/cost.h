// Pure. cost_helper 0x2F95D0: base u8 action +0x0A; Offering makes gil trunc(base * 64 / 50) * 10; Channeling (augments
// 91..93, u16 at row +4) gives base - (base / 100) * sum in single precision; Spellspring 0; Parsimony halves.
// Admission 0x303BD0 refuses 0x13 MP, 0x14 charges (record +0x4E), 0x15 gil (actor +0xE58 put-aside gil counts).
// The economy (mp_economy.lua) charges Magick / DIVISOR times the cost after the cast, capped at CAP; off without parameters.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "menu/catalog.h"
#include "menu/tables.h"

namespace ilc::menu {

// -1 = unknown: not in the table, or a Channeling augment's value was not read.
int32_t cost_helper(const catalog_tables& t, uint32_t action, const seat_state& s);
int32_t mp_cost(const catalog_tables& t, uint32_t action, const seat_state& s);
int32_t gil_cost(const catalog_tables& t, uint32_t action, const seat_state& s);
int32_t charge_cost(const catalog_tables& t, uint32_t action);

enum cost_refusal : int32_t {
    COST_OK = 0,
    COST_MP = 0x13,
    COST_CHARGES = 0x14,
    COST_GIL = 0x15,          // Offering
    COST_UNKNOWN = -1,        // MP cost unknown and nothing else refuses
};
// Cost-only verdict (codes 0x13..0x15, in the game's order). `gil` = the party's gil.
int32_t cost_admission(const catalog_tables& t, uint32_t action, const seat_state& s, int32_t gil);

using economy_params = ilc_economy;   // present, version, DIVISOR x100, CAP x100 (all 0 = off)

// Menu kind 1 with listed cost > 0.
bool economy_priced(const catalog_tables& t, uint32_t action);
// Offering and Spellspring 0, Channeling, Parsimony; never below 0. -1 unknown.
int32_t economy_paid(const catalog_tables& t, uint32_t action, const seat_state& s);
// round-half-up(base * factor), factor = 1 up to DIVISOR Magick, else min(CAP, Magick / DIVISOR).
int32_t economy_total(int32_t base, uint32_t magick, const economy_params& p);
// 0 when off, not a party member, not priced or nothing paid. -1 unknown.
int32_t economy_surcharge(const catalog_tables& t, uint32_t action, const seat_state& s, const economy_params& p);
// mp_cost + surcharge. -1 unknown.
int32_t shown_mp_cost(const catalog_tables& t, uint32_t action, const seat_state& s, const economy_params& p);

// Co-op thread. All zero until settings arrive.
void set_economy(const economy_params& p);
economy_params current_economy();
void configure_from_settings(const ilc_settings& s);

// An unknown MP cost is shown as -1 with EF_COST_UNKNOWN and not greyed for MP.
void price_entry(const catalog_tables& t, const shared_state& sh, const seat_state& s, const economy_params& p,
                 entry* e);

}
