// Session rules as pure functions of one pass's observations. Seats beyond ILC_ACTIVE_SEATS_MAX are ignored.
#pragma once

#include <stdint.h>

#include "ilc/bridge_abi.h"
#include "session/game_facts.h"
#include "session/world.h"

namespace ilc::session {

constexpr uint32_t SEATS = ILC_SEATS;
constexpr uint32_t ACTIVE_SEATS = ILC_ACTIVE_SEATS_MAX;
static_assert(ACTIVE_SEATS >= 2 && ACTIVE_SEATS <= SEATS, "seat cap");
constexpr int8_t NO_SEAT = -1;

// member[0] is P1's; a seat without a character or not in session holds MEMBER_NONE.
struct identity {
    uint16_t member[SEATS];
    uint8_t in_session;
    uint8_t reserved[7];
};
static_assert(sizeof(identity) == 16, "identity layout");

bool same_identity(const identity& a, const identity& b);
identity make_identity(uint16_t p1, const uint16_t* guests, uint32_t guest_count, uint8_t in_session);

bool member_in_layout(uint16_t member, const uint16_t* layout);  // first four entries
bool member_in_both(uint16_t member, const uint16_t* current, const uint16_t* ui);

// The native leader if it is a named non-Esper member in both layouts and no guest's character; else P1's assignment.
uint16_t p1_member_now(const identity& id, const uint16_t* current, const uint16_t* ui, uint32_t leader);

// Keeps every seat whose character remains, gives a displaced seat P1's former character, fills the rest in native
// order. False without a regular character in both layouts.
bool resolve_identity(const identity& configured, const uint16_t* current, const uint16_t* ui, uint32_t leader,
                      identity* out);
// A seat being filled takes prefer->member[s] when free. prefer may be null.
bool resolve_identity_prefer(const identity& configured, const identity* prefer, const uint16_t* current,
                             const uint16_t* ui, uint32_t leader, identity* out);
// False when nothing must change: summon, cutscene, load, open menu, layouts disagree, non-regular leader, same identity.
bool identity_from_party(const identity& current_identity, const world_sample& w, identity* out);
bool identity_from_party_prefer(const identity& current_identity, const identity* prefer, const world_sample& w,
                                identity* out);

// MEMBER_NONE without a coherent Esper formation.
uint16_t summoned_esper(const uint16_t* current, const uint16_t* ui);
int8_t summon_owner_seat(const identity& id, const uint16_t* current, const uint16_t* ui, uint32_t leader);
// P1 is down and the game promoted a guest's character to leader: that seat, or NO_SEAT.
int8_t ko_promoted_seat(const identity& id, uint32_t leader, tri p1_alive, bool p1_present);

enum world_reason : uint8_t {
    WR_UNAVAILABLE = 1,       // title, boot, game over screen
    WR_P1_ABSENT = 2,         // not in both party layouts
    WR_P1_NOT_MATERIALIZED = 3,
    WR_LOCATION_SETTLING = 4, // a load is finishing
    WR_NO_GUEST = 5,
    WR_FIELD = 6,
    WR_MENU = 7,
    WR_MODAL = 8,
    WR_TOWN = 9,
    WR_CHOCOBO = 10,
    WR_CUTSCENE = 11,
    WR_SUMMON = 12,
    WR_P1_NOT_LEADER = 13,
};

struct world_view {
    uint8_t loading;          // P1 (or the summoner) not structurally present: nothing may act
    uint8_t cutscene;         // present but no control, menu or modal
    uint8_t p1_gameplay;
    uint8_t gameplay;
    uint8_t p1_is_leader;
    uint8_t p1_menu;
    uint8_t movement;         // no menu, no modal, control on
    uint8_t camera;
    uint8_t guest_menu[SEATS];  // index 0 unused
    int8_t summon_seat;       // NO_SEAT or the summoner's seat
    int8_t leader_seat;       // or NO_SEAT
    uint8_t reason;
    uint8_t signature_valid;
    uint16_t p1_member;
    uint16_t reserved;
    uint32_t location;        // LOCATION_NONE without one
    uint64_t battle_state;    // the signature's other half
};
static_assert(sizeof(world_view) == 32, "world_view layout (host tests read it)");

// materialized: party actors the scan found, -1 when unknown.
void evaluate_world(const identity& id, const world_sample& w, int32_t materialized, world_view* out);

// Coherent signature, not loading, no cutscene.
bool world_valid(const world_view& v);

// Native boundaries: no menu, no modal, no load, no cutscene.
bool guest_may_move(const world_view& v, const identity& id, const world_sample& w, uint32_t present_seats);
bool p1_may_move(const world_view& v, const world_sample& w);

struct lifecycle {
    uint8_t logical;
    uint8_t movement;
    uint8_t shared_camera;
    uint8_t reserved;
};
// A KO guest keeps the session; an unknown sample neither proves nor removes anything.
lifecycle lifecycle_gates(bool enabled, tri p1_alive, const tri* guest_alive, const bool* guest_present,
                          uint32_t guests);

struct steer_facts {
    uint8_t enabled;          // co-op movement on and the seat under manual control
    int8_t alive;             // tri
    uint8_t actor_present;
    uint8_t identity_current; // the seat's character did not change this pass
    uint8_t layout_coherent;  // in both layouts
    uint8_t allow_leader;     // a KO promotion made it leader on purpose
    uint16_t member;          // MEMBER_NONE: no character
    uint32_t leader;          // 0xFFFF none
};
bool seat_steers(const steer_facts& f);

// Keeps the current steerer through one gap (unknown actor mapping or one torn status sample), same seat, character
// and world only.
struct owner_ref {
    uint16_t member;          // MEMBER_NONE: none
    uint16_t reserved;
    uint32_t world_epoch;
};
bool keep_through_mapping_gap(bool mapping_unknown, bool coop_active, bool manual, owner_ref current,
                              uint16_t seat_member, uint32_t leader, uint32_t world_epoch, bool allow_leader);
bool keep_through_status_gap(tri alive, bool coop_active, bool manual, owner_ref current, bool candidate_is_current,
                             uint16_t seat_member, uint32_t leader, uint32_t world_epoch, bool allow_leader);

// Survives only if the character did not change, is still in both layouts and the actor was not proved gone.
bool cache_survives(bool member_changed, uint16_t member, const uint16_t* current, const uint16_t* ui,
                    tri actor_valid);

bool guests_master(bool base, uint32_t owned_seats);

// Under a custom Wait menu steering may continue while input is held still.
struct movement_flags {
    uint8_t ownership;
    uint8_t input;
    uint8_t reserved[2];
};
movement_flags movement_control(bool lifecycle_movement, bool session_movement, bool custom_wait, bool active_mode);

bool camera_gate(bool lifecycle_camera, bool session_camera, bool gameplay, bool loading, bool interaction_owner);
struct reacquire {
    uint8_t active;
    uint8_t pending;
    uint16_t reserved;
    uint32_t ready_samples;
};
constexpr uint32_t CAMERA_READY_SAMPLES = 3;
reacquire camera_reacquire(bool requested, bool was_requested, reacquire previous, bool native_ready,
                           uint32_t required = CAMERA_READY_SAMPLES);
bool camera_positions_ready(const float* xyz, uint32_t count);

// Every active actor gave a coherent dead sample; an unknown sample never counts (it may be rebuilding).
bool party_down(const tri* alive, uint32_t count);

}
