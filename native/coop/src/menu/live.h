// Co-op thread, fault-safe reader. A sample's pointers are re-read at the end and must not have moved. No game writes.
#pragma once

#include <stdint.h>

#include "menu/catalog.h"
#include "menu/tables.h"
#include "session/reader.h"

namespace ilc::menu {

// VAs of the pinned build; 0 = not located.
struct table_globals {
    uintptr_t va[T_COUNT];
};
table_globals known_table_globals();

// Rows are read where the game reads them: (uint32_t)(rows + id * stride).
int32_t read_tables(session::game_reader& r, const table_globals& g, catalog_tables* out);

enum sample_status : int32_t {
    SAMPLE_OK = 0,
    SAMPLE_NO_STATE = -1,       // party or location block missing
    SAMPLE_UNREADABLE = -2,
    SAMPLE_MOVED = -3,          // a pointer changed during the read
    SAMPLE_STALE_ACTOR = -4,    // the actor's handle or record changed, or the record is not the member's
};

// Shared by every seat.
int32_t read_shared(session::game_reader& r, shared_state* out);

// The record must be the party block's record for `member` (0..0x27).
int32_t read_seat(session::game_reader& r, uintptr_t actor, uint32_t handle, uint32_t member, uint8_t esper_owner,
                  seat_state* out);

}
