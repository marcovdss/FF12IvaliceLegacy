// Host-test builds only (ILC_LOOPBACK_CODEC): records crossing the network seam are encoded by value bytes and decoded
// with padding poisoned, so a consumer reading padding or producer memory behaves differently. Shipped DLL: no-ops.
#pragma once

#include <stdint.h>

#if defined(ILC_LOOPBACK_CODEC)

#include <string.h>

namespace ilc::loopback {

enum family : uint32_t {
    FAM_FRAME = 0,         // input service tick
    FAM_ACTION = 1,        // input service tick
    FAM_CONTROL_VIEW = 2,  // input service tick
    FAM_COMMAND = 3,       // post_command
    FAM_EVENT = 4,         // drain_events
    FAM_SNAPSHOT = 5,      // hud::hud_snapshot
    FAM_MENU_VIEW = 6,     // hud::menus_draw::menu_view
    FAM_ROWS = 7,          // hud::party_rows::rows_record
    FAM_TI_VIEW = 8,       // hud::target_info::view
    FAM_LOG_VIEW = 9,      // hud::battle_log::view
    FAM_COUNT
};

bool on();
// value_mask[i] != 0 marks value bytes; padding is poisoned on decode.
void roundtrip_bytes(uint32_t fam, void* object, const uint8_t* value_mask, uint32_t size);
// Built once from an all-ones probe object with its padding cleared.
void build_mask(uint8_t* mask, uint8_t* probe, uint32_t size);

template <typename T>
const uint8_t* value_mask()
{
    static uint8_t mask[sizeof(T)];
    static volatile uint32_t built = 0;
    if (__atomic_load_n(&built, __ATOMIC_ACQUIRE) == 0) {
        alignas(T) static uint8_t probe[sizeof(T)];  // every builder writes the same bytes: a race is harmless
        memset(probe, 0xFF, sizeof(T));
        __builtin_clear_padding(reinterpret_cast<T*>(probe));
        build_mask(mask, probe, sizeof(T));
        __atomic_store_n(&built, 1u, __ATOMIC_RELEASE);
    }
    return mask;
}

template <typename T>
inline void roundtrip(uint32_t fam, T& object)
{
    if (on()) {
        roundtrip_bytes(fam, &object, value_mask<T>(), sizeof(T));
    }
}

}

// In place: an output the producer does not read back.
#define ILC_LOOPBACK(fam, object) ::ilc::loopback::roundtrip(::ilc::loopback::fam, object)
#define ILC_LOOPBACK_EACH(fam, array, count)                         \
    do {                                                             \
        for (uint32_t ilc_lb_i = 0; ilc_lb_i < (count); ++ilc_lb_i) { \
            ILC_LOOPBACK(fam, (array)[ilc_lb_i]);                    \
        }                                                            \
    } while (0)
// Stack copy: small records, any thread.
#define ILC_LOOPBACK_COPY(T, fam, in, name) \
    T name##_loopback = (in);               \
    ILC_LOOPBACK(fam, name##_loopback);     \
    const T& name = name##_loopback
// Static buffer: large records with one writer thread.
#define ILC_LOOPBACK_COPY_STATIC(T, fam, in, name)                       \
    static T name##_loopback;                                            \
    memcpy(static_cast<void*>(&name##_loopback), &(in), sizeof(T));      \
    ILC_LOOPBACK(fam, name##_loopback);                                  \
    const T& name = name##_loopback
// Static buffer, one writer thread.
#define ILC_LOOPBACK_ARRAY(T, fam, array, count, name)                         \
    static T name##_loopback[count];                                           \
    memcpy(static_cast<void*>(name##_loopback), (array), sizeof(T) * (count)); \
    ILC_LOOPBACK_EACH(fam, name##_loopback, count);                            \
    const T* const name = name##_loopback

#else  // the shipped DLL: no codec

#define ILC_LOOPBACK(fam, object) ((void)0)
#define ILC_LOOPBACK_EACH(fam, array, count) ((void)0)
#define ILC_LOOPBACK_COPY(T, fam, in, name) const T& name = (in)
#define ILC_LOOPBACK_COPY_STATIC(T, fam, in, name) const T& name = (in)
#define ILC_LOOPBACK_ARRAY(T, fam, array, count, name) const T* const name = (array)

#endif
