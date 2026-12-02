// Pure planning of character control and release; callers execute effects after rechecking the token.
// A token names one incarnation and is compared whole: pointers are reused after a load.
// A released character returns to the game's follower logic: at most RELEASE_ATTEMPTS requests, each confirmed by a
// later sample. One that cannot follow yet (KO, stone, leader, mid-action) waits without spending attempts.
#pragma once

#include <stdint.h>

#include "session/policy.h"

namespace ilc::session {

struct owner_token {
    uint8_t seat;              // 0..ACTIVE_SEATS-1
    uint8_t reserved0;
    uint16_t member;
    uint32_t actor_generation; // see generation_tracker
    uint32_t world_epoch;
    uint32_t handle;           // 0 = not known
    uint64_t actor;
    uint64_t phys;
};
static_assert(sizeof(owner_token) == 32, "owner_token layout (host tests build it)");

bool same_token(const owner_token& a, const owner_token& b);
// Whichever seat holds it.
bool same_incarnation(const owner_token& a, const owner_token& b);

constexpr int32_t NONE_I32 = -1;  // "not read" for the fields below

struct follower_sample {
    owner_token of;            // lookup key
    owner_token token;         // differs when a new incarnation took its place
    uint64_t sample;           // monotonic per pass
    uint8_t available;         // action fields were read for exactly this incarnation
    int8_t alive;              // tri
    uint8_t materialized;      // the actor is (or may still be) this incarnation
    uint8_t layout_coherent;
    uint8_t cutscene;          // a cutscene or load blocks every request
    int8_t command_blocked;    // tri: a status the game refuses commands under
    uint8_t follows_list;      // attached to a native follower list
    uint8_t reserved0;
    uint32_t leader;           // 0xFFFF none / unknown
    int32_t action_state;
    int64_t target;
    int32_t action;
    int32_t descriptor_action;
};
static_assert(sizeof(follower_sample) == 104, "follower_sample layout (host tests build it)");

bool sample_confirms_follow(const follower_sample& s);  // the game already treats it as a follower
bool sample_allows_request(const follower_sample& s);   // idle, untargeted, ready to be asked
bool sample_cancels(const follower_sample& s);          // gone from this world

constexpr uint32_t RELEASE_ATTEMPTS = 4;
constexpr uint64_t RELEASE_RETRY_MS = 100;
constexpr uint64_t RELEASE_WINDOW_MS = 1000;

struct release_intent {
    owner_token token;
    uint64_t created_ms;
    uint64_t deadline_ms;
    uint64_t next_attempt_ms;
    uint64_t requested_sample;  // valid when has_request
    uint32_t attempts;
    uint8_t has_request;
    uint8_t waiting;            // no attempt is spent while it holds
    uint8_t reserved[2];
};
static_assert(sizeof(release_intent) == 72, "release_intent layout (host tests build it)");

constexpr uint32_t INTENTS_MAX = 8;  // one per incarnation; more than the party can hold

struct ownership {
    owner_token owner[SEATS];
    uint8_t has_owner[SEATS];
    uint32_t intent_count;
    release_intent intent[INTENTS_MAX];
};
static_assert(sizeof(ownership) == 128 + 8 + 72 * INTENTS_MAX, "ownership layout (host tests build it)");

enum effect_kind : uint8_t {
    FX_RELEASE = 1,        // publish the old seat's character as not steered
    FX_CLEAR = 2,          // loot, HUD slot, interaction entry
    FX_ASK_FOLLOW = 3,     // game-thread job
    FX_ACQUIRE = 4,        // revalidate the token first
    FX_FOLLOW_CONFIRMED = 5,
    FX_FOLLOW_ABANDONED = 6,
};

enum effect_reason : uint8_t {
    WHY_NONE = 0,
    WHY_TRANSFER = 1,       // ACQUIRE of an incarnation another seat just released
    WHY_WORLD = 2,
    WHY_GENERATION = 3,
    WHY_INELIGIBLE = 4,     // cutscene, reserve, layout change
    WHY_ALREADY_FOLLOWING = 5,
    WHY_ACCEPTED = 6,       // a later sample shows the follow took
    WHY_BOUNDED = 7,        // attempts or window used up
    WHY_ELIGIBLE = 8,
    WHY_SHUTDOWN = 9,
    WHY_BOUNDARY = 10,
};

struct effect {
    uint8_t kind;
    uint8_t reason;
    uint8_t reserved[6];
    owner_token token;
};
static_assert(sizeof(effect) == 40, "effect layout");

constexpr uint32_t EFFECTS_MAX = 48;
struct effect_list {
    uint32_t count;
    uint32_t dropped;  // never expected: bounded by seats and intents
    effect item[EFFECTS_MAX];
};

struct sample_set {
    const follower_sample* items;
    uint32_t count;
    const follower_sample* find(const owner_token& incarnation) const;
};

// Every old character is released and cleared before any new one is acquired.
void plan_ownership(ownership& state, const owner_token* desired, const uint8_t* has_desired, const uint8_t* eligible,
                    const sample_set& samples, uint64_t now_ms, uint32_t world_epoch, effect_list& out);
void advance_intents(ownership& state, const sample_set& samples, uint64_t now_ms, uint32_t world_epoch,
                     effect_list& out);
void end_intents(ownership& state, uint8_t reason, effect_list& out);
// Revalidation failed: drop it; a transfer gets its release intent back.
void refuse_acquire(ownership& state, const owner_token& token, bool restore_intent, uint64_t now_ms);

// A new number after every invalid stretch or change of coherent world. 0 = no world yet.
struct world_epochs {
    uint32_t epoch;
    uint8_t invalid_since;  // since the last valid one
    uint8_t has_signature;
    uint8_t reserved[2];
    uint64_t sig_a;
    uint64_t sig_b;
    uint32_t observe(bool valid, uint64_t a, uint64_t b);
};

// A pointer, physics or non-zero handle change, a return from reserve, or a new world starts an incarnation;
// a transient scan gap does not.
constexpr uint32_t GENERATION_MEMBERS = 16;  // seats only ever hold regulars 0..5
struct generation_tracker {
    struct entry {
        uint64_t actor;
        uint64_t phys;
        uint32_t handle;
        uint32_t generation;
        uint32_t next;       // last generation handed out
        uint32_t epoch;
        uint8_t known;
        uint8_t present;     // at the last observation
        int8_t alive;        // tri
        uint8_t reserved[5];
    };
    entry e[GENERATION_MEMBERS];
    // False when the party id has no slot, is absent, or the actor or physics pointer is missing.
    bool observe(uint8_t seat, uint16_t member, uint64_t actor, uint64_t phys, uint32_t handle, uint32_t world_epoch,
                 tri alive, bool present, owner_token* out);
};

}
