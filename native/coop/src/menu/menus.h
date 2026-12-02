// Co-op thread. A catalog is rebuilt only when its signature changes; a failed build keeps the current pages.
#pragma once

#include <stdint.h>

#include "menu/catalog.h"
#include "menu/gambits.h"
#include "menu/model.h"
#include "menu/tables.h"

namespace ilc::menu {

struct seat_menu {
    menu_model model;
    gambit_state gambits;
    catalog scratch;
    uint64_t signature;           // 0 = none
    int32_t last_status;
    uint32_t builds;
    uint32_t unchanged;
    uint32_t kept;
    uint32_t identity_closes;
    uint16_t member;
    uint16_t member_known;
};

void seat_menu_reset(seat_menu* s);

enum refresh_result : int32_t {
    REFRESH_COMMITTED = 1,
    REFRESH_UNCHANGED = 0,
    // < 0: build_status (the old pages stay)
};

// Also mirrors the Gambits state from the character's record.
int32_t seat_menu_refresh(seat_menu* s, const catalog_tables& t, const shared_state& sh, const seat_state& st,
                          commit_result* result);

}
