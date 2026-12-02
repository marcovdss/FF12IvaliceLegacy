// Ivalice Together patches the same game code and must never share the process. An undecided check counts as present.
// Read-only: nothing is created or kept open.
#pragma once

#include <stdint.h>

namespace ilc::boot {

enum together_marker : uint32_t {
    TOGETHER_FILE_MODULE = 1u << 0,
    TOGETHER_FILE_RUNTIME = 1u << 1,
    TOGETHER_FILE_CONFIGURATOR = 1u << 2,
    TOGETHER_MODULE_LOADED = 1u << 3,
    TOGETHER_MUTEX_MODULE = 1u << 4,
    TOGETHER_MUTEX_SUPERVISOR = 1u << 5,
    TOGETHER_REGION_PRIMARY = 1u << 6,
    TOGETHER_REGION_INTERACTION = 1u << 7,
    TOGETHER_REGION_DAMAGE = 1u << 8,
    TOGETHER_INSTALL_MARKER = 1u << 9,
    TOGETHER_BLOCKING = 0x3FFu,
    TOGETHER_RESIDUE_DATA = 1u << 16,
    TOGETHER_RESIDUE_MENU = 1u << 17,
    TOGETHER_RESIDUE = TOGETHER_RESIDUE_DATA | TOGETHER_RESIDUE_MENU,
    TOGETHER_UNCERTAIN = 1u << 31,  // some check failed and was counted as present
};

enum marker_kind : uint32_t {
    MARKER_FILE = 1,      // text = path relative to the x64 folder
    MARKER_MODULE = 2,    // text = module file name
    MARKER_MUTEX = 3,     // text = mutex name prefix; the process id follows in decimal
    MARKER_REGION = 4,    // text = 8 magic bytes at `offset` from a 64 KiB-aligned allocation base
};

struct marker {
    uint32_t kind;
    uint32_t bit;
    uint32_t offset;    // MARKER_REGION only
    const char* text;   // ASCII
};

// Host tests build each marker from the table.
uint32_t marker_count();
const marker* marker_at(uint32_t index);

// x64_dir without trailing separator; pid: the process the mutex names use. Returns together_marker bits.
uint32_t detect_together(const wchar_t* x64_dir, uint32_t pid);

}
