// Static map scene for the menu backdrop builder (see map_scene.h).
#include "overlay/map_scene.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace ilc::overlay::map_scene {
namespace {

namespace mr = ilc::overlay::map_reader;
namespace ph = ilc::overlay::map_phyre;

constexpr double RAD_TO_DEG = 180.0 / 3.14159265358979323846;
constexpr uint32_t PRIM_TRIANGLES = 2;
constexpr uint32_t INDEX_U16 = 12;

struct stream_type {
    uint32_t ncomp, nbytes;
};
bool stream_type_of(uint32_t t, stream_type* out)
{
    switch (t) {
    case 1: *out = {2, 8}; return true;
    case 2: *out = {3, 12}; return true;
    case 3: *out = {4, 16}; return true;
    case 19: *out = {4, 4}; return true;
    default: return false;
    }
}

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

uint16_t le16(const uint8_t* p)
{
    uint16_t v = 0;
    memcpy(&v, p, 2);
    return v;
}

float lef32(const uint8_t* p)
{
    float v = 0;
    memcpy(&v, p, 4);
    return v;
}

struct poll {
    bool (*cancel)(void*);
    void* ctx;
    uint64_t work;

    bool stop(uint32_t k) const { return (k % POLL_EVERY) == 0 && cancel != nullptr && cancel(ctx); }
    bool spend(uint64_t n)
    {
        work += n;
        return work > WORK_MAX;
    }
};

uint32_t fail(fault* f, uint32_t code, uint32_t detail, uint32_t index)
{
    f->code = code;
    f->detail = detail;
    f->index = index;
    return code;
}

struct pair32 {
    uint32_t obj, count;
    bool has;
};

struct mesh_mat {
    uint32_t mesh, slot, mat;
};

struct inst_links {
    bool has;
    bool has_mesh, has_world, has_bounds;
    uint32_t mesh, world, bounds;
};

struct blocks {
    int32_t mib, mesh, seg, db, vs, mat, wm, imp, pdef, bounds, aref;
};

// A shared entry's import path: its second byte names a PAssetReferenceImport object.
bool shared_import(const scene& s, const ph::texts& imports, const ph::link& l, str* out, bool* bad)
{
    *out = str{nullptr, 0};
    if (l.shared < 0) {
        return false;
    }
    if (static_cast<uint64_t>(l.shared) >= s.c.shared_count) {
        *bad = true;
        return false;
    }
    const ph::shared_desc& sd = s.c.shared[l.shared];
    if (!ph::str_eq(ph::type_name(s.c, sd.type), "PAssetReferenceImport") || sd.data.n < 2) {
        return false;
    }
    const uint32_t obj = sd.data.p[1];
    if (obj >= imports.count || (imports.has[obj] & 1u) == 0) {
        return false;
    }
    *out = imports.first[obj];
    return true;
}

str rstrip_nul(str v)
{
    while (v.n > 0 && v.p[v.n - 1] == 0) {
        --v.n;
    }
    return v;
}

str after_hash(str v)
{
    for (uint32_t k = v.n; k > 0; --k) {
        if (v.p[k - 1] == '#') {
            return str{v.p + k, v.n - k};
        }
    }
    return v;
}

void mul4(const double a[4][4], const double b[4][4], double out[4][4])
{
    for (uint32_t i = 0; i < 4; ++i) {
        for (uint32_t j = 0; j < 4; ++j) {
            double acc = 0.0;
            for (uint32_t k = 0; k < 4; ++k) {
                acc += a[i][k] * b[k][j];
            }
            out[i][j] = acc;
        }
    }
}

struct worlds {
    uint8_t* has;
    double (*m)[4][4];
    uint32_t count;
};

bool local_of(const scene& s, uint32_t nb, uint64_t node, uint32_t loc_off, double out[4][4])
{
    const uint64_t at = ph::object_at(s.c, nb, node, loc_off, 64);
    if (at == UINT64_MAX) {
        return false;
    }
    for (uint32_t k = 0; k < 16; ++k) {
        out[k >> 2][k & 3] = lef32(s.c.d + at + 4 * k);
    }
    return true;
}

// The PNode local-matrix chain for every node with a world matrix (validate.node_worlds).
uint32_t node_worlds(scene& s, mr::arena& mem, uint32_t wm_count, worlds* w, fault* f)
{
    const ph::cluster& c = s.c;
    const int32_t nb = ph::first_block(c, "PNode");
    const int32_t pcls = ph::class_of(c, "PNode");
    const ph::member_desc* loc = ph::member(c, "PNode", "m_localMatrix");
    if (nb < 0 || pcls < 0 || loc == nullptr) {
        return fail(f, SC_CLASS, 20, 0);
    }
    const ph::class_desc& pc = c.classes[pcls];
    const uint32_t count = static_cast<uint32_t>(c.blocks[nb].count);
    uint32_t* order = static_cast<uint32_t*>(mr::arena_alloc(mem, 4ull * count + 4));
    int64_t* wmi = static_cast<int64_t*>(mr::arena_alloc(mem, 8ull * count + 8));
    int64_t* par = static_cast<int64_t*>(mr::arena_alloc(mem, 8ull * count + 8));
    uint8_t* seen = static_cast<uint8_t*>(mr::arena_zalloc(mem, count + 1));
    w->has = static_cast<uint8_t*>(mr::arena_zalloc(mem, wm_count + 1));
    w->m = static_cast<double(*)[4][4]>(mr::arena_alloc(mem, sizeof(double) * 16 * (wm_count + 1ull)));
    w->count = wm_count;
    if (order == nullptr || wmi == nullptr || par == nullptr || seen == nullptr || w->has == nullptr ||
        w->m == nullptr) {
        return fail(f, SC_MEMORY, 0, 0);
    }
    uint32_t n_order = 0;
    const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(nb));
    for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(nb)); ++k) {
        if (l[k].shared >= 0 || l[k].field >= 0) {
            continue;
        }
        const bool is_world = l[k].raw >= pc.first && l[k].raw < pc.first + pc.count &&
                              ph::str_eq(c.members[l[k].raw].name, "m_worldMatrix");
        const bool is_parent = l[k].raw >= pc.first && l[k].raw < pc.first + pc.count &&
                               ph::str_eq(c.members[l[k].raw].name, "m_parent");
        const uint32_t p = l[k].parent;
        if (p >= count) {
            if (is_world) {
                return fail(f, SC_NODE, 1, p);
            }
            continue;   // never walked: a parent past the block is refused where it is used
        }
        if (seen[p] == 0) {
            seen[p] = 1;
            order[n_order++] = p;
            wmi[p] = -1;
            par[p] = -1;
        }
        if (is_world) {
            wmi[p] = l[k].obj;
        } else if (is_parent) {
            par[p] = l[k].obj;
        }
    }
    for (uint32_t k = 0; k < n_order; ++k) {
        const uint32_t n = order[k];
        if (wmi[n] < 0) {
            continue;
        }
        if (static_cast<uint64_t>(wmi[n]) >= wm_count) {
            return fail(f, SC_NODE, 2, n);
        }
        double m[4][4];
        if (!local_of(s, static_cast<uint32_t>(nb), n, loc->offset, m)) {
            return fail(f, SC_NODE, 3, n);
        }
        int64_t p = par[n];
        uint32_t depth = 0;
        while (p >= 0 && depth < 64) {
            double lp[4][4];
            double next[4][4];
            if (!local_of(s, static_cast<uint32_t>(nb), static_cast<uint64_t>(p), loc->offset, lp)) {
                return fail(f, SC_NODE, 4, n);
            }
            mul4(m, lp, next);
            memcpy(m, next, sizeof(m));
            p = static_cast<uint64_t>(p) < count && seen[p] != 0 ? par[p] : -1;
            ++depth;
        }
        const uint32_t at = static_cast<uint32_t>(wmi[n]);
        memcpy(w->m[at], m, sizeof(m));
        w->has[at] = 1;
    }
    return SC_OK;
}

uint32_t materials(scene& s, mr::arena& mem, const blocks& bk, const ph::texts& imports, fault* f)
{
    const ph::cluster& c = s.c;
    ph::texts pdn;
    ph::texts arn;
    if (!ph::block_texts(c, mem, static_cast<uint32_t>(bk.pdef), &pdn) ||
        !ph::block_texts(c, mem, static_cast<uint32_t>(bk.aref), &arn)) {
        return fail(f, SC_TEXT, 1, 0);
    }
    const ph::member_desc* f_flag = ph::member(c, "PMaterial", "m_flag");
    const int64_t mev = ph::member_index(c, "PMaterial", "m_effectVariant");
    const int64_t mpb = ph::member_index(c, "PMaterial", "m_parameterBuffer");
    if (f_flag == nullptr || mev < 0 || mpb < 0) {
        return fail(f, SC_CLASS, 10, 0);
    }
    const uint32_t count = static_cast<uint32_t>(c.blocks[bk.mat].count);
    s.mat_count = count;
    s.mats = static_cast<material*>(mr::arena_zalloc(mem, sizeof(material) * (count + 1ull)));
    int64_t* buffer = static_cast<int64_t*>(mr::arena_alloc(mem, 8ull * count + 8));
    if (s.mats == nullptr || buffer == nullptr) {
        return fail(f, SC_MEMORY, 0, 0);
    }
    for (uint32_t m = 0; m < count; ++m) {
        material& mt = s.mats[m];
        mt.index = m;
        const uint64_t at = ph::object_at(c, static_cast<uint32_t>(bk.mat), m, f_flag->offset, 4);
        if (at == UINT64_MAX) {
            return fail(f, SC_MATERIAL, 1, m);
        }
        mt.flag = le32(c.d + at);
        buffer[m] = -1;
    }
    const ph::link* al = ph::olinks_of(c, static_cast<uint32_t>(bk.aref));
    for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(bk.aref)); ++k) {
        if (al[k].shared >= 0) {
            continue;
        }
        if (al[k].block >= c.block_count) {
            return fail(f, SC_LINK, 1, k);
        }
        if (!ph::block_is(c, al[k].block, "PMaterial") || al[k].parent >= arn.count ||
            (arn.has[al[k].parent] & 1u) == 0) {
            continue;
        }
        if (al[k].obj < count) {
            s.mats[al[k].obj].name = after_hash(arn.first[al[k].parent]);
        }
    }
    const ph::link* ml = ph::olinks_of(c, static_cast<uint32_t>(bk.mat));
    for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(bk.mat)); ++k) {
        const ph::link& l = ml[k];
        if (l.raw == mev && l.shared >= 0) {
            bool bad = false;
            str path;
            const bool found = shared_import(s, imports, l, &path, &bad);
            if (bad || l.parent >= count) {
                return fail(f, SC_LINK, 2, k);
            }
            s.mats[l.parent].has_variant = found;
            s.mats[l.parent].variant = path;
        } else if (l.raw == mpb && l.shared < 0) {
            if (l.parent >= count) {
                return fail(f, SC_LINK, 3, k);
            }
            buffer[l.parent] = l.block;
        }
    }
    const uint32_t pcount = static_cast<uint32_t>(c.blocks[bk.pdef].count);
    for (uint32_t m = 0; m < count; ++m) {
        material& mt = s.mats[m];
        if (buffer[m] < 0 || static_cast<uint64_t>(buffer[m]) >= c.block_count) {
            return fail(f, SC_MATERIAL, 2, m);
        }
        const uint32_t b = static_cast<uint32_t>(buffer[m]);
        const uint64_t base = c.blocks[b].at;
        const ph::link* bl = ph::olinks_of(c, b);
        const uint32_t bn = ph::olink_count(c, b);
        uint64_t d0 = 0;
        uint64_t dn = 0;
        for (uint32_t k = 0; k < bn; ++k) {
            if (bl[k].shared >= 0) {
                continue;
            }
            if (bl[k].block >= c.block_count) {
                return fail(f, SC_LINK, 4, m);
            }
            if (ph::block_is(c, bl[k].block, "PShaderParameterDefinition")) {
                d0 = bl[k].obj;
                dn = bl[k].count;
            }
        }
        if (d0 + dn > pcount) {
            return fail(f, SC_MATERIAL, 3, m);
        }
        for (uint64_t k = d0; k < d0 + dn; ++k) {
            const uint64_t a = ph::object_at(c, static_cast<uint32_t>(bk.pdef), k, 0, 9);
            if (a == UINT64_MAX) {
                return fail(f, SC_MATERIAL, 4, m);
            }
            const uint32_t ptype = c.d[a + 2];
            const uint32_t loc = le16(c.d + a + 5);
            const uint32_t size = le16(c.d + a + 7);
            if (ptype != 64 || (size != 4 && size != 8 && size != 12 && size != 16)) {
                continue;
            }
            if ((pdn.has[k] & 1u) == 0) {
                continue;
            }
            if (base + loc + size > c.n) {
                return fail(f, SC_MATERIAL, 5, m);
            }
            const str name = pdn.first[k];
            double v[4] = {};
            for (uint32_t q = 0; q < size / 4; ++q) {
                v[q] = lef32(c.d + base + loc + 4 * q);
            }
            if (ph::str_eq(name, "MaterialColour")) {
                mt.colour_n = size / 4;
                memcpy(mt.colour, v, sizeof(v));
            } else if (ph::str_eq(name, "AlphaThreshold")) {
                mt.alpha_threshold = v[0];
            } else if (ph::str_eq(name, "specularIntensity")) {
                mt.specular = v[0];
            } else if (ph::str_eq(name, "cubemapIntensity")) {
                mt.cube_intensity = v[0];
            } else if (ph::str_eq(name, "cubemapFactor")) {
                mt.cube_factor = v[0];
            }
        }
        for (uint32_t k = 0; k < bn; ++k) {
            bool bad = false;
            str path;
            const bool found = shared_import(s, imports, bl[k], &path, &bad);
            if (bad) {
                return fail(f, SC_LINK, 5, m);
            }
            if (!found || path.n == 0 || bl[k].field < 0) {
                continue;
            }
            for (uint64_t q = d0; q < d0 + dn; ++q) {
                const uint64_t a = ph::object_at(c, static_cast<uint32_t>(bk.pdef), q, 0, 9);
                if (a == UINT64_MAX) {
                    return fail(f, SC_MATERIAL, 6, m);
                }
                const uint32_t ptype = c.d[a + 2];
                const int64_t loc = le16(c.d + a + 5);
                const int64_t size = le16(c.d + a + 7);
                if ((ptype == 66 || ptype == 68) && loc <= bl[k].field && bl[k].field < loc + size &&
                    (pdn.has[q] & 1u) != 0 && ph::str_eq(pdn.first[q], "TextureSampler")) {
                    mt.has_texture = true;
                    mt.texture = path;
                }
            }
        }
    }
    return SC_OK;
}

uint32_t camera(scene& s, const worlds& w, fault* f)
{
    const ph::cluster& c = s.c;
    s.cam = persp{};
    const int32_t b = ph::first_block(c, "PCameraPerspective");
    if (b < 0) {
        return SC_OK;
    }
    const ph::member_desc* fov = ph::member(c, "PCameraPerspective", "m_FOV");
    const ph::member_desc* nearp = ph::member(c, "PCamera", "m_nearPlane");
    const ph::member_desc* farp = ph::member(c, "PCamera", "m_farPlane");
    const ph::member_desc* aspect = ph::member(c, "PCameraProjection", "m_aspect");
    if (fov == nullptr || nearp == nullptr || farp == nullptr || aspect == nullptr) {
        return fail(f, SC_CLASS, 30, 0);
    }
    const uint64_t a_fov = ph::object_at(c, static_cast<uint32_t>(b), 0, fov->offset, 4);
    const uint64_t a_near = ph::object_at(c, static_cast<uint32_t>(b), 0, nearp->offset, 4);
    const uint64_t a_far = ph::object_at(c, static_cast<uint32_t>(b), 0, farp->offset, 4);
    const uint64_t a_aspect = ph::object_at(c, static_cast<uint32_t>(b), 0, aspect->offset, 4);
    if (a_fov == UINT64_MAX || a_near == UINT64_MAX || a_far == UINT64_MAX || a_aspect == UINT64_MAX) {
        return fail(f, SC_CLASS, 31, 0);
    }
    const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(b));
    int64_t wm = -1;
    for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(b)); ++k) {
        if (l[k].shared >= 0) {
            continue;
        }
        if (l[k].block >= c.block_count) {
            return fail(f, SC_LINK, 6, k);
        }
        if (ph::block_is(c, l[k].block, "PWorldMatrix")) {
            wm = l[k].obj;
            break;
        }
    }
    if (wm < 0 || static_cast<uint64_t>(wm) >= w.count || w.has[wm] == 0) {
        return SC_OK;
    }
    const double (*m)[4] = w.m[wm];
    persp& p = s.cam;
    p.present = true;
    for (uint32_t k = 0; k < 3; ++k) {
        p.eye[k] = m[3][k];
    }
    for (uint32_t k = 0; k < 3; ++k) {
        const double fwd = -m[2][k];
        p.target[k] = p.eye[k] + fwd;
    }
    p.fov_deg = static_cast<double>(lef32(c.d + a_fov)) * RAD_TO_DEG;
    p.near_z = lef32(c.d + a_near);
    const double far = lef32(c.d + a_far);
    p.far_z = 1000.0 < far ? 1000.0 : far;
    p.aspect = lef32(c.d + a_aspect);
    return SC_OK;
}

int compare_pairs(const void* a, const void* b)
{
    const uint64_t* x = static_cast<const uint64_t*>(a);
    const uint64_t* y = static_cast<const uint64_t*>(b);
    if (x[0] != y[0]) {
        return x[0] < y[0] ? -1 : 1;
    }
    if (x[1] != y[1]) {
        return x[1] < y[1] ? -1 : 1;
    }
    return 0;
}

uint32_t validate(scene& s, mr::arena& mem, const blocks& bk, const worlds& w, poll& pl, fault* f)
{
    const ph::cluster& c = s.c;
    if (c.olink_total != c.h[ph::H_OLINK_COUNT] || c.alink_total != c.h[ph::H_ALINK_COUNT]) {
        return fail(f, SC_LINK_COUNTS, 0, 0);
    }
    if (s.seg_count != static_cast<uint32_t>(c.blocks[bk.seg].count)) {
        return fail(f, SC_COUNTS, 1, 0);
    }
    if (s.stream_count != static_cast<uint32_t>(c.blocks[bk.vs].count)) {
        return fail(f, SC_COUNTS, 2, 0);
    }
    const uint32_t dbc = static_cast<uint32_t>(c.blocks[bk.db].count);
    uint8_t* used = static_cast<uint8_t*>(mr::arena_zalloc(mem, dbc + 1ull));
    uint64_t* pairs = static_cast<uint64_t*>(mr::arena_alloc(mem, 16ull * (s.seg_count + s.stream_count + 1ull)));
    if (used == nullptr || pairs == nullptr) {
        return fail(f, SC_MEMORY, 0, 0);
    }
    uint32_t distinct = 0;
    for (uint32_t k = 0; k < s.stream_count; ++k) {
        const uint32_t db = s.streams[k].block;
        if (db < dbc && used[db] == 0) {
            used[db] = 1;
            ++distinct;
        }
    }
    if (distinct != dbc) {
        return fail(f, SC_COUNTS, 3, 0);
    }
    for (uint32_t k = 0; k < s.seg_count; ++k) {
        pairs[2 * k] = s.segs[k].ib_offset;
        pairs[2 * k + 1] = 2ull * s.segs[k].index_count;
    }
    qsort(pairs, s.seg_count, 16, compare_pairs);
    uint64_t end = 0;
    for (uint32_t k = 0; k < s.seg_count; ++k) {
        const uint64_t o = pairs[2 * k];
        if (o < end) {
            return fail(f, SC_IB, 1, k);
        }
        if (o - end != 0 && o - end != 2) {
            return fail(f, SC_IB, 2, k);
        }
        end = o + pairs[2 * k + 1];
    }
    if (end != c.h[ph::H_IB_SIZE]) {
        return fail(f, SC_IB, 3, 0);
    }
    for (uint32_t k = 0; k < s.stream_count; ++k) {
        pairs[2 * k] = s.streams[k].at - c.vb_at;
        pairs[2 * k + 1] = static_cast<uint64_t>(s.streams[k].nbytes) * s.streams[k].count;
    }
    qsort(pairs, s.stream_count, 16, compare_pairs);
    end = 0;
    for (uint32_t k = 0; k < s.stream_count; ++k) {
        if (k > 0 && pairs[2 * k] == pairs[2 * k - 2] && pairs[2 * k + 1] == pairs[2 * k - 1]) {
            continue;   // a set: one range counted once
        }
        if (pairs[2 * k] != end) {
            return fail(f, SC_VB, 1, k);
        }
        end = pairs[2 * k] + pairs[2 * k + 1];
    }
    if (end != c.h[ph::H_VB_SIZE]) {
        return fail(f, SC_VB, 2, 0);
    }
    for (uint32_t k = 0; k < s.seg_count; ++k) {
        const segment& g = s.segs[k];
        if (g.index_count == 0 || g.index_count % 3 != 0) {
            return fail(f, SC_INDEX, 1, g.index);
        }
        uint32_t lo = 0xFFFFFFFFu;
        uint32_t hi = 0;
        for (uint32_t q = 0; q < g.index_count; ++q) {
            const uint32_t v = le16(c.d + g.ib_at + 2ull * q);
            lo = v < lo ? v : lo;
            hi = v > hi ? v : hi;
        }
        if (hi >= g.vertex_count || hi != g.index_max || lo != g.index_min) {
            return fail(f, SC_INDEX, 2, g.index);
        }
    }
    const int32_t wmb = bk.wm;
    for (uint32_t m = 0; m < static_cast<uint32_t>(c.blocks[wmb].count); ++m) {
        if (w.has[m] == 0) {
            return fail(f, SC_WORLD, 1, m);
        }
    }
    double worst = 0.0;
    for (uint32_t m = 0; m < static_cast<uint32_t>(c.blocks[wmb].count); ++m) {
        const uint64_t at = ph::object_at(c, static_cast<uint32_t>(wmb), m, 0, 48);
        if (at == UINT64_MAX) {
            return fail(f, SC_WORLD, 2, m);
        }
        float v[12];
        memcpy(v, c.d + at, 48);
        const double r[4][3] = {{v[3], v[7], v[11]}, {v[0], v[1], v[2]}, {v[4], v[5], v[6]}, {v[8], v[9], v[10]}};
        for (uint32_t i = 0; i < 4; ++i) {
            for (uint32_t j = 0; j < 3; ++j) {
                worst = py_max(worst, fabs(r[i][j] - w.m[m][i][j]));
            }
        }
    }
    if (worst > 1e-4) {
        return fail(f, SC_WORLD, 3, 0);
    }
    worst = 0.0;
    for (uint32_t i = 0; i < s.inst_count; ++i) {
        const instance& in = s.inst[i];
        if (pl.stop(i)) {
            return fail(f, SC_CANCELLED, 0, i);
        }
        if (!in.has_bounds) {
            continue;
        }
        double lo[3] = {1e9, 1e9, 1e9};
        double hi[3] = {-1e9, -1e9, -1e9};
        for (uint32_t q = 0; q < in.seg_count; ++q) {
            const segment& g = s.segs[in.seg_first + q];
            const stream* p = either(s, g, "Vertex", "SkinnableVertex");
            if (p == nullptr || (p->count > 0 && p->ncomp < 3)) {
                return fail(f, SC_NORMAL, 1, g.index);
            }
            if (pl.spend(p->count)) {
                return fail(f, SC_WORK, 1, g.index);
            }
            for (uint32_t e = 0; e < p->count; ++e) {
                for (uint32_t k = 0; k < 3; ++k) {
                    const double v = value(s, *p, e, k);
                    lo[k] = py_min(lo[k], v);
                    hi[k] = py_max(hi[k], v);
                }
            }
        }
        double m = 0.0;
        for (uint32_t k = 0; k < 3; ++k) {
            const double e = py_max(fabs(lo[k] - in.bmin[k]), fabs(hi[k] - in.bmin[k] - in.bsize[k]));
            m = k == 0 ? e : py_max(m, e);
        }
        worst = py_max(worst, m);
    }
    if (worst > 1e-3) {
        return fail(f, SC_BOUNDS, 1, 0);
    }
    const int32_t pm = ph::first_block(c, "PMatrix4");
    if (pm >= 0 && c.blocks[pm].count > 0 &&
        ph::object_at(c, static_cast<uint32_t>(pm), static_cast<uint64_t>(c.blocks[pm].count - 1), 0, 64) ==
            UINT64_MAX) {
        return fail(f, SC_CLASS, 40, 0);
    }
    for (uint32_t k = 0; k < s.seg_count; ++k) {
        const segment& g = s.segs[k];
        const stream* n = find_stream(s, g, "Normal", 0);
        if (n == nullptr || n->count == 0) {
            n = find_stream(s, g, "SkinnableNormal", 0);
            if (n == nullptr) {
                return fail(f, SC_NORMAL, 2, g.index);
            }
        }
        if (n->count > 0 && n->ncomp < 3) {
            return fail(f, SC_NORMAL, 3, g.index);
        }
        const stream* col = find_stream(s, g, "Color", 0);
        if (col == nullptr) {
            return fail(f, SC_NORMAL, 4, g.index);
        }
        if (pl.stop(k)) {
            return fail(f, SC_CANCELLED, 1, k);
        }
        if (pl.spend(col->count)) {
            return fail(f, SC_WORK, 2, g.index);
        }
        const uint32_t nc = col->ncomp < 3 ? col->ncomp : 3;
        for (uint32_t e = 0; e < col->count; ++e) {
            for (uint32_t q = 0; q < nc; ++q) {
                if (!isfinite(value(s, *col, e, q))) {
                    return fail(f, SC_NORMAL, 5, g.index);
                }
            }
        }
    }
    return SC_OK;
}

}  // namespace

const stream* find_stream(const scene& s, const segment& g, const char* semantic, uint32_t set)
{
    for (uint32_t k = 0; k < g.stream_count; ++k) {
        const stream& st = s.streams[g.stream_first + k];
        if (st.set == set && ph::str_eq(st.semantic, semantic)) {
            return &st;
        }
    }
    return nullptr;
}

const stream* either(const scene& s, const segment& g, const char* a, const char* b)
{
    const stream* p = find_stream(s, g, a, 0);
    if (p != nullptr && p->count > 0) {
        return p;
    }
    return find_stream(s, g, b, 0);
}

double value(const scene& s, const stream& st, uint32_t element, uint32_t comp)
{
    const uint8_t* p = s.c.d + st.at + static_cast<uint64_t>(element) * st.nbytes;
    if (st.type == 19) {
        return p[comp];
    }
    return lef32(p + 4 * comp);
}

uint32_t load(scene& s, mr::arena& mem, const uint8_t* d, uint64_t n, fault* f, bool (*cancel)(void*), void* ctx)
{
    poll pl = {cancel, ctx, 0};
    *f = fault{};
    s = scene{};
    const uint32_t ce = ph::parse(s.c, mem, d, n, n, true);
    if (ce != ph::CL_OK) {
        return fail(f, SC_CLUSTER, ce, 0);
    }
    const ph::cluster& c = s.c;
    blocks bk = {};
    bk.mib = ph::first_block(c, "PMeshInstance");
    bk.mesh = ph::first_block(c, "PMesh");
    bk.seg = ph::first_block(c, "PMeshSegment");
    bk.db = ph::first_block(c, "PDataBlock");
    bk.vs = ph::first_block(c, "PVertexStream");
    bk.mat = ph::first_block(c, "PMaterial");
    bk.wm = ph::first_block(c, "PWorldMatrix");
    bk.imp = ph::first_block(c, "PAssetReferenceImport");
    bk.pdef = ph::first_block(c, "PShaderParameterDefinition");
    bk.bounds = ph::first_block(c, "PMeshInstanceBounds");
    bk.aref = ph::first_block(c, "PAssetReference");
    if (bk.mib < 0 || bk.mesh < 0 || bk.seg < 0 || bk.db < 0 || bk.vs < 0 || bk.mat < 0 || bk.wm < 0 || bk.imp < 0 ||
        bk.pdef < 0 || bk.bounds < 0 || bk.aref < 0) {
        return fail(f, SC_CLASS, 1, 0);
    }
    ph::texts imports;
    ph::texts names;
    if (!ph::block_texts(c, mem, static_cast<uint32_t>(bk.imp), &imports) ||
        !ph::block_texts(c, mem, static_cast<uint32_t>(bk.mib), &names)) {
        return fail(f, SC_TEXT, 2, 0);
    }
    const int64_t rdt = ph::member_index(c, "PVertexStream", "m_renderDataType");
    const int64_t f_streams = ph::ptr_field(c, "PDataBlockBase", "m_streams");
    const int64_t f_vd = ph::ptr_field(c, "PMeshSegmentD3D11", "m_vertexData");
    const int64_t f_ms = ph::ptr_field(c, "PMesh", "m_meshSegments");
    const int64_t f_dm = ph::ptr_field(c, "PMesh", "m_defaultMaterials");
    const int64_t mi_mesh = ph::member_index(c, "PMeshInstance", "m_mesh");
    const int64_t mi_wm = ph::member_index(c, "PMeshInstance", "m_localToWorldMatrix");
    const int64_t mi_bd = ph::member_index(c, "PMeshInstance", "m_bounds");
    const ph::member_desc* m_prim = ph::member(c, "PMeshSegmentBase", "m_primitiveType");
    const ph::member_desc* m_ix = ph::member(c, "PMeshSegmentD3D11", "m_indexData");
    const ph::member_desc* m_bmin = ph::member(c, "PMeshInstanceBounds", "m_min");
    const ph::member_desc* m_bsize = ph::member(c, "PMeshInstanceBounds", "m_size");
    static const char* const INSTANCE_FIELDS[] = {"m_flags", "m_extraFlag", "m_extraZBias", "m_farPlane",
                                                  "m_specularIntensity", "m_cubeMapIntensity", "m_cubeMapFactor",
                                                  "m_alphaThreshold", "m_specialRenderOrder",
                                                  "m_specialTextureWrapType"};
    const ph::member_desc* ifield[10];
    for (uint32_t k = 0; k < 10; ++k) {
        ifield[k] = ph::member(c, "PMeshInstance", INSTANCE_FIELDS[k]);
        if (ifield[k] == nullptr) {
            return fail(f, SC_CLASS, 3, k);
        }
    }
    if (rdt < 0 || f_streams < 0 || f_vd < 0 || f_ms < 0 || f_dm < 0 || mi_mesh < 0 || mi_wm < 0 || mi_bd < 0 ||
        m_prim == nullptr || m_ix == nullptr || m_bmin == nullptr || m_bsize == nullptr) {
        return fail(f, SC_CLASS, 2, 0);
    }
    const uint32_t vs_count = static_cast<uint32_t>(c.blocks[bk.vs].count);
    const uint32_t db_count = static_cast<uint32_t>(c.blocks[bk.db].count);
    const uint32_t seg_count = static_cast<uint32_t>(c.blocks[bk.seg].count);
    const uint32_t mesh_count = static_cast<uint32_t>(c.blocks[bk.mesh].count);
    const uint32_t mib_count = static_cast<uint32_t>(c.blocks[bk.mib].count);
    str* vs_sem = static_cast<str*>(mr::arena_zalloc(mem, sizeof(str) * (vs_count + 1ull)));
    pair32* db_vs = static_cast<pair32*>(mr::arena_zalloc(mem, sizeof(pair32) * (db_count + 1ull)));
    pair32* seg_db = static_cast<pair32*>(mr::arena_zalloc(mem, sizeof(pair32) * (seg_count + 1ull)));
    pair32* mesh_seg = static_cast<pair32*>(mr::arena_zalloc(mem, sizeof(pair32) * (mesh_count + 1ull)));
    inst_links* il = static_cast<inst_links*>(mr::arena_zalloc(mem, sizeof(inst_links) * (mib_count + 1ull)));
    const uint32_t mesh_links = ph::olink_count(c, static_cast<uint32_t>(bk.mesh));
    mesh_mat* mm = static_cast<mesh_mat*>(mr::arena_alloc(mem, sizeof(mesh_mat) * (mesh_links + 1ull)));
    if (vs_sem == nullptr || db_vs == nullptr || seg_db == nullptr || mesh_seg == nullptr || il == nullptr ||
        mm == nullptr) {
        return fail(f, SC_MEMORY, 0, 0);
    }
    {
        const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(bk.vs));
        for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(bk.vs)); ++k) {
            if (l[k].shared < 0 || l[k].raw != rdt) {
                continue;
            }
            if (static_cast<uint64_t>(l[k].shared) >= c.shared_count) {
                return fail(f, SC_LINK, 10, k);
            }
            if (l[k].parent < vs_count) {
                vs_sem[l[k].parent] = rstrip_nul(c.shared[l[k].shared].data);
                if (vs_sem[l[k].parent].p == nullptr) {
                    vs_sem[l[k].parent].p = c.d;   // an empty name, still present
                }
            }
        }
    }
    {
        const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(bk.db));
        for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(bk.db)); ++k) {
            if (l[k].field != f_streams) {
                continue;
            }
            if (l[k].block >= c.block_count) {
                return fail(f, SC_LINK, 11, k);
            }
            if (ph::block_is(c, l[k].block, "PVertexStream") && l[k].parent < db_count) {
                db_vs[l[k].parent] = {l[k].obj, l[k].count, true};
            }
        }
    }
    {
        const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(bk.seg));
        for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(bk.seg)); ++k) {
            if (l[k].field != f_vd || l[k].shared >= 0) {
                continue;
            }
            if (l[k].block >= c.block_count) {
                return fail(f, SC_LINK, 12, k);
            }
            if (ph::block_is(c, l[k].block, "PDataBlock") && l[k].parent < seg_count) {
                seg_db[l[k].parent] = {l[k].obj, l[k].count, true};
            }
        }
    }
    uint32_t mm_count = 0;
    {
        const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(bk.mesh));
        for (uint32_t k = 0; k < mesh_links; ++k) {
            if (l[k].shared >= 0) {
                continue;
            }
            if (l[k].field == f_ms) {
                if (l[k].block >= c.block_count) {
                    return fail(f, SC_LINK, 13, k);
                }
                if (ph::block_is(c, l[k].block, "PMeshSegment")) {
                    if (l[k].parent < mesh_count) {
                        mesh_seg[l[k].parent] = {l[k].obj, l[k].count, true};
                    }
                    continue;
                }
            }
            if (l[k].field == f_dm) {
                if (l[k].block >= c.block_count) {
                    return fail(f, SC_LINK, 14, k);
                }
                if (ph::block_is(c, l[k].block, "PMaterial")) {
                    mm[mm_count++] = {l[k].parent, l[k].count, l[k].obj};
                }
            }
        }
    }
    {
        const ph::link* l = ph::olinks_of(c, static_cast<uint32_t>(bk.mib));
        for (uint32_t k = 0; k < ph::olink_count(c, static_cast<uint32_t>(bk.mib)); ++k) {
            if (l[k].shared >= 0 || l[k].parent >= mib_count) {
                continue;
            }
            inst_links& e = il[l[k].parent];
            e.has = true;
            if (l[k].raw == mi_mesh && l[k].field < 0) {
                e.has_mesh = true;
                e.mesh = l[k].obj;
            } else if (l[k].raw == mi_wm && l[k].field < 0) {
                e.has_world = true;
                e.world = l[k].obj;
            } else if (l[k].raw == mi_bd && l[k].field < 0) {
                e.has_bounds = true;
                e.bounds = l[k].obj;
            }
        }
    }
    uint32_t e = materials(s, mem, bk, imports, f);
    if (e != SC_OK) {
        return e;
    }
    // instances, segments, streams
    s.inst_count = mib_count;
    s.inst = static_cast<instance*>(mr::arena_zalloc(mem, sizeof(instance) * (mib_count + 1ull)));
    uint64_t seg_total = 0;
    for (uint32_t i = 0; i < mib_count; ++i) {
        if (!il[i].has || !il[i].has_mesh || il[i].mesh >= mesh_count || !mesh_seg[il[i].mesh].has) {
            return fail(f, SC_LINK, 20, i);
        }
        seg_total += mesh_seg[il[i].mesh].count;
    }
    if (seg_total > seg_count) {
        return fail(f, SC_COUNTS, 1, 0);
    }
    s.segs = static_cast<segment*>(mr::arena_zalloc(mem, sizeof(segment) * (seg_total + 1)));
    const uint32_t stream_cap = vs_count + 1;
    s.streams = static_cast<stream*>(mr::arena_zalloc(mem, sizeof(stream) * (stream_cap + 1ull)));
    if (s.inst == nullptr || s.segs == nullptr || s.streams == nullptr) {
        return fail(f, SC_MEMORY, 0, 0);
    }
    for (uint32_t i = 0; i < mib_count; ++i) {
        if (pl.stop(i)) {
            return fail(f, SC_CANCELLED, 2, i);
        }
        instance& in = s.inst[i];
        const inst_links& e2 = il[i];
        in.index = i;
        if (i < names.count && (names.has[i] & 1u) != 0) {
            in.name = names.first[i];
        }
        if (!e2.has_world) {
            return fail(f, SC_LINK, 21, i);
        }
        const uint64_t wa = ph::object_at(c, static_cast<uint32_t>(bk.wm), e2.world, 0, 48);
        if (wa == UINT64_MAX) {
            return fail(f, SC_LINK, 22, i);
        }
        float wv[12];
        memcpy(wv, c.d + wa, 48);
        const double rows[4][3] = {{wv[3], wv[7], wv[11]}, {wv[0], wv[1], wv[2]}, {wv[4], wv[5], wv[6]},
                                   {wv[8], wv[9], wv[10]}};
        memcpy(in.world, rows, sizeof(rows));
        if (e2.has_bounds) {
            const uint64_t a0 = ph::object_at(c, static_cast<uint32_t>(bk.bounds), e2.bounds, m_bmin->offset, 12);
            const uint64_t a1 = ph::object_at(c, static_cast<uint32_t>(bk.bounds), e2.bounds, m_bsize->offset, 12);
            if (a0 == UINT64_MAX || a1 == UINT64_MAX) {
                return fail(f, SC_LINK, 23, i);
            }
            in.has_bounds = true;
            for (uint32_t k = 0; k < 3; ++k) {
                in.bmin[k] = lef32(c.d + a0 + 4 * k);
                in.bsize[k] = lef32(c.d + a1 + 4 * k);
            }
        }
        uint32_t fv[10];
        for (uint32_t k = 0; k < 10; ++k) {
            const uint64_t a = ph::object_at(c, static_cast<uint32_t>(bk.mib), i, ifield[k]->offset, 4);
            if (a == UINT64_MAX) {
                return fail(f, SC_LINK, 24, i);
            }
            fv[k] = le32(c.d + a);
        }
        in.extra_flag = fv[1];
        memcpy(&in.render_order, &fv[8], 4);
        memcpy(&in.alpha_threshold, &fv[7], 4);
        const pair32 ms = mesh_seg[e2.mesh];
        in.seg_first = s.seg_count;
        in.seg_count = ms.count;
        for (uint64_t sidx = ms.obj; sidx < static_cast<uint64_t>(ms.obj) + ms.count; ++sidx) {
            const uint64_t sa = ph::object_at(c, static_cast<uint32_t>(bk.seg), sidx, 0, 8);
            const uint64_t pa = ph::object_at(c, static_cast<uint32_t>(bk.seg), sidx, m_prim->offset, 4);
            const uint64_t ix = ph::object_at(c, static_cast<uint32_t>(bk.seg), sidx, m_ix->offset, 27);
            if (sa == UINT64_MAX || pa == UINT64_MAX || ix == UINT64_MAX) {
                return fail(f, SC_LINK, 25, i);
            }
            segment& g = s.segs[s.seg_count];
            g.index = static_cast<uint32_t>(sidx);
            g.slot = le32(c.d + sa);
            const int32_t prim = lei32(c.d + pa);
            g.index_min = le32(c.d + ix);
            g.index_max = le32(c.d + ix + 4);
            g.index_count = le32(c.d + ix + 8);
            const uint32_t itype = c.d[ix + 12];
            g.ib_offset = le32(c.d + ix + 19);
            const uint32_t isize = le32(c.d + ix + 23);
            if (itype != INDEX_U16 || prim != static_cast<int32_t>(PRIM_TRIANGLES) ||
                static_cast<uint64_t>(isize) != 2ull * g.index_count) {
                return fail(f, SC_SEGMENT, 1, g.index);
            }
            if (c.ib_at + g.ib_offset + 2ull * g.index_count > c.n) {
                return fail(f, SC_SEGMENT, 2, g.index);
            }
            g.ib_at = c.ib_at + g.ib_offset;
            g.material = -1;
            for (uint32_t q = mm_count; q > 0; --q) {
                if (mm[q - 1].mesh == e2.mesh && mm[q - 1].slot == g.slot) {
                    g.material = static_cast<int32_t>(mm[q - 1].mat);
                    break;
                }
            }
            if (g.material < 0 || static_cast<uint32_t>(g.material) >= s.mat_count) {
                return fail(f, SC_MATERIAL, 10, g.index);
            }
            if (sidx >= seg_count || !seg_db[sidx].has || seg_db[sidx].count == 0) {
                return fail(f, SC_LINK, 26, g.index);
            }
            g.stream_first = s.stream_count;
            const pair32 sd = seg_db[sidx];
            uint64_t vcount = 0;
            bool first_db = true;
            for (uint64_t db = sd.obj; db < static_cast<uint64_t>(sd.obj) + sd.count; ++db) {
                const uint64_t da = ph::object_at(c, static_cast<uint32_t>(bk.db), db, 0, 27);
                if (da == UINT64_MAX || !db_vs[db].has) {
                    return fail(f, SC_LINK, 27, g.index);
                }
                const uint64_t stride = le32(c.d + da);
                const uint64_t ne = le32(c.d + da + 4);
                const uint64_t voff = le32(c.d + da + 19);
                const uint64_t vsize = le32(c.d + da + 23);
                const pair32 vv = db_vs[db];
                if (first_db) {
                    vcount = ne;
                    first_db = false;
                }
                if (vsize != stride * ne || ne != vcount * vv.count) {
                    return fail(f, SC_STREAM, 1, g.index);
                }
                for (uint64_t v = vv.obj; v < static_cast<uint64_t>(vv.obj) + vv.count; ++v) {
                    const uint64_t va = ph::object_at(c, static_cast<uint32_t>(bk.vs), v, 0, 7);
                    stream_type st;
                    if (va == UINT64_MAX || !stream_type_of(c.d[va + 5], &st)) {
                        return fail(f, SC_STREAM, 2, g.index);
                    }
                    const uint64_t soff = le32(c.d + va);
                    if (st.nbytes != stride || soff % stride != 0 || soff + stride * vcount > vsize) {
                        return fail(f, SC_STREAM, 3, g.index);
                    }
                    if (vs_sem[v].p == nullptr) {
                        return fail(f, SC_LINK, 28, g.index);
                    }
                    if (s.stream_count >= stream_cap) {
                        return fail(f, SC_COUNTS, 2, 0);
                    }
                    const uint64_t at = c.vb_at + voff + soff;
                    if (at > c.n || stride * vcount > c.n - at) {
                        return fail(f, SC_STREAM, 4, g.index);
                    }
                    stream& out = s.streams[s.stream_count++];
                    out.semantic = vs_sem[v];
                    out.set = c.d[va + 6];
                    out.type = c.d[va + 5];
                    out.ncomp = st.ncomp;
                    out.nbytes = st.nbytes;
                    out.count = static_cast<uint32_t>(vcount);
                    out.block = static_cast<uint32_t>(db);
                    out.at = at;
                }
            }
            if (vcount > 0xFFFFFFFFull) {
                return fail(f, SC_STREAM, 5, g.index);
            }
            g.vertex_count = static_cast<uint32_t>(vcount);
            g.stream_count = s.stream_count - g.stream_first;
            ++s.seg_count;
        }
    }
    worlds w = {};
    e = node_worlds(s, mem, static_cast<uint32_t>(c.blocks[bk.wm].count), &w, f);
    if (e != SC_OK) {
        return e;
    }
    e = validate(s, mem, bk, w, pl, f);
    if (e != SC_OK) {
        return e;
    }
    return camera(s, w, f);
}

}  // namespace ilc::overlay::map_scene
