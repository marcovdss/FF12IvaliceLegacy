// Fail-open detour template. record_slot<T>: one co-op-thread writer, a seqlock whose sequence only grows; readers
// copy and discard torn copies. fail_open re-checks subsystem_live and the record's epoch, else RUN_ORIGINAL.
// An epoch match is not a valid world: Bodies touching world objects must check GATE_WORLD. Isolation, TW-01 and the
// camera rows are documented exceptions. Mid-function Bodies never call game functions; call-row Bodies may.
// The stub does not save YMM upper halves, so mid-function Bodies must not call UCRT string functions (AVX), and records
// read there must stay small enough that the fixed-size memcpy is inlined.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <type_traits>

#include "patch/patch_engine.h"

namespace ilc::patch {

struct record_head {
    uint32_t epoch;       // must equal the dispatcher's sample
    uint32_t flags;       // subsystem-defined
    uint64_t generation;
};

template <typename T>
struct record_slot {
    static_assert(std::is_trivially_copyable_v<T>, "records are copied as bytes");
    static_assert(sizeof(T) <= 640, "records are copied onto a game thread's stack");

    // Grows by 2 per write and is never reset, so a reader preempted across any number of writes sees a change.
    // `valid` is written inside the same seqlock: 0 = never published or withdrawn.
    volatile uint32_t seq;
    volatile uint32_t valid;
    T value;

    // Single writer: the co-op thread.
    void publish(const T& next)
    {
        const uint32_t odd = begin_write();
        __builtin_memcpy(const_cast<T*>(&value), &next, sizeof(T));
        valid = 1;
        end_write(odd);
    }

    // Readers fall back to stock.
    void withdraw()
    {
        const uint32_t odd = begin_write();
        valid = 0;
        end_write(odd);
    }

    // Any thread, wait-free. False if never published, withdrawn or torn.
    bool read(T& out) const
    {
        const uint32_t first = __atomic_load_n(&seq, __ATOMIC_ACQUIRE);
        if ((first & 1u) != 0) {
            return false;
        }
        const uint32_t ok = valid;
        __builtin_memcpy(&out, const_cast<const T*>(&value), sizeof(T));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        return __atomic_load_n(&seq, __ATOMIC_RELAXED) == first && ok == 1;
    }

private:
    uint32_t begin_write()
    {
        const uint32_t odd = (seq + 1u) | 1u;  // seq + 1; odd even if it was not
        __atomic_store_n(&seq, odd, __ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        return odd;
    }

    void end_write(uint32_t odd)
    {
        __atomic_store_n(&seq, odd + 1u, __ATOMIC_RELEASE);
    }
};

template <typename Record, record_slot<Record>& Slot, int32_t (*Body)(ctx*, const Record&)>
int32_t fail_open(ctx* c, uint32_t epoch)
{
    static_assert(offsetof(Record, head) == 0, "a record starts with its record_head");
    const uint32_t row = static_cast<uint32_t>(c->index);  // dispatch has checked it
    if (row >= SITE_COUNT || !subsystem_live(SITES[row].subsystem)) {
        note_declined(row);
        return RUN_ORIGINAL;
    }
    Record copy;
    if (!Slot.read(copy) || copy.head.epoch != epoch || copy.head.epoch == 0) {
        note_declined(row);
        return RUN_ORIGINAL;
    }
    return Body(c, copy);
}

}
