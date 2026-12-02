// Exports the FF12 External File Loader looks up in x64/modules; all optional. FF12HgetVer and FF12HgetName right after
// LoadLibrary, FF12Hinit on the main thread before WinMain (loader lock released), FF12HinitDone on the watcher thread,
// FF12Hcleanup at exit but not on a crash. ilc_efl_version is 12 bytes via hidden pointer: return RCX in RAX.
#pragma once

#include <stdint.h>

struct ilc_efl_version {
    uint32_t major;
    uint32_t minor;
    uint32_t patch;
};

static_assert(sizeof(struct ilc_efl_version) == 12, "ilc_efl_version layout");

extern "C" {
struct ilc_efl_version FF12HgetVer(void);
const char* FF12HgetName(void);
void FF12Hinit(void);
void FF12HinitDone(void);
void FF12Hcleanup(void);
}
