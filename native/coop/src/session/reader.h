// Fault-safe game reads for one session pass on one thread; a failed read is UNKNOWN, never a fact.
// Aligned scalars use one load of their width so a concurrent write reads old or new, never a mix.
// Checked regions are cached for the pass.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "session/game_facts.h"

namespace ilc::session {

class game_reader {
public:
    explicit game_reader(uintptr_t image_base) : base_(image_base) {}

    bool read(uintptr_t address, void* out, size_t count);

    uintptr_t global(uintptr_t va) const { return base_ + (va - facts::IMAGE_VA); }

    bool u8(uintptr_t address, uint8_t* out) { return load(address, out, 1); }
    bool u16(uintptr_t address, uint16_t* out) { return load(address, out, 2); }
    bool u32(uintptr_t address, uint32_t* out) { return load(address, out, 4); }
    bool u64(uintptr_t address, uint64_t* out) { return load(address, out, 8); }
    bool ptr(uintptr_t address, uintptr_t* out)
    {
        uint64_t v = 0;
        const bool ok = load(address, &v, 8);
        *out = ok ? static_cast<uintptr_t>(v) : 0;
        return ok;
    }

    uint32_t single_loads() const { return single_loads_; }

    uint32_t reads() const { return reads_; }
    uint32_t failures() const { return failures_; }
    uint32_t region_queries() const { return queries_; }

private:
    static constexpr uint32_t CACHE = 8;
    struct region {
        uintptr_t begin;
        uintptr_t end;
    };
    bool cached(uintptr_t address, size_t count) const;
    bool checked_region(uintptr_t address, size_t count);  // cached, or queried now and cached
    bool load(uintptr_t address, void* out, size_t width);  // one aligned access of that width, else read()

    uintptr_t base_;
    region cache_[CACHE] = {};
    uint32_t cache_used_ = 0;
    uint32_t cache_next_ = 0;
    uint32_t reads_ = 0;
    uint32_t failures_ = 0;
    uint32_t queries_ = 0;
    uint32_t single_loads_ = 0;
};

}
