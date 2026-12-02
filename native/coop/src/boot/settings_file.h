// Reads module.enabledAtStart from scripts/config/IvaliceLegacy/coop.json once at FF12Hinit, with full sharing.
// Missing file or key: native default; any other failure: Off.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc::boot {

enum settings_outcome : uint32_t {
    SETTINGS_ON = 0,
    SETTINGS_OFF = 1,
    SETTINGS_UNREADABLE = 2,
    SETTINGS_INVALID = 3,
};

enum settings_invalid : uint32_t {
    INVALID_SYNTAX = 1,
    INVALID_SCHEMA = 2,
    INVALID_NEWER_SCHEMA = 3,
    INVALID_VALUE = 4,
};

struct settings_switch {
    uint32_t outcome;    // settings_outcome
    uint32_t detail;     // Win32 error (UNREADABLE) or settings_invalid (INVALID)
    bool defaulted;      // the file or the key was missing
};

constexpr size_t SETTINGS_MAX_BYTES = 1u << 20;
constexpr uint32_t SETTINGS_SCHEMA_MAX = 2;   // store.lua M.SCHEMA

// default_on: ilc_settings.module_enabled_at_start.
settings_switch read_module_switch(const wchar_t* x64_dir, bool default_on);

// The same rules on a buffer.
settings_switch parse_module_switch(const char* text, size_t size, bool default_on);

}
