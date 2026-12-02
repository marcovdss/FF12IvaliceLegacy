// Game archive reader for the menu backdrop builder (see map_reader.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "overlay/map_reader.h"

#include <string.h>

#include "overlay/map_inflate.h"

namespace ilc::overlay::map_reader {
namespace {

constexpr size_t COMMIT_STEP = 1u << 20;
constexpr size_t PATH_MAX_BYTES = 512;

uint32_t le32(const uint8_t* p)
{
    uint32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

uint64_t le64(const uint8_t* p)
{
    uint64_t v = 0;
    memcpy(&v, p, 8);
    return v;
}

uint16_t le16(const uint8_t* p)
{
    uint16_t v = 0;
    memcpy(&v, p, 2);
    return v;
}

constexpr uint32_t MD5_K[64] = {
    0xd76aa478u, 0xe8c7b756u, 0x242070dbu, 0xc1bdceeeu, 0xf57c0fafu, 0x4787c62au, 0xa8304613u, 0xfd469501u,
    0x698098d8u, 0x8b44f7afu, 0xffff5bb1u, 0x895cd7beu, 0x6b901122u, 0xfd987193u, 0xa679438eu, 0x49b40821u,
    0xf61e2562u, 0xc040b340u, 0x265e5a51u, 0xe9b6c7aau, 0xd62f105du, 0x02441453u, 0xd8a1e681u, 0xe7d3fbc8u,
    0x21e1cde6u, 0xc33707d6u, 0xf4d50d87u, 0x455a14edu, 0xa9e3e905u, 0xfcefa3f8u, 0x676f02d9u, 0x8d2a4c8au,
    0xfffa3942u, 0x8771f681u, 0x6d9d6122u, 0xfde5380cu, 0xa4beea44u, 0x4bdecfa9u, 0xf6bb4b60u, 0xbebfbc70u,
    0x289b7ec6u, 0xeaa127fau, 0xd4ef3085u, 0x04881d05u, 0xd9d4d039u, 0xe6db99e5u, 0x1fa27cf8u, 0xc4ac5665u,
    0xf4292244u, 0x432aff97u, 0xab9423a7u, 0xfc93a039u, 0x655b59c3u, 0x8f0ccc92u, 0xffeff47du, 0x85845dd1u,
    0x6fa87e4fu, 0xfe2ce6e0u, 0xa3014314u, 0x4e0811a1u, 0xf7537e82u, 0xbd3af235u, 0x2ad7d2bbu, 0xeb86d391u,
};
constexpr uint8_t MD5_R[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                               5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                               4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                               6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};

uint32_t rotl(uint32_t v, uint32_t s) { return (v << s) | (v >> (32 - s)); }

void md5_block(uint32_t h[4], const uint8_t* blk)
{
    uint32_t m[16];
    for (uint32_t i = 0; i < 16; ++i) {
        m[i] = le32(blk + 4 * i);
    }
    uint32_t a = h[0];
    uint32_t b = h[1];
    uint32_t c = h[2];
    uint32_t d = h[3];
    for (uint32_t i = 0; i < 64; ++i) {
        uint32_t f = 0;
        uint32_t g = 0;
        if (i < 16) {
            f = (b & c) | (~b & d);
            g = i;
        } else if (i < 32) {
            f = (d & b) | (~d & c);
            g = (5 * i + 1) & 15u;
        } else if (i < 48) {
            f = b ^ c ^ d;
            g = (3 * i + 5) & 15u;
        } else {
            f = c ^ (b | ~d);
            g = (7 * i) & 15u;
        }
        const uint32_t t = d;
        d = c;
        c = b;
        b = b + rotl(a + f + MD5_K[i] + m[g], MD5_R[i]);
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
}

bool cancelled(const archive& a) { return a.cancel != nullptr && a.cancel(a.cancel_ctx); }

void md5_into(const uint8_t* p, size_t n, uint8_t digest[16]);

// Host-test faults only; zero in the game.
uint64_t g_corrupt_at = UINT64_MAX;
uint8_t g_corrupt_mask = 0;
uint32_t g_fail_call = 0;
uint32_t g_calls = 0;
uint32_t g_trace_on = 0;
uint32_t g_trace[1024];
uint32_t g_trace_n = 0;

// A lower-case copy; false for a non-ASCII byte or a path that does not fit.
bool lower_path(const char* path, size_t len, char* out)
{
    if (len == 0 || len >= PATH_MAX_BYTES) {
        return false;
    }
    for (size_t k = 0; k < len; ++k) {
        const uint8_t c = static_cast<uint8_t>(path[k]);
        if (c >= 0x80 || c == 0) {
            return false;
        }
        out[k] = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    }
    return true;
}

uint32_t block_length(const archive& a, uint64_t entry_index)
{
    const uint32_t v = le16(a.header + a.block_base + 2 * entry_index);
    return v != 0 ? v : BLOCK_BYTES;
}

bool read_at(archive& a, uint64_t at, uint8_t* dst, uint32_t n)
{
    LARGE_INTEGER pos;
    pos.QuadPart = static_cast<LONGLONG>(at);
    if (!SetFilePointerEx(a.file, pos, nullptr, FILE_BEGIN)) {
        return false;
    }
    uint32_t got_all = 0;
    while (got_all < n) {
        DWORD got = 0;
        if (ReadFile(a.file, dst + got_all, n - got_all, &got, nullptr) == 0 || got == 0) {
            return false;
        }
        got_all += got;
    }
    a.bytes_read += n;
    return true;
}

// The header read in STAGE_BYTES pieces (cancellable), its MD5 checked, then the path index.
uint32_t load_index(archive& a, index& x)
{
    uint8_t head[16];
    if (!read_at(a, 0, head, 16)) {
        return RD_IO;
    }
    const uint32_t header_size = le32(head + 4);
    const uint64_t count = le64(head + 8);
    if (memcmp(head, "SRYK", 4) != 0 || header_size < 16 || header_size > HEADER_MAX || count >= COUNT_MAX ||
        header_size > a.file_size - 16) {
        return RD_HEADER;
    }
    uint32_t slots = 1024;
    while (slots < 2 * count) {
        slots <<= 1;
    }
    const size_t region = static_cast<size_t>(header_size) + 16 + static_cast<size_t>(slots) * 4;
    x.region = static_cast<uint8_t*>(VirtualAlloc(nullptr, region, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (x.region == nullptr) {
        return RD_MEMORY;
    }
    x.region_size = region;
    uint8_t* h = x.region;
    for (uint32_t at = 0; at < header_size;) {
        if (cancelled(a)) {
            return RD_CANCELLED;
        }
        const uint32_t n = header_size - at < STAGE_BYTES ? header_size - at : STAGE_BYTES;
        if (!read_at(a, at, h + at, n)) {
            return RD_IO;
        }
        at += n;
    }
    uint8_t sum[16];
    if (!read_at(a, a.file_size - 16, sum, 16)) {
        return RD_IO;
    }
    uint8_t digest[16];
    md5_into(h, header_size, digest);
    if (memcmp(digest, sum, 16) != 0) {
        return RD_HEADER;
    }
    const uint64_t record_base = 16 + 16 * count;
    const uint64_t name_base = record_base + 32 * count;
    if (name_base + 4 > header_size) {
        return RD_HEADER;
    }
    const uint32_t name_size = le32(h + name_base);
    if (name_size < 4 || name_size > header_size - name_base) {
        return RD_HEADER;
    }
    x.header_size = header_size;
    x.count = static_cast<uint32_t>(count);
    x.record_base = static_cast<uint32_t>(record_base);
    x.names_at = static_cast<uint32_t>(name_base + 4);
    x.names_size = name_size - 4;
    x.block_base = static_cast<uint32_t>(name_base + name_size);
    x.block_entries = (header_size - x.block_base) / 2;
    const size_t slots_at = (static_cast<size_t>(header_size) + 15u) & ~static_cast<size_t>(15u);
    x.slots = reinterpret_cast<uint32_t*>(x.region + slots_at);
    x.slot_mask = slots - 1;
    for (uint32_t i = 0; i < x.count; ++i) {
        if ((i & 0xFFFFu) == 0 && cancelled(a)) {
            return RD_CANCELLED;
        }
        const uint8_t* key = h + 16 + 16 * static_cast<size_t>(i);
        uint32_t s = le32(key) & x.slot_mask;
        for (;;) {
            const uint32_t v = x.slots[s];
            if (v == 0 || memcmp(h + 16 + 16 * static_cast<size_t>(v - 1), key, 16) == 0) {
                x.slots[s] = i + 1;   // a repeated hash keeps the last record, as a dict does
                break;
            }
            s = (s + 1) & x.slot_mask;
        }
    }
    return RD_OK;
}

}  // namespace

void md5(const uint8_t* p, size_t n, uint8_t digest[16]) { md5_into(p, n, digest); }

namespace {

void md5_into(const uint8_t* p, size_t n, uint8_t digest[16])
{
    uint32_t h[4] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u};
    const uint64_t bits = static_cast<uint64_t>(n) * 8u;
    while (n >= 64) {
        md5_block(h, p);
        p += 64;
        n -= 64;
    }
    uint8_t tail[128] = {};
    memcpy(tail, p, n);
    tail[n] = 0x80;
    const size_t total = n < 56 ? 64 : 128;
    memcpy(tail + total - 8, &bits, 8);
    md5_block(h, tail);
    if (total == 128) {
        md5_block(h, tail + 64);
    }
    memcpy(digest, h, 16);
}

}  // namespace

bool arena_init(arena& a, size_t cap)
{
    a = arena{};
    cap = (cap + COMMIT_STEP - 1) & ~(COMMIT_STEP - 1);
    void* base = VirtualAlloc(nullptr, cap, MEM_RESERVE, PAGE_NOACCESS);
    if (base == nullptr) {
        return false;
    }
    a.base = static_cast<uint8_t*>(base);
    a.cap = cap;
    return true;
}

void* arena_alloc(arena& a, size_t n)
{
    if (a.base == nullptr) {
        return nullptr;
    }
    const size_t at = (a.used + 15u) & ~static_cast<size_t>(15u);
    if (at > a.cap || n > a.cap - at) {
        return nullptr;
    }
    const size_t end = at + n;
    if (end > a.committed) {
        const size_t want = (end + COMMIT_STEP - 1) & ~(COMMIT_STEP - 1);
        if (VirtualAlloc(a.base + a.committed, want - a.committed, MEM_COMMIT, PAGE_READWRITE) == nullptr) {
            return nullptr;
        }
        a.committed = want;
    }
    a.used = end;
    if (end > a.peak) {
        a.peak = end;
    }
    return a.base + at;
}

void* arena_zalloc(arena& a, size_t n)
{
    void* p = arena_alloc(a, n);
    if (p != nullptr) {
        memset(p, 0, n);
    }
    return p;
}

void arena_reset(arena& a, size_t mark)
{
    if (mark <= a.used) {
        a.used = mark;
    }
}

void arena_fini(arena& a)
{
    if (a.base != nullptr) {
        VirtualFree(a.base, 0, MEM_RELEASE);
    }
    a = arena{};
}

void index_free(index& x)
{
    if (x.region != nullptr) {
        VirtualFree(x.region, 0, MEM_RELEASE);
    }
    x = index{};
}

uint32_t open(archive& a, arena& mem, index& x, const wchar_t* path, bool (*cancel)(void*), void* ctx)
{
    a = archive{};
    a.file = INVALID_HANDLE_VALUE;
    a.cancel = cancel;
    a.cancel_ctx = ctx;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        const DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? RD_OPEN : RD_IO;
    }
    a.file = f;
    LARGE_INTEGER size;
    FILETIME written = {};
    if (!GetFileSizeEx(f, &size) || size.QuadPart < 32 || !GetFileTime(f, nullptr, nullptr, &written)) {
        return RD_HEADER;
    }
    a.file_size = static_cast<uint64_t>(size.QuadPart);
    const uint64_t stamp = (static_cast<uint64_t>(written.dwHighDateTime) << 32) | written.dwLowDateTime;
    a.stage = static_cast<uint8_t*>(arena_alloc(mem, STAGE_BYTES));
    a.block = static_cast<uint8_t*>(arena_alloc(mem, BLOCK_BYTES));
    a.work = arena_alloc(mem, map_inflate::WORK_SIZE);
    if (a.stage == nullptr || a.block == nullptr || a.work == nullptr) {
        return RD_MEMORY;
    }
    uint32_t pn = 0;
    while (path[pn] != L'\0' && pn < INDEX_PATH_CHARS) {
        ++pn;
    }
    if (pn >= INDEX_PATH_CHARS) {
        return RD_OPEN;
    }
    const bool same = x.valid != 0 && x.file_size == a.file_size && x.write_time == stamp &&
                      memcmp(x.path, path, (pn + 1) * sizeof(wchar_t)) == 0;
    if (!same) {
        index_free(x);
        const uint32_t e = load_index(a, x);
        if (e != RD_OK) {
            index_free(x);
            return e;
        }
        x.file_size = a.file_size;
        x.write_time = stamp;
        memcpy(x.path, path, (pn + 1) * sizeof(wchar_t));
        x.valid = 1;
    }
    a.header = x.region;
    a.header_size = x.header_size;
    a.count = x.count;
    a.record_base = x.record_base;
    a.names_at = x.names_at;
    a.names_size = x.names_size;
    a.block_base = x.block_base;
    a.block_entries = x.block_entries;
    a.slots = x.slots;
    a.slot_mask = x.slot_mask;
    return RD_OK;
}

void close(archive& a)
{
    if (a.file != nullptr && a.file != INVALID_HANDLE_VALUE) {
        CloseHandle(a.file);
    }
    a.file = INVALID_HANDLE_VALUE;
}

bool find(const archive& a, const char* path, size_t len, entry* out)
{
    char low[PATH_MAX_BYTES];
    if (a.slots == nullptr || !lower_path(path, len, low)) {
        return false;
    }
    for (size_t k = 0; k < len; ++k) {
        if (low[k] == '\\') {
            low[k] = '/';
        }
    }
    uint8_t key[16];
    md5(reinterpret_cast<const uint8_t*>(low), len, key);
    uint32_t s = le32(key) & a.slot_mask;
    for (;;) {
        const uint32_t v = a.slots[s];
        if (v == 0) {
            return false;
        }
        if (memcmp(a.header + 16 + 16 * static_cast<size_t>(v - 1), key, 16) == 0) {
            const uint8_t* r = a.header + a.record_base + 32 * static_cast<size_t>(v - 1);
            out->index = v - 1;
            out->first = le32(r);
            out->size = le64(r + 8);
            out->offset = le64(r + 16);
            return true;
        }
        s = (s + 1) & a.slot_mask;
    }
}

bool has(const archive& a, const char* path, size_t len, entry* out)
{
    char low[PATH_MAX_BYTES];
    if (!lower_path(path, len, low) || !find(a, path, len, out)) {
        return false;
    }
    const uint64_t at = le64(a.header + a.record_base + 32 * static_cast<size_t>(out->index) + 24);
    if (at > a.names_size || len > a.names_size - at) {
        return false;
    }
    const uint8_t* name = a.header + a.names_at + at;
    if (at != 0 && name[-1] != 0) {
        return false;
    }
    if (memcmp(name, low, len) != 0) {
        return false;
    }
    return at + len == a.names_size || name[len] == 0;
}

uint32_t read(archive& a, const entry& e, uint64_t off, uint64_t n, uint8_t* dst)
{
    const uint32_t call = __atomic_add_fetch(&g_calls, 1u, __ATOMIC_RELAXED);
    if (g_fail_call != 0 && call == g_fail_call) {
        return RD_IO;
    }
    if (g_trace_on != 0) {
        bool seen = false;
        for (uint32_t k = 0; k < g_trace_n && !seen; ++k) {
            seen = g_trace[k] == e.index;
        }
        if (!seen && g_trace_n < 1024) {
            g_trace[g_trace_n++] = e.index;
        }
    }
    if (off > e.size || n > e.size - off) {
        return RD_RANGE;
    }
    if (n == 0) {
        return RD_OK;
    }
    const uint64_t blocks = e.size / BLOCK_BYTES + (e.size % BLOCK_BYTES != 0 ? 1 : 0);
    if (e.first > a.block_entries || blocks > a.block_entries - e.first) {
        return RD_RANGE;
    }
    const uint64_t first = off / BLOCK_BYTES;
    const uint64_t last = (off + n - 1) / BLOCK_BYTES;
    uint64_t at = e.offset;
    for (uint64_t i = 0; i < first; ++i) {
        at += block_length(a, e.first + i);
    }
    uint64_t i = first;
    while (i <= last) {
        if (cancelled(a)) {
            return RD_CANCELLED;
        }
        uint32_t batch = 0;
        uint64_t j = i;
        while (j <= last) {
            const uint32_t l = block_length(a, e.first + j);
            if (batch + l > STAGE_BYTES) {
                break;
            }
            batch += l;
            ++j;
        }
        if (at > a.file_size || batch > a.file_size - at) {
            return RD_RANGE;
        }
        if (!read_at(a, at, a.stage, batch)) {
            return RD_IO;
        }
        uint32_t pos = 0;
        for (; i < j; ++i) {
            const uint32_t l = block_length(a, e.first + i);
            const uint64_t start = i * BLOCK_BYTES;
            const uint64_t left = e.size - start;
            const uint32_t expected = static_cast<uint32_t>(left < BLOCK_BYTES ? left : BLOCK_BYTES);
            const uint64_t from = off > start ? off : start;
            const uint64_t to = off + n < start + expected ? off + n : start + expected;
            const bool whole = from == start && to == start + expected;
            const uint8_t* src = a.stage + pos;
            uint8_t* target = dst + (from - off);
            if (l == expected) {
                memcpy(target, src + (from - start), static_cast<size_t>(to - from));
            } else {
                uint8_t* into = whole ? target : a.block;
                size_t got = 0;
                const uint32_t r = map_inflate::zlib_decode(src, l, into, expected, &got, a.work);
                if (r != map_inflate::IN_OK || got != expected) {
                    a.detail = r != map_inflate::IN_OK ? r : map_inflate::IN_INPUT;
                    return RD_BLOCK;
                }
                if (!whole) {
                    memcpy(target, a.block + (from - start), static_cast<size_t>(to - from));
                }
            }
            pos += l;
            at += l;
        }
    }
    const uint64_t bad = g_corrupt_at;
    if (bad != UINT64_MAX && bad >= a.bytes_out && bad - a.bytes_out < n) {
        dst[bad - a.bytes_out] ^= g_corrupt_mask;
    }
    a.bytes_out += n;
    return RD_OK;
}

void test_fault(uint64_t corrupt_at, uint8_t mask, uint32_t fail_call)
{
    g_corrupt_at = corrupt_at;
    g_corrupt_mask = mask;
    g_fail_call = fail_call;
    g_calls = 0;
}

void test_trace(uint32_t on)
{
    if (on != 0) {
        g_trace_n = 0;
    }
    g_trace_on = on;
}

uint32_t test_traced(uint32_t* out, uint32_t cap)
{
    for (uint32_t k = 0; k < g_trace_n && k < cap; ++k) {
        out[k] = g_trace[k];
    }
    return g_trace_n;
}

bool name_of(const archive& a, uint32_t index, const char** name, size_t* len)
{
    if (a.header == nullptr || index >= a.count) {
        return false;
    }
    const uint64_t at = le64(a.header + a.record_base + 32 * static_cast<size_t>(index) + 24);
    if (at >= a.names_size) {
        return false;
    }
    const char* p = reinterpret_cast<const char*>(a.header + a.names_at + at);
    size_t n = 0;
    while (at + n < a.names_size && p[n] != '\0') {
        ++n;
    }
    *name = p;
    *len = n;
    return true;
}

}  // namespace ilc::overlay::map_reader
