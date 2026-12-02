// One HD map cluster as a static scene (instances, segments, streams, materials, camera), structurally checked.
#pragma once

#include <stdint.h>

#include "overlay/map_phyre.h"
#include "overlay/map_reader.h"

namespace ilc::overlay::map_scene {

using map_phyre::str;

enum error : uint32_t {
    SC_OK = 0,
    SC_CLUSTER = 1,     // detail: map_phyre error
    SC_CLASS = 2,       // a class, block or member the scene needs is missing
    SC_LINK = 3,        // a link names an object, block or shared entry that is not there
    SC_SEGMENT = 4,     // a segment's primitive, index type or index range
    SC_STREAM = 5,      // a data block or vertex stream's layout
    SC_MATERIAL = 6,    // a segment with no material, a material with no parameter buffer, a bad parameter
    SC_TEXT = 7,        // a name table string
    SC_MEMORY = 8,
    SC_LINK_COUNTS = 9, // validation from here on
    SC_COUNTS = 10,     // segments, streams or data blocks not used exactly once
    SC_IB = 11,         // index ranges overlap or do not cover the index buffer
    SC_VB = 12,         // stream ranges do not tile the vertex buffer
    SC_INDEX = 13,      // an index at or past the segment's vertex count, or min/max differ from the stored ones
    SC_WORLD = 14,      // a world matrix with no node, or one that differs from its node chain
    SC_BOUNDS = 15,     // positions outside their instance bounds
    SC_NORMAL = 16,     // a segment with no position, normal or colour stream, or a non-finite colour
    SC_NODE = 17,       // the node chain names an object that is not there
    SC_CANCELLED = 18,
    SC_WORK = 19,       // more stream elements visited than WORK_MAX (one stream counted again for many segments)
};

constexpr uint64_t WORK_MAX = 1u << 23;

struct stream {
    str semantic;
    uint32_t set, type, ncomp, nbytes, count, block;
    uint64_t at;   // byte offset of element 0 in the cluster
};

struct segment {
    uint32_t index, slot;
    int32_t material;
    uint64_t ib_at;
    uint32_t ib_offset, index_count, index_min, index_max, vertex_count;
    uint32_t stream_first, stream_count;
};

struct instance {
    uint32_t index;
    double world[4][3];   // r0, r1, r2, t (row vectors)
    bool has_bounds;
    double bmin[3], bsize[3];
    uint32_t seg_first, seg_count;
    uint32_t extra_flag;
    int32_t render_order;
    float alpha_threshold;
    str name;          // the first text of its object ("nodename<N>" joins PS2 object N)
};

struct material {
    uint32_t index;
    str name;          // after the last '#'
    uint32_t flag;
    bool has_variant;
    str variant;
    bool has_texture;
    str texture;       // the TextureSampler import path
    uint32_t colour_n; // 0: none (1, 1, 1, 1)
    double colour[4];
    double alpha_threshold, specular, cube_intensity, cube_factor;
};

struct persp {
    bool present;
    double eye[3], target[3];
    double fov_deg, near_z, far_z, aspect;
};

struct scene {
    map_phyre::cluster c;
    instance* inst;
    uint32_t inst_count;
    segment* segs;
    uint32_t seg_count;
    stream* streams;
    uint32_t stream_count;
    material* mats;
    uint32_t mat_count;
    persp cam;
};

struct fault {
    uint32_t code;
    uint32_t detail;
    uint32_t index;
};

// `cancel` (may be null) is polled every POLL_EVERY instances or segments.
constexpr uint32_t POLL_EVERY = 64;
uint32_t load(scene& s, map_reader::arena& mem, const uint8_t* d, uint64_t n, fault* f, bool (*cancel)(void*),
              void* ctx);

// The segment's first stream of that semantic and set, or nullptr.
const stream* find_stream(const scene& s, const segment& g, const char* semantic, uint32_t set);
// Stream A unless it is missing or empty, else stream B.
const stream* either(const scene& s, const segment& g, const char* a, const char* b);
double value(const scene& s, const stream& st, uint32_t element, uint32_t comp);

// max and min that keep the first argument unless the second compares greater (less), NaN included.
inline double py_max(double a, double b) { return b > a ? b : a; }
inline double py_min(double a, double b) { return b < a ? b : a; }

}  // namespace ilc::overlay::map_scene
