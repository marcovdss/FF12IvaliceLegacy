// Co-op thread, fault-safe reader; a failed read leaves the actor out. No game writes.
#pragma once

#include <stdint.h>

#include "session/reader.h"
#include "session/session.h"
#include "targets/targets.h"

namespace ilc::targets {

enum picker_status : int32_t {
    PICK_OK = 0,
    PICK_NO_ISSUER = -1,     // no bound character, or its actor no longer carries its handle
    PICK_NO_STATE = -2,      // battle state or actor manager missing
};

// The reserve only when the native layouts agree.
int32_t read_picker(session::game_reader& r, const session::session_record& rec, uint32_t seat, picker_input* out);

// The manager entry at its index must still carry the full handle; 0 otherwise. require_alive: HP > 0, no KO bit.
uintptr_t live_actor(session::game_reader& r, uint32_t handle, bool require_alive);

// Slots 4..8 of the default and menu layouts are the reserve; false when they disagree with each other or the active
// members. Each layout is LAYOUT_ENTRIES party ids.
bool reserve_from_layouts(const uint16_t* current, const uint16_t* def, const uint16_t* menu_layout,
                          uint16_t reserve_out[RESERVE_SLOTS], uint32_t* count_out);

}
