// Phyre cluster reader for the menu backdrop builder (see map_phyre.h).
#include "overlay/map_phyre.h"

#include <string.h>

namespace ilc::overlay::map_phyre {
namespace {

namespace mr = ilc::overlay::map_reader;

constexpr uint64_t VAR_MAX = 1ull << 33;

uint32_t le32(const uint8_t* p)
{
    uint32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

int32_t lei32(const uint8_t* p)
{
    int32_t v = 0;
    memcpy(&v, p, 4);
    return v;
}

constexpr uint64_t TEXT_MAX = 4096;

// The NUL-terminated text at `at`: the NUL within TEXT_MAX bytes and before `end` (and n).
bool text_at(const uint8_t* d, uint64_t n, uint64_t at, str* out, uint64_t end = UINT64_MAX)
{
    uint64_t limit = n < end ? n : end;
    if (at >= limit) {
        return false;
    }
    if (limit - at > TEXT_MAX) {
        limit = at + TEXT_MAX;
    }
    uint64_t z = at;
    while (z < limit && d[z] != 0) {
        ++z;
    }
    if (z == limit) {
        return false;
    }
    out->p = d + at;
    out->n = static_cast<uint32_t>(z - at);
    return true;
}

struct rd {
    const uint8_t* p;
    const uint8_t* end;
    bool bad;

    uint32_t u8()
    {
        if (p >= end) {
            bad = true;
            return 0;
        }
        return *p++;
    }
    uint64_t var()
    {
        uint64_t v = 0;
        uint32_t s = 0;
        for (;;) {
            if (p >= end || s > 35) {
                bad = true;
                return 0;
            }
            const uint8_t b = *p++;
            v |= static_cast<uint64_t>(b & 0x7Fu) << s;
            s += 7;
            if ((b & 0x80u) == 0) {
                break;
            }
        }
        if (v >= VAR_MAX) {
            bad = true;
            return 0;
        }
        return v;
    }
    uint32_t var32()
    {
        const uint64_t v = var();
        if (v > 0xFFFFFFFFull) {
            bad = true;
            return 0;
        }
        return static_cast<uint32_t>(v);
    }
};

struct lctx {
    rd r;
    link* out;
    uint32_t n;
    uint32_t want;
    uint32_t nelem;
    bool is_obj;
    uint32_t mask;
    link base;
    uint32_t err;
    mr::arena* mem;
};

link blank_link()
{
    link l = {};
    l.field = -1;
    l.shared = -1;
    return l;
}

void dst(lctx& x, link& l)
{
    if (x.is_obj) {
        const uint64_t sd = (x.mask & 0x10u) != 0 ? 0 : x.r.var();
        if (sd == 0) {
            l.obj = x.r.var32();
            if ((x.mask & 0x20u) == 0) {
                l.block = x.r.var32();
            }
            if ((x.mask & 0x40u) == 0) {
                l.elem = x.r.var32();
            }
        }
        l.shared = static_cast<int64_t>(sd) - 1;
        if ((x.mask & 0x08u) == 0) {
            l.count = x.r.var32();
        }
    } else {
        if ((x.mask & 0x08u) == 0) {
            l.count = x.r.var32();
        }
        l.elem = x.r.var32();
    }
}

bool emit(lctx& x, uint64_t parent, bool full)
{
    if (x.r.bad || parent > 0xFFFFFFFFull) {
        x.err = CL_LINKS;
        return false;
    }
    if (x.n >= x.want) {
        x.err = CL_LINK_COUNT;   // more links than the block declares
        return false;
    }
    link l = x.base;
    l.parent = static_cast<uint32_t>(parent);
    if (full) {
        dst(x, l);
        if (x.r.bad) {
            x.err = CL_LINKS;
            return false;
        }
    }
    x.out[x.n++] = l;
    return true;
}

// The id list of cases 2 and 3 is read whole before any link is made.
uint32_t* read_ids(lctx& x, uint32_t* count)
{
    const uint64_t n = x.r.var();
    if (x.r.bad || n > static_cast<uint64_t>(LINK_MAX)) {
        x.err = CL_LINKS;
        return nullptr;
    }
    uint32_t* ids = static_cast<uint32_t*>(mr::arena_alloc(*x.mem, static_cast<size_t>(n) * 4 + 4));
    if (ids == nullptr) {
        x.err = CL_MEMORY;
        return nullptr;
    }
    for (uint64_t k = 0; k < n; ++k) {
        ids[k] = (x.nelem >> 8) != 0 ? x.r.var32() : x.r.u8();
        if (x.r.bad) {
            x.err = CL_LINKS;
            return nullptr;
        }
    }
    *count = static_cast<uint32_t>(n);
    return ids;
}

bool run(lctx& x, uint32_t sub, bool full)
{
    const size_t mark = mr::arena_mark(*x.mem);
    bool ok = true;
    switch (sub) {
    case 0:
        for (uint32_t i = 0; ok && i < x.nelem; ++i) {
            ok = emit(x, i, full);
        }
        break;
    case 2: {
        uint32_t n = 0;
        const uint32_t* ids = read_ids(x, &n);
        ok = ids != nullptr;
        for (uint32_t k = 0; ok && k < n; ++k) {
            ok = emit(x, ids[k], full);
        }
        break;
    }
    case 3: {
        uint32_t n = 0;
        const uint32_t* ids = read_ids(x, &n);
        ok = ids != nullptr;
        uint8_t* skip = ok ? static_cast<uint8_t*>(mr::arena_zalloc(*x.mem, (x.nelem >> 3) + 1)) : nullptr;
        if (ok && skip == nullptr) {
            x.err = CL_MEMORY;
            ok = false;
        }
        for (uint32_t k = 0; ok && k < n; ++k) {
            if (ids[k] < x.nelem) {
                skip[ids[k] >> 3] = static_cast<uint8_t>(skip[ids[k] >> 3] | (1u << (ids[k] & 7)));
            }
        }
        for (uint32_t i = 0; ok && i < x.nelem; ++i) {
            if (((skip[i >> 3] >> (i & 7)) & 1u) == 0) {
                ok = emit(x, i, full);
            }
        }
        break;
    }
    case 4: {
        const uint32_t nb = (x.nelem + 7) >> 3;
        if (static_cast<uint64_t>(x.r.end - x.r.p) < nb) {
            x.err = CL_LINKS;
            ok = false;
            break;
        }
        const uint8_t* bits = x.r.p;
        x.r.p += nb;
        for (uint32_t i = 0; ok && i < x.nelem; ++i) {
            if (((bits[i >> 3] >> (i & 7)) & 1u) != 0) {
                ok = emit(x, i, full);
            }
        }
        break;
    }
    case 5: {
        const uint64_t n = x.r.var();
        if (x.r.bad) {
            x.err = CL_LINKS;
            ok = false;
            break;
        }
        for (uint64_t k = 0; ok && k < n; ++k) {
            const uint64_t parent = x.nelem > 1 ? x.r.var() : 0;
            ok = emit(x, parent, full);
        }
        break;
    }
    case 6: {
        const uint64_t start = x.r.var();
        const uint64_t stride = x.r.var();
        const uint64_t n = x.r.var();
        if (x.r.bad) {
            x.err = CL_LINKS;
            ok = false;
            break;
        }
        for (uint64_t k = 0; ok && k < n; ++k) {
            ok = emit(x, start + k * stride, full);
        }
        break;
    }
    default:
        x.err = CL_LINK_CASE;
        ok = false;
        break;
    }
    mr::arena_reset(*x.mem, mark);
    return ok;
}

uint32_t block_links(lctx& x)
{
    while (x.n < x.want) {
        const uint32_t hb = x.r.u8();
        const uint32_t kind = hb & 7u;
        x.mask = hb & 0xF8u;
        x.base = blank_link();
        const uint64_t v = x.r.var();
        if ((v & 1u) != 0) {
            x.base.field = static_cast<int64_t>(v >> 1);
        } else {
            x.base.raw = static_cast<uint32_t>(v >> 1);
        }
        if (x.is_obj && (x.mask & 0x20u) != 0) {
            x.base.block = x.r.var32();
        }
        if (x.r.bad) {
            return CL_LINKS;
        }
        if (kind == 1) {
            const uint64_t end = static_cast<uint64_t>(x.n) + x.nelem;
            while (x.n < end) {
                const uint32_t sub = x.r.u8();
                dst(x, x.base);
                if (x.r.bad) {
                    return CL_LINKS;
                }
                if (!run(x, sub, false)) {
                    return x.err;
                }
            }
        } else if (!run(x, kind, true)) {
            return x.err;
        }
    }
    return x.n == x.want ? CL_OK : CL_LINK_COUNT;
}

}  // namespace

bool str_eq(str s, const char* z)
{
    const size_t n = strlen(z);
    return s.p != nullptr && s.n == n && memcmp(s.p, z, n) == 0;
}

bool prefix_size(const uint8_t* d, uint64_t n, uint64_t file_size, uint64_t* need)
{
    *need = 0;
    if (file_size < HEADER_BYTES) {
        return false;
    }
    if (n < HEADER_BYTES) {
        *need = HEADER_BYTES;
        return false;
    }
    if (memcmp(d, "RYHP", 4) != 0) {
        return false;
    }
    const uint64_t blocks = le32(d + 4 * H_BLOCKS);
    if (blocks > BLOCK_MAX) {
        return false;
    }
    const uint64_t list = HEADER_BYTES + static_cast<uint64_t>(le32(d + 4 * H_NAMESPACE)) + 36 * blocks;
    if (list > file_size) {
        return false;
    }
    if (n < list) {
        *need = list;
        return false;
    }
    uint64_t data = list;
    for (uint64_t b = 0; b < blocks; ++b) {
        const int32_t size = lei32(d + list - 36 * blocks + 36 * b + 8);
        if (size < 0) {
            return false;
        }
        data += static_cast<uint32_t>(size);
    }
    const uint64_t end = data + 12ull * le32(d + 4 * H_SHARED_COUNT) + le32(d + 4 * H_SHARED_SIZE) +
                         4ull * le32(d + 4 * H_HC_BLOCKS) + 16ull * le32(d + 4 * H_HC_CHILDREN) +
                         le32(d + 4 * H_OALINK_SIZE) + le32(d + 4 * H_OLINK_SIZE) + le32(d + 4 * H_ALINK_SIZE);
    if (end > file_size) {
        return false;
    }
    *need = end;
    return true;
}

uint32_t parse(cluster& c, mr::arena& mem, const uint8_t* d, uint64_t n, uint64_t file_size, bool check_buffers)
{
    c = cluster{};
    c.d = d;
    c.n = n;
    c.file_size = file_size;
    if (n < HEADER_BYTES || memcmp(d, "RYHP", 4) != 0) {
        return CL_HEADER;
    }
    for (uint32_t k = 0; k < H_COUNT; ++k) {
        c.h[k] = le32(d + 4 * k);
    }
    // namespace
    const uint64_t ns = HEADER_BYTES;
    if (ns + 32 > n) {
        return CL_NAMESPACE;
    }
    const uint32_t tc = le32(d + ns + 8);
    const uint32_t cc = le32(d + ns + 12);
    const uint32_t mc = le32(d + ns + 16);
    if (tc > TYPE_MAX || cc > CLASS_MAX || mc > MEMBER_MAX) {
        return CL_LIMIT;
    }
    const uint64_t cls_at = ns + 32 + 4ull * tc;
    const uint64_t mem_at = cls_at + 36ull * cc;
    const uint64_t pool = mem_at + 24ull * mc;
    if (pool > n) {
        return CL_NAMESPACE;
    }
    c.type_count = tc;
    c.class_count = cc;
    c.member_count = mc;
    c.type_names = static_cast<str*>(mr::arena_zalloc(mem, sizeof(str) * (tc + 1)));
    c.classes = static_cast<class_desc*>(mr::arena_zalloc(mem, sizeof(class_desc) * (cc + 1)));
    c.members = static_cast<member_desc*>(mr::arena_zalloc(mem, sizeof(member_desc) * (mc + 1)));
    if (c.type_names == nullptr || c.classes == nullptr || c.members == nullptr) {
        return CL_MEMORY;
    }
    for (uint32_t i = 0; i < mc; ++i) {
        const uint8_t* m = d + mem_at + 24ull * i;
        member_desc& md = c.members[i];
        if (!text_at(d, n, pool + le32(m), &md.name)) {
            return CL_STRING;
        }
        md.type = le32(m + 4);
        md.offset = le32(m + 8);
        md.size = le32(m + 12);
        md.flags = le32(m + 16);
    }
    uint64_t first = 0;
    for (uint32_t i = 0; i < cc; ++i) {
        const uint8_t* k = d + cls_at + 36ull * i;
        class_desc& cd = c.classes[i];
        if (!text_at(d, n, pool + le32(k + 8), &cd.name)) {
            return CL_STRING;
        }
        const uint32_t count = le32(k + 12);
        if (first + count > mc) {
            return CL_CLASS;
        }
        cd.size = le32(k + 4) & 0x0FFFFFFFu;
        cd.first = static_cast<uint32_t>(first);
        cd.count = count;
        first += count;
        for (uint32_t j = 0; j < i; ++j) {
            if (c.classes[j].name.n == cd.name.n && memcmp(c.classes[j].name.p, cd.name.p, cd.name.n) == 0) {
                return CL_CLASS;
            }
        }
    }
    for (uint32_t i = 0; i < tc; ++i) {
        if (!text_at(d, n, pool + le32(d + ns + 32 + 4ull * i), &c.type_names[i])) {
            return CL_STRING;
        }
    }
    // blocks
    const uint32_t nb = c.h[H_BLOCKS];
    if (nb > BLOCK_MAX) {
        return CL_LIMIT;
    }
    const uint64_t list = HEADER_BYTES + static_cast<uint64_t>(c.h[H_NAMESPACE]);
    if (list + 36ull * nb > n) {
        return CL_BLOCK;
    }
    c.block_count = nb;
    c.blocks = static_cast<block_desc*>(mr::arena_zalloc(mem, sizeof(block_desc) * (nb + 1)));
    if (c.blocks == nullptr) {
        return CL_MEMORY;
    }
    uint64_t data = list + 36ull * nb;
    uint64_t olinks = 0;
    uint64_t alinks = 0;
    for (uint32_t i = 0; i < nb; ++i) {
        int32_t f[9];
        for (uint32_t k = 0; k < 9; ++k) {
            f[k] = lei32(d + list + 36ull * i + 4 * k);
        }
        if (f[0] < 1 || static_cast<uint32_t>(f[0]) > cc || f[1] < 0 || f[1] > OBJECT_MAX || f[2] < 0 || f[3] < 0 ||
            f[4] < 0 || f[6] < 0 || f[7] < 0) {
            return CL_BLOCK;
        }
        block_desc& b = c.blocks[i];
        b.cls = static_cast<uint32_t>(f[0] - 1);
        b.count = f[1];
        b.data_size = static_cast<uint32_t>(f[2]);
        b.objects_size = static_cast<uint32_t>(f[3]);
        b.arrays_size = static_cast<uint32_t>(f[4]);
        b.array_links = static_cast<uint32_t>(f[6]);
        b.object_links = static_cast<uint32_t>(f[7]);
        b.at = data;
        b.stride = f[1] != 0 ? static_cast<uint32_t>(f[3] / f[1]) : 0;
        b.olink_first = static_cast<uint32_t>(olinks);
        b.alink_first = static_cast<uint32_t>(alinks);
        olinks += b.object_links;
        alinks += b.array_links;
        if (olinks > LINK_MAX || alinks > LINK_MAX) {
            return CL_LIMIT;
        }
        data += b.data_size;
    }
    if (data > n) {
        return CL_BLOCK;
    }
    c.data_end = data;
    // shared data
    const uint32_t sc = c.h[H_SHARED_COUNT];
    const uint64_t ss = c.h[H_SHARED_SIZE];
    if (sc > SHARED_MAX) {
        return CL_LIMIT;
    }
    if (data + ss + 12ull * sc > n) {
        return CL_SHARED;
    }
    c.shared_count = sc;
    c.shared = static_cast<shared_desc*>(mr::arena_zalloc(mem, sizeof(shared_desc) * (sc + 1)));
    if (c.shared == nullptr) {
        return CL_MEMORY;
    }
    for (uint32_t i = 0; i < sc; ++i) {
        const uint8_t* e = d + data + ss + 12ull * i;
        const uint64_t at = data + le32(e + 8);
        const uint32_t size = le32(e + 4);
        if (at > n || size > n - at) {
            return CL_SHARED;
        }
        c.shared[i].type = le32(e);
        c.shared[i].data = {d + at, size};
    }
    // links
    const uint64_t lat = data + 12ull * sc + ss + 4ull * c.h[H_HC_BLOCKS] + 16ull * c.h[H_HC_CHILDREN] +
                         c.h[H_OALINK_SIZE];
    const uint64_t lat2 = lat + c.h[H_OLINK_SIZE];
    const uint64_t lend = lat2 + c.h[H_ALINK_SIZE];
    if (lend > n) {
        return CL_LINKS;
    }
    c.olinks = static_cast<link*>(mr::arena_alloc(mem, sizeof(link) * (olinks + 1)));
    c.alinks = static_cast<link*>(mr::arena_alloc(mem, sizeof(link) * (alinks + 1)));
    if (c.olinks == nullptr || c.alinks == nullptr) {
        return CL_MEMORY;
    }
    c.olink_total = static_cast<uint32_t>(olinks);
    c.alink_total = static_cast<uint32_t>(alinks);
    for (uint32_t pass = 0; pass < 2; ++pass) {
        const bool is_obj = pass == 0;
        rd r = {d + (is_obj ? lat : lat2), d + (is_obj ? lat2 : lend), false};
        for (uint32_t i = 0; i < nb; ++i) {
            const block_desc& b = c.blocks[i];
            lctx x = {};
            x.r = r;
            x.out = is_obj ? c.olinks + b.olink_first : c.alinks + b.alink_first;
            x.want = is_obj ? b.object_links : b.array_links;
            x.nelem = static_cast<uint32_t>(b.count);
            x.is_obj = is_obj;
            x.mem = &mem;
            const uint32_t e = block_links(x);
            if (e != CL_OK) {
                return e;
            }
            r = x.r;
        }
        if (r.p != r.end) {
            return CL_LINK_COUNT;
        }
    }
    c.links_end = lend;
    if (check_buffers) {
        const uint64_t vb = c.h[H_VB_SIZE];
        const uint64_t ib = c.h[H_IB_SIZE];
        if (vb > n || ib > n - vb || n - vb - ib < lend) {
            return CL_BUFFERS;
        }
        c.vb_at = n - vb;
        c.ib_at = c.vb_at - ib;
    }
    return CL_OK;
}

int32_t class_of(const cluster& c, const char* name)
{
    for (uint32_t i = 0; i < c.class_count; ++i) {
        if (str_eq(c.classes[i].name, name)) {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

const member_desc* member(const cluster& c, const char* cls, const char* name)
{
    const int32_t k = class_of(c, cls);
    if (k < 0) {
        return nullptr;
    }
    const class_desc& cd = c.classes[k];
    for (uint32_t m = 0; m < cd.count; ++m) {
        if (str_eq(c.members[cd.first + m].name, name)) {
            return &c.members[cd.first + m];
        }
    }
    return nullptr;
}

int64_t member_index(const cluster& c, const char* cls, const char* name)
{
    const int32_t k = class_of(c, cls);
    if (k < 0) {
        return -1;
    }
    const class_desc& cd = c.classes[k];
    for (uint32_t m = 0; m < cd.count; ++m) {
        if (str_eq(c.members[cd.first + m].name, name)) {
            return static_cast<int64_t>(cd.first) + m;
        }
    }
    return -1;
}

int64_t ptr_field(const cluster& c, const char* cls, const char* name)
{
    const member_desc* m = member(c, cls, name);
    if (m == nullptr) {
        return -1;
    }
    return static_cast<int64_t>(m->offset) + (m->size == 5 ? 4 : 0);
}

int32_t first_block(const cluster& c, const char* name)
{
    const int32_t k = class_of(c, name);
    if (k < 0) {
        return -1;
    }
    for (uint32_t b = 0; b < c.block_count; ++b) {
        if (c.blocks[b].cls == static_cast<uint32_t>(k)) {
            return static_cast<int32_t>(b);
        }
    }
    return -1;
}

bool block_is(const cluster& c, uint32_t block, const char* name)
{
    return block < c.block_count && str_eq(c.classes[c.blocks[block].cls].name, name);
}

str type_name(const cluster& c, uint32_t type)
{
    if (type < c.type_count) {
        return c.type_names[type];
    }
    if (type > c.type_count && type - c.type_count - 1 < c.class_count) {
        return c.classes[type - c.type_count - 1].name;
    }
    return str{nullptr, 0};
}

uint64_t object_at(const cluster& c, uint32_t b, uint64_t i, uint64_t field_off, uint64_t span)
{
    if (b >= c.block_count) {
        return UINT64_MAX;
    }
    const block_desc& bd = c.blocks[b];
    if (i >= static_cast<uint64_t>(bd.count)) {
        return UINT64_MAX;
    }
    const uint64_t at = bd.at + i * bd.stride + field_off;
    if (at > c.n || span > c.n - at) {
        return UINT64_MAX;
    }
    return at;
}

bool block_texts(const cluster& c, mr::arena& mem, uint32_t b, texts* out)
{
    *out = texts{};
    if (b >= c.block_count) {
        return false;
    }
    const block_desc& bd = c.blocks[b];
    const uint32_t count = static_cast<uint32_t>(bd.count);
    out->count = count;
    out->first = static_cast<str*>(mr::arena_zalloc(mem, sizeof(str) * (count + 1)));
    out->key0 = static_cast<str*>(mr::arena_zalloc(mem, sizeof(str) * (count + 1)));
    out->key1 = static_cast<str*>(mr::arena_zalloc(mem, sizeof(str) * (count + 1)));
    int64_t* first_key = static_cast<int64_t*>(mr::arena_zalloc(mem, sizeof(int64_t) * (count + 1)));
    out->has = static_cast<uint8_t*>(mr::arena_zalloc(mem, count + 1));
    out->order = static_cast<uint32_t*>(mr::arena_alloc(mem, 4ull * count + 4));
    if (out->first == nullptr || out->key0 == nullptr || out->key1 == nullptr || first_key == nullptr ||
        out->has == nullptr || out->order == nullptr) {
        return false;
    }
    const uint64_t base = bd.at + bd.objects_size;
    const link* l = alinks_of(c, b);
    for (uint32_t k = 0; k < bd.array_links; ++k) {
        if (l[k].parent >= count) {
            return false;
        }
        str s;
        if (!text_at(c.d, c.n, base + l[k].elem, &s, bd.at + bd.data_size)) {
            return false;
        }
        const uint32_t p = l[k].parent;
        const int64_t key = l[k].field >= 0 ? l[k].field : static_cast<int64_t>(l[k].raw);
        if ((out->has[p] & 1u) == 0) {
            out->has[p] = static_cast<uint8_t>(out->has[p] | 1u);
            first_key[p] = key;
            out->order[out->order_count++] = p;
        }
        if (first_key[p] == key) {
            out->first[p] = s;
        }
        if (key == 0) {
            out->key0[p] = s;
            out->has[p] = static_cast<uint8_t>(out->has[p] | 2u);
        } else if (key == 1) {
            out->key1[p] = s;
            out->has[p] = static_cast<uint8_t>(out->has[p] | 4u);
        }
    }
    return true;
}

}  // namespace ilc::overlay::map_phyre
