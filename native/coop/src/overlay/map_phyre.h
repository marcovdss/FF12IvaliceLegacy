// A PhyreEngine cluster (platform 11XD): namespace, blocks, shared data, link tables; pure, every offset checked.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "overlay/map_reader.h"

namespace ilc::overlay::map_phyre {

struct str {
    const uint8_t* p;
    uint32_t n;
};
bool str_eq(str s, const char* z);

enum hdr : uint32_t {
    H_MAGIC = 0, H_SIZE, H_NAMESPACE, H_PLATFORM, H_BLOCKS, H_ALINK_SIZE, H_ALINK_COUNT, H_OLINK_SIZE, H_OLINK_COUNT,
    H_OALINK_SIZE, H_OALINK_COUNT, H_PTR_IN_ARRAYS, H_SHARED_COUNT, H_SHARED_SIZE, H_TOTAL_DATA, H_HC_BLOCKS,
    H_HC_CHILDREN, H_PHYSICS, H_IB_SIZE, H_VB_SIZE, H_MAX_TEX, H_COUNT
};
constexpr uint32_t HEADER_BYTES = 84;

enum error : uint32_t {
    CL_OK = 0,
    CL_HEADER = 1,      // shorter than the header, or not "RYHP"
    CL_NAMESPACE = 2,   // the namespace tables do not fit
    CL_STRING = 3,      // a name is not NUL-terminated inside the data
    CL_CLASS = 4,       // a class's members out of range, or two classes of one name
    CL_BLOCK = 5,       // a block's class, sizes or data outside the cluster
    CL_SHARED = 6,      // a shared entry outside the cluster
    CL_LINKS = 7,       // a link table read past its end, a varint too long, or a value out of range
    CL_LINK_CASE = 8,
    CL_LINK_COUNT = 9,  // a block's links do not add up, or a table is not consumed exactly
    CL_LIMIT = 10,      // more classes, blocks, links or shared entries than the caps
    CL_MEMORY = 11,
    CL_BUFFERS = 12,    // the index and vertex buffers do not sit after the link tables
};

constexpr uint32_t TYPE_MAX = 4096;
constexpr uint32_t CLASS_MAX = 4096;
constexpr uint32_t MEMBER_MAX = 65536;
constexpr uint32_t BLOCK_MAX = 65536;
constexpr uint32_t SHARED_MAX = 1u << 20;
constexpr uint32_t LINK_MAX = 4u << 20;
constexpr int32_t OBJECT_MAX = 1 << 24;

struct member_desc {
    str name;
    uint32_t type, offset, size, flags;
};

struct class_desc {
    str name;
    uint32_t size;
    uint32_t first;     // into members
    uint32_t count;
};

struct block_desc {
    uint32_t cls;
    int32_t count;
    uint32_t data_size, objects_size, arrays_size;
    uint32_t array_links, object_links;
    uint64_t at;
    uint32_t stride;
    uint32_t olink_first, alink_first;   // into olinks / alinks
};

struct link {
    int64_t field;      // -1: the link names its member by index (raw)
    int64_t shared;     // -1: not shared data
    uint32_t parent, raw, block, obj, elem, count;
};

struct shared_desc {
    uint32_t type;
    str data;
};

struct cluster {
    const uint8_t* d;
    uint64_t n;            // bytes present (a prefix ends at links_end)
    uint64_t file_size;    // the whole file
    uint32_t h[H_COUNT];
    uint32_t type_count, class_count, member_count, block_count, shared_count;
    str* type_names;
    class_desc* classes;
    member_desc* members;
    block_desc* blocks;
    shared_desc* shared;
    link* olinks;
    link* alinks;
    uint32_t olink_total, alink_total;
    uint64_t data_end, links_end;
    uint64_t ib_at, vb_at;   // only when check_buffers
};

// Bytes from the start of the file up to the end of the link tables, from what is present so far. Returns false
// while more bytes are needed to tell (*need is then the next size to read), or on a bad header (*need = 0).
bool prefix_size(const uint8_t* d, uint64_t n, uint64_t file_size, uint64_t* need);

uint32_t parse(cluster& c, map_reader::arena& mem, const uint8_t* d, uint64_t n, uint64_t file_size,
               bool check_buffers);

// -1 when absent. Class names are unique (parse refuses two of one name).
int32_t class_of(const cluster& c, const char* name);
const member_desc* member(const cluster& c, const char* cls, const char* name);
// The member's index among every class's members, counted in class order (a link's raw value).
int64_t member_index(const cluster& c, const char* cls, const char* name);
// Offset a link's field names for a member: arrays (size code 5) point at their +4 pointer byte.
int64_t ptr_field(const cluster& c, const char* cls, const char* name);
int32_t first_block(const cluster& c, const char* name);
bool block_is(const cluster& c, uint32_t block, const char* name);
str type_name(const cluster& c, uint32_t type);
inline const link* olinks_of(const cluster& c, uint32_t b) { return c.olinks + c.blocks[b].olink_first; }
inline const link* alinks_of(const cluster& c, uint32_t b) { return c.alinks + c.blocks[b].alink_first; }
inline uint32_t olink_count(const cluster& c, uint32_t b) { return c.blocks[b].object_links; }
inline uint32_t alink_count(const cluster& c, uint32_t b) { return c.blocks[b].array_links; }
// Byte offset of object i of block b, or UINT64_MAX when [at, at + span) is not inside the bytes present.
uint64_t object_at(const cluster& c, uint32_t b, uint64_t i, uint64_t field_off, uint64_t span);

// Per-object texts of a block's array tail: first = last text under the object's first key; key0/key1 = last under 0/1.
struct texts {
    str* first;
    str* key0;
    str* key1;
    uint8_t* has;    // bit 0 first, 1 key0, 2 key1
    uint32_t* order; // objects in the order they were first given a text
    uint32_t order_count;
    uint32_t count;  // the block's object count
};
bool block_texts(const cluster& c, map_reader::arena& mem, uint32_t b, texts* out);

}  // namespace ilc::overlay::map_phyre
