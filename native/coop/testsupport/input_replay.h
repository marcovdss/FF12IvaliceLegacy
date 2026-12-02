// Host tests only. Scripted device worlds (with failures: unreadable info, failed open/read/update, omission, reorder),
// a recorder that transcribes every call, and transcript replay where a mismatched call fails closed.
#pragma once

#include <stdint.h>

#include "input/input_api.h"

namespace ilc::input::test {

inline constexpr uint32_t WORLD_SDL_MAX = 24;

struct world_sdl_device {
    int32_t instance_id;
    uint8_t guid[16];
    uint8_t is_controller;
    uint8_t info_fails;   // a broken virtual device
    uint8_t open_fails;
    uint8_t attached;
    uint8_t read_fails;
    uint8_t omitted;      // left out of enumeration while still attached
    uint8_t reserved[2];
    char path[SDL_PATH_MAX];
    char name[SDL_NAME_MAX];
    sdl_reading reading;
};

struct world_state {
    uint32_t xinput_rc[4];
    xinput_reading xinput[4];
    uint32_t sdl_count;
    world_sdl_device sdl[WORLD_SDL_MAX];
    uint32_t pump_fails;
    uint32_t count_fails;
    int32_t reorder_open;  // open(i) opens enumerated index (i + reorder_open) mod n
};

world_state& world();
void world_reset();
uint32_t world_open_handles();  // opened and not yet closed

xinput_api* world_xinput();
sdl_api* world_sdl();

// Either may be null.
void recorder_begin(xinput_api* xinput, sdl_api* sdl, xinput_api** out_xinput, sdl_api** out_sdl);
uint32_t recorder_size();
uint32_t recorder_copy(void* out, uint32_t cap);

// The transcript is copied.
bool transcript_begin(const void* data, uint32_t size, xinput_api** out_xinput, sdl_api** out_sdl);
uint32_t transcript_mismatches();
uint32_t transcript_remaining();
uint32_t transcript_record_bytes();

}
