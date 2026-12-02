// zlib block decoder for the archive (see map_inflate.h).
#include "overlay/map_inflate.h"

#include <string.h>

namespace ilc::overlay::map_inflate {
namespace {

constexpr uint32_t MAXBITS = 15;
constexpr uint32_t LUT_BITS = 10;
constexpr uint32_t LUT_SIZE = 1u << LUT_BITS;
constexpr uint32_t MAX_SYMBOLS = 320;

// lut entry: (symbol << 4) | length; 0 = decode bit by bit (a longer code or no code).
struct huff {
    uint16_t count[MAXBITS + 1];
    uint16_t symbol[MAX_SYMBOLS];
    uint16_t lut[LUT_SIZE];
};

struct tables {
    huff lit;
    huff dist;
    huff code;
    uint16_t lens[MAX_SYMBOLS];
};
static_assert(sizeof(tables) <= WORK_SIZE, "the code tables fit the caller's scratch");

enum kind : uint32_t { K_CODES = 0, K_LENS = 1 };

constexpr uint16_t LBASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t LEXT[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t DBASE[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,    65,    97,    129,
                                193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t DEXT[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                              6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
constexpr uint8_t CL_ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

struct bits {
    const uint8_t* p;
    const uint8_t* end;
    uint64_t buf;
    uint32_t cnt;

    void fill()
    {
        while (cnt <= 56 && p < end) {
            buf |= static_cast<uint64_t>(*p++) << cnt;
            cnt += 8;
        }
    }
    bool need(uint32_t n)
    {
        if (cnt < n) {
            fill();
        }
        return cnt >= n;
    }
    uint32_t take(uint32_t n)
    {
        const uint32_t v = static_cast<uint32_t>(buf & ((1ull << n) - 1u));
        buf >>= n;
        cnt -= n;
        return v;
    }
};

uint32_t reverse(uint32_t code, uint32_t len)
{
    uint32_t r = 0;
    for (uint32_t k = 0; k < len; ++k) {
        r = (r << 1) | (code & 1u);
        code >>= 1;
    }
    return r;
}

// zlib's rule: an incomplete set is allowed only as a single code of length 1, and never for the code length code.
uint32_t build(huff& h, const uint16_t* len, uint32_t n, kind k)
{
    memset(&h, 0, sizeof(h));
    for (uint32_t s = 0; s < n; ++s) {
        ++h.count[len[s]];
    }
    h.count[0] = 0;
    uint32_t max = 0;
    for (uint32_t l = 1; l <= MAXBITS; ++l) {
        if (h.count[l] != 0) {
            max = l;
        }
    }
    if (max == 0) {
        return IN_OK;   // no codes: any decode with this table fails
    }
    int32_t left = 1;
    for (uint32_t l = 1; l <= MAXBITS; ++l) {
        left <<= 1;
        left -= h.count[l];
        if (left < 0) {
            return IN_CODES;
        }
    }
    if (left > 0 && (k == K_CODES || max != 1)) {
        return IN_CODES;
    }
    uint16_t offs[MAXBITS + 2] = {};
    for (uint32_t l = 1; l <= MAXBITS; ++l) {
        offs[l + 1] = static_cast<uint16_t>(offs[l] + h.count[l]);
    }
    for (uint32_t s = 0; s < n; ++s) {
        if (len[s] != 0) {
            h.symbol[offs[len[s]]++] = static_cast<uint16_t>(s);
        }
    }
    uint32_t next[MAXBITS + 1] = {};
    uint32_t code = 0;
    for (uint32_t l = 1; l <= MAXBITS; ++l) {
        code = (code + h.count[l - 1]) << 1;
        next[l] = code;
    }
    for (uint32_t s = 0; s < n; ++s) {
        const uint32_t l = len[s];
        if (l == 0) {
            continue;
        }
        const uint32_t c = next[l]++;
        if (l <= LUT_BITS) {
            for (uint32_t i = reverse(c, l); i < LUT_SIZE; i += 1u << l) {
                h.lut[i] = static_cast<uint16_t>((s << 4) | l);
            }
        }
    }
    return IN_OK;
}

uint32_t decode(bits& b, const huff& h, uint32_t* sym)
{
    b.fill();
    const uint16_t e = h.lut[b.buf & (LUT_SIZE - 1u)];
    if (e != 0) {
        const uint32_t l = e & 15u;
        if (l > b.cnt) {
            return IN_INPUT;
        }
        b.take(l);
        *sym = e >> 4;
        return IN_OK;
    }
    int32_t code = 0;
    int32_t first = 0;
    int32_t index = 0;
    for (uint32_t l = 1; l <= MAXBITS; ++l) {
        if (l > b.cnt) {
            return IN_INPUT;
        }
        code |= static_cast<int32_t>((b.buf >> (l - 1)) & 1u);
        const int32_t count = h.count[l];
        if (code - count < first) {
            b.take(l);
            *sym = h.symbol[index + (code - first)];
            return IN_OK;
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return IN_SYMBOL;
}

uint32_t fixed(tables& t)
{
    for (uint32_t s = 0; s < 288; ++s) {
        t.lens[s] = s < 144 ? 8 : s < 256 ? 9 : s < 280 ? 7 : 8;
    }
    uint32_t e = build(t.lit, t.lens, 288, K_LENS);
    for (uint32_t s = 0; s < 32; ++s) {
        t.lens[s] = 5;
    }
    if (e == IN_OK) {
        e = build(t.dist, t.lens, 32, K_LENS);
    }
    return e;
}

uint32_t dynamic(bits& b, tables& t)
{
    if (!b.need(14)) {
        return IN_INPUT;
    }
    const uint32_t nlen = b.take(5) + 257;
    const uint32_t ndist = b.take(5) + 1;
    const uint32_t ncode = b.take(4) + 4;
    if (nlen > 286 || ndist > 30) {
        return IN_CODES;
    }
    for (uint32_t k = 0; k < 19; ++k) {
        t.lens[k] = 0;
    }
    for (uint32_t k = 0; k < ncode; ++k) {
        if (!b.need(3)) {
            return IN_INPUT;
        }
        t.lens[CL_ORDER[k]] = static_cast<uint16_t>(b.take(3));
    }
    uint32_t e = build(t.code, t.lens, 19, K_CODES);
    if (e != IN_OK) {
        return e;
    }
    uint32_t have = 0;
    while (have < nlen + ndist) {
        uint32_t sym = 0;
        e = decode(b, t.code, &sym);
        if (e != IN_OK) {
            return e == IN_SYMBOL ? IN_CODES : e;
        }
        if (sym < 16) {
            t.lens[have++] = static_cast<uint16_t>(sym);
            continue;
        }
        uint32_t value = 0;
        uint32_t repeat = 0;
        if (sym == 16) {
            if (have == 0) {
                return IN_CODES;
            }
            value = t.lens[have - 1];
            if (!b.need(2)) {
                return IN_INPUT;
            }
            repeat = 3 + b.take(2);
        } else if (sym == 17) {
            if (!b.need(3)) {
                return IN_INPUT;
            }
            repeat = 3 + b.take(3);
        } else {
            if (!b.need(7)) {
                return IN_INPUT;
            }
            repeat = 11 + b.take(7);
        }
        if (have + repeat > nlen + ndist) {
            return IN_CODES;
        }
        while (repeat-- != 0) {
            t.lens[have++] = static_cast<uint16_t>(value);
        }
    }
    if (t.lens[256] == 0) {
        return IN_CODES;
    }
    e = build(t.lit, t.lens, nlen, K_LENS);
    if (e == IN_OK) {
        e = build(t.dist, t.lens + nlen, ndist, K_LENS);
    }
    return e;
}

uint32_t codes(bits& b, const tables& t, uint8_t* out, size_t cap, size_t* at)
{
    size_t o = *at;
    for (;;) {
        uint32_t sym = 0;
        uint32_t e = decode(b, t.lit, &sym);
        if (e != IN_OK) {
            *at = o;
            return e;
        }
        if (sym < 256) {
            if (o >= cap) {
                *at = o;
                return IN_OUTPUT;
            }
            out[o++] = static_cast<uint8_t>(sym);
            continue;
        }
        if (sym == 256) {
            *at = o;
            return IN_OK;
        }
        sym -= 257;
        if (sym >= 29) {
            *at = o;
            return IN_SYMBOL;
        }
        if (!b.need(LEXT[sym])) {
            *at = o;
            return IN_INPUT;
        }
        const size_t len = LBASE[sym] + b.take(LEXT[sym]);
        uint32_t ds = 0;
        e = decode(b, t.dist, &ds);
        if (e != IN_OK) {
            *at = o;
            return e;
        }
        if (ds >= 30) {
            *at = o;
            return IN_SYMBOL;
        }
        if (!b.need(DEXT[ds])) {
            *at = o;
            return IN_INPUT;
        }
        const size_t dist = DBASE[ds] + b.take(DEXT[ds]);
        if (dist > o) {
            *at = o;
            return IN_DISTANCE;
        }
        if (len > cap - o) {
            *at = o;
            return IN_OUTPUT;
        }
        const uint8_t* from = out + (o - dist);
        for (size_t k = 0; k < len; ++k) {
            out[o + k] = from[k];
        }
        o += len;
    }
}

uint32_t stored(bits& b, uint8_t* out, size_t cap, size_t* at)
{
    b.take(b.cnt & 7u);
    if (!b.need(32)) {
        return IN_INPUT;
    }
    const uint32_t len = b.take(16);
    const uint32_t nlen = b.take(16);
    if (len != (~nlen & 0xFFFFu)) {
        return IN_BLOCK;
    }
    size_t o = *at;
    if (len > cap - o) {
        return IN_OUTPUT;
    }
    uint32_t left = len;
    while (left != 0 && b.cnt >= 8) {
        out[o++] = static_cast<uint8_t>(b.take(8));
        --left;
    }
    if (left != 0) {
        if (static_cast<size_t>(b.end - b.p) < left) {
            *at = o;
            return IN_INPUT;
        }
        memcpy(out + o, b.p, left);
        b.p += left;
        o += left;
    }
    *at = o;
    return IN_OK;
}

}  // namespace

uint32_t adler32(const uint8_t* p, size_t n, uint32_t adler)
{
    uint32_t a = adler & 0xFFFFu;
    uint32_t s = adler >> 16;
    while (n != 0) {
        size_t chunk = n < 5552 ? n : 5552;
        n -= chunk;
        while (chunk-- != 0) {
            a += *p++;
            s += a;
        }
        a %= 65521u;
        s %= 65521u;
    }
    return (s << 16) | a;
}

uint32_t zlib_decode(const uint8_t* in, size_t n, uint8_t* out, size_t cap, size_t* produced, void* work)
{
    *produced = 0;
    tables& t = *static_cast<tables*>(work);
    bits b = {in, in + n, 0, 0};
    if (!b.need(16)) {
        return IN_INPUT;
    }
    const uint32_t cmf = b.take(8);
    const uint32_t flg = b.take(8);
    if ((cmf & 15u) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31u != 0 || (flg & 0x20u) != 0) {
        return IN_HEADER;
    }
    size_t o = 0;
    bool fixed_ready = false;
    uint32_t last = 0;
    do {
        if (!b.need(3)) {
            return IN_INPUT;
        }
        last = b.take(1);
        const uint32_t type = b.take(2);
        uint32_t e = IN_OK;
        if (type == 0) {
            e = stored(b, out, cap, &o);
        } else if (type == 1) {
            if (!fixed_ready) {
                e = fixed(t);
                fixed_ready = true;
            }
            if (e == IN_OK) {
                e = codes(b, t, out, cap, &o);
            }
        } else if (type == 2) {
            fixed_ready = false;
            e = dynamic(b, t);
            if (e == IN_OK) {
                e = codes(b, t, out, cap, &o);
            }
        } else {
            e = IN_BLOCK;
        }
        if (e != IN_OK) {
            *produced = o;
            return e;
        }
    } while (last == 0);
    b.take(b.cnt & 7u);
    if (!b.need(32)) {
        *produced = o;
        return IN_INPUT;
    }
    uint32_t want = 0;
    for (uint32_t k = 0; k < 4; ++k) {
        want = (want << 8) | b.take(8);
    }
    *produced = o;
    return adler32(out, o, 1) == want ? IN_OK : IN_CHECK;
}

const char* error_text(uint32_t e)
{
    switch (e) {
    case IN_OK: return "ok";
    case IN_INPUT: return "stream ends early";
    case IN_HEADER: return "not a zlib stream";
    case IN_BLOCK: return "bad block";
    case IN_CODES: return "bad code lengths";
    case IN_SYMBOL: return "bad symbol";
    case IN_DISTANCE: return "distance too far back";
    case IN_OUTPUT: return "output above its cap";
    case IN_CHECK: return "Adler-32 differs";
    default: return "?";
    }
}

}  // namespace ilc::overlay::map_inflate
