// Not exported.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"

namespace ilc {

// Once per game tick. Never blocks: ILC_SAFE_POINT_BUSY when a bridge call holds the lock.
uint32_t bridge_safe_point(uint32_t* applied_subsystems = nullptr, ilc_settings* applied_copy = nullptr);

// Waits for the bridge lock: not for the game thread.
void bridge_copy_applied(ilc_settings* out);

// After this, ILC_OP_TEST_SAFE_POINT answers ILC_E_NOT_AVAILABLE, so no script thread can apply settings.
void bridge_attach_tick();

// generation = request id. Takes the bridge lock: never from the game thread.
void bridge_note_command_result(uint32_t request_id, uint16_t command, uint32_t b);

}
