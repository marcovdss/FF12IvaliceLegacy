// A bounded zlib decoder (RFC 1950/1951) for the archive's 64 KiB blocks; pure, reads and writes only its buffers.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace ilc::overlay::map_inflate {

enum error : uint32_t {
    IN_OK = 0,
    IN_INPUT = 1,      // the stream ends early
    IN_HEADER = 2,     // not a zlib header, a preset dictionary, or not deflate
    IN_BLOCK = 3,      // block type 3, or a stored length whose complement does not match
    IN_CODES = 4,      // a code length set that is over-subscribed, incomplete, or has no end-of-block code
    IN_SYMBOL = 5,     // a code with no symbol, or a length/distance symbol out of range
    IN_DISTANCE = 6,   // a distance before the start of the output
    IN_OUTPUT = 7,     // more output than cap
    IN_CHECK = 8,      // the Adler-32 trailer differs
};
const char* error_text(uint32_t e);

constexpr size_t WORK_SIZE = 16384;   // the caller's scratch (8-byte aligned) for the code tables

// Bytes after the trailer are ignored, as zlib.decompress does.
uint32_t zlib_decode(const uint8_t* in, size_t n, uint8_t* out, size_t cap, size_t* produced, void* work);

uint32_t adler32(const uint8_t* p, size_t n, uint32_t adler);   // start with 1

}  // namespace ilc::overlay::map_inflate
