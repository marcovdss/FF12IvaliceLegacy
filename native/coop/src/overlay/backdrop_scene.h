// The menu backdrop scene on the game's D3D11 device (renderer +0x108/+0x110); render thread only, inside guard::call.
#pragma once

#include <stdint.h>

namespace ilc::overlay::backdrop::scene {

constexpr uint32_t UPLOAD_BYTES_PER_FRAME = 4u << 20;
constexpr uint32_t UPLOAD_US_PER_FRAME = 2000;
constexpr uint32_t SS_SCALE = 2;          // the scene renders at this scale per axis, then a tent filter resolves it
constexpr uint32_t SS_EDGE_MAX = 4096;    // a 2x offscreen edge above this renders the scene at 1x instead
constexpr uint32_t BLUR_TAPS_MAX = 20;    // the compose's Gaussian taps each side of the centre at most
constexpr uint32_t NO_ZONE = 0xFFFFFFFFu;
constexpr uint32_t TIMER_FRAMES_MAX = 240; // render frames the draw's GPU timestamps may take to arrive

enum result : int32_t {
    SC_DRAWN = 0,
    SC_PENDING = 1,         // no pack yet, or its upload is still running
    SC_NO_RENDERER = 2,     // a renderer field is null or unreadable
    SC_DEVICE = 3,          // the texture or context does not belong to the renderer's device
    SC_DEVICE_REMOVED = 4,
    SC_UPLOAD = 5,          // a D3D11 object of the scene could not be created (final for that pack)
    SC_TARGET_QUERY = 6,    // the resource is not an ID3D11Texture2D
    SC_TARGET_DESC = 7,     // size, samples, slices, bind flags or format do not fit
    SC_VIEWS = 8,           // the render target view, the depth texture or its view could not be made
    SC_MAP = 9,             // the camera constants could not be written
    SC_REFUSED = 10,        // the pack was refused (backdrop_pack's why)
};
const char* result_name(int32_t r);

enum phase : uint32_t { PH_NONE = 0, PH_UPLOADING = 1, PH_READY = 2, PH_FAILED = 3 };

enum object_id : uint32_t {
    SO_NONE = 0, SO_VS, SO_PS, SO_LAYOUT, SO_VB, SO_IB, SO_CB, SO_SAMPLER, SO_RASTER, SO_BLEND, SO_DEPTH, SO_WHITE,
    SO_TEXTURE, SO_SRV,
};

// The draw's and the compose's own offscreen targets, for the host tests' forced failures (bits).
enum target_bit : uint32_t { TB_SS = 1, TB_SS_1X = 2, TB_BLUR = 4, TB_CACHE = 8 };

// The compose's look over the cached image: an even grade (a light blur, Focus Soft a stronger one, then saturation
// and brightness) on the whole scene, then a soft dark oval under each copy.
constexpr float GRADE_SATURATION = 0.75f;
constexpr float GRADE_BRIGHTNESS = 0.80f;
constexpr float OVAL_OPACITY = 0.55f;
constexpr float OVAL_WIDTH = 0.30f;       // half width per figure height: the full-opacity core reaches past the feet
constexpr float OVAL_FLAT_MIN = 0.25f;    // height / width, from the zone camera's view of the floor at the foot line
constexpr float OVAL_FLAT_MAX = 0.60f;
constexpr float FOOT_NDC_Y = 0.5f;        // the foot line (810 of 1080) below the centre, in half heights
constexpr uint32_t OVALS_MAX = 4;
// A live copy's feet: centre as fractions of the target's width and height, figure height as a fraction of its height.
struct oval {
    float x, y, h;
};
// The oval's height / width for a zone camera (row-vector view, Y up, looking down -Z), clamped.
float flatness(const float view[16], float cot_half_fov);

// Something to do this frame: objects to free, a pack to take, an upload running.
bool due(uint32_t want);
// Frees what `want` (backdrop_pack::wanted()) no longer covers, takes its pack, uploads one frame's share. SC_DRAWN
// once the scene is resident for that generation; SC_PENDING, SC_REFUSED, SC_UPLOAD or a device result otherwise.
int32_t pump(uint64_t renderer, uint32_t want);
// The resident scene into `resource` (the pool texture's ID3D11Texture2D, w x h), cleared first.
struct target_info {
    uint32_t w, h, format, samples, bind;
};
// The offscreen colour and depth targets live only inside the draw.
int32_t draw(uint64_t renderer, uint64_t resource, uint32_t w, uint32_t h, target_info* info);
void release();                 // every scene object and any pack still held (not the cached image)
uint32_t scene_zone();          // the zone of the pack taken for the current scene, NO_ZONE none

// ---- the cached image: one zone's sharp picture, kept after its scene and pack are freed ----
// The picture depends only on the zone, the target size and its format (static camera, ALT_STATE skipped); the focus,
// the grade and the ovals are applied by the compose. key_of packs what the game thread can compare; 0 matches nothing.
constexpr uint64_t key_of(uint32_t zone, uint32_t w, uint32_t h)
{
    return zone >= 0xFFFFu || w == 0 || h == 0 || w > 0xFFFFu || h > 0xFFFFu
               ? 0
               : (1ull << 63) | (static_cast<uint64_t>(zone) << 40) | (static_cast<uint64_t>(w) << 16) | h;
}
uint64_t cache_key();           // any thread: the image held now, 0 none
enum bake_where : uint32_t { BW_FIELD = 1, BW_OPEN = 2 };
// The resident scene drawn once into a new image (w x h, format) with its camera's oval flatness; the scene objects are
// freed after it and the kept pack of its zone is forgotten. SC_DRAWN once the image is published.
int32_t bake(uint64_t renderer, uint32_t w, uint32_t h, uint32_t format, uint32_t where);
// Whether `resource` can take the scene: a 2D texture of the renderer's device, w x h, one sample, render target.
int32_t describe(uint64_t renderer, uint64_t resource, uint32_t w, uint32_t h, target_info* info);
struct compose_in {
    float alpha;                // the fade: the result x alpha (1 the plain result)
    uint32_t soft;              // ILC_MENU_FOCUS_SOFT: the grade's stronger blur
    uint32_t count;             // ovals
    oval ovals[OVALS_MAX];
};
// The image into `resource`: the grade (blur, saturation, brightness) and the fade in two full-screen passes, then
// the ovals.
// SC_TARGET_DESC when its size or format is not the image's; SC_PENDING when there is no image.
int32_t compose(uint64_t renderer, uint64_t resource, const compose_in& in, target_info* info);
// The image no longer fits (option off, another zone) or its GPU timer is still out. Another render size is left to
// the key: the size getters report 1920 x 1080 while there is no target, which must not free the image.
bool cache_due(bool on, uint32_t zone);
// Frees a stale image (cache_due's rules plus another device) and reads the draw's GPU timer once it is there.
void cache_upkeep(uint64_t renderer, bool on, uint32_t zone);
void cache_drop();
bool cache_held();              // render thread: an image or its objects exist
void restore_after_fault();     // the state draw() saved, if it has not put it back
void abandon();                 // after a fault in release(): forget the objects (never touched again)

struct status_view {
    uint32_t phase;
    uint32_t gen;
    uint32_t textures;          // uploaded so far
    uint32_t texture_count;
    uint32_t upload_frames;
    uint32_t upload_ms;
    uint32_t bytes;             // uploaded so far
    uint32_t failed_object;     // object_id
    int32_t failed_hr;
    uint32_t failed_texture;
    uint32_t draws;             // draw calls of the last scene draw
    uint32_t scenes;            // scene draws done
    uint32_t scale;             // the last draw's supersampling per axis (0 none yet)
    uint32_t soft;              // the last compose used the stronger Focus Soft blur
    uint32_t ss_w, ss_h;        // the last draw's offscreen size
    uint32_t sigma_x100;        // the last compose's blur sigma in target pixels * 100 (0 no blur)
    uint32_t taps;              // its blur taps each side
    uint32_t anisotropy;        // the last scene sampler's MaxAnisotropy
    uint32_t fallbacks;         // draws that fell back from 2x to 1x, images whose blur target could not be made
    uint32_t maps;              // dynamic constant writes in the last scene draw
    uint32_t fixed_cbs;         // immutable per-pass constant buffers of the last uploaded scene
    // The cached image and its last build.
    uint32_t cache_zone;        // NO_ZONE none
    uint32_t cache_w, cache_h, cache_format;
    uint32_t cache_flat_x1000;  // its ovals' height / width * 1000
    uint32_t cache_bytes;       // its texture's size
    uint32_t bakes;             // images made
    uint32_t bake_where;        // bake_where of the last one
    uint32_t bake_us;           // its CPU time on the render thread, targets, draw and resolve included
    uint32_t bake_gpu_us;       // its GPU time from timestamps (0 not known)
    uint32_t timer;             // 0 none, 1 waiting, 2 read, 3 disjoint or not there in time
    uint32_t bake_upload_frames, bake_upload_ms;
    uint32_t bake_pack_ms;      // the worker's build or read time of its pack (0 kept)
    uint32_t bake_pack_source;  // 1 built, 2 the pack file
    uint32_t bake_pack_reused;
    uint32_t copies;            // images composed into a pool texture (fade steps included)
    uint32_t drops;             // images freed before use or after they went stale
    uint32_t graded;            // the last compose applied the even grade
    uint32_t ovals;             // and drew this many ovals
    uint32_t compose_us;        // its CPU time on the render thread
    uint32_t blur_held;         // the image's blur target exists
    uint32_t blurs;             // blur targets made
};
status_view status();

// ---- host tests ----
uint32_t test_saved_states(const char** out, uint32_t cap);
uint32_t test_bound_states(const char** out, uint32_t cap);
void test_fail_object(uint32_t object);   // the next upload reports that object as failed (0 off)
void test_set_fault(uint32_t where);      // 1: the next draw faults after bind; 2: the next compose, blur bound
void test_fail_targets(uint32_t bits);    // target_bit: those offscreen targets fail to be made
void test_force_scale(uint32_t scale);    // 0 the rule, 1 or 2 forced
void test_capture_targets(uint32_t on);   // the next draw's offscreen textures get one extra test reference
uint32_t test_captured_refs(uint32_t* out, uint32_t cap);   // their counts with only that reference left, then dropped
uint32_t test_read_cache(uint32_t* out, uint32_t cap);       // the image's pixels, 4 bytes each (0: none)
void test_set_timer(uint32_t on);         // 0: the image draw makes no GPU timestamps
void test_set_grade(uint32_t on);         // 0: the compose leaves the colours as they are (ovals still drawn)
void test_reset();

}  // namespace ilc::overlay::backdrop::scene
