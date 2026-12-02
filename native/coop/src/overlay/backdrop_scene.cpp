// Menu backdrop 3D scene, D3D11 side (see backdrop_scene.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11.h>
#include <string.h>

#include "overlay/backdrop_pack.h"
#include "overlay/backdrop_scene.h"
#include "overlay/backdrop_shaders.inc"
#include "overlay/bdpk.h"
#include "runtime/probe.h"

namespace ilc::overlay::backdrop::scene {
namespace {

constexpr uint32_t RENDERER_DEVICE = 0x108;
constexpr uint32_t RENDERER_CONTEXT = 0x110;
constexpr uint32_t MIN_W = 640;
constexpr uint32_t MIN_H = 360;
constexpr uint32_t CLASS_INSTANCES = 256;
constexpr uint32_t PS_SRV_SAVED = 16;   // the slots the target's own view may sit in while it becomes a render target

constexpr unsigned char VS_BYTES[] = {ILC_BACKDROP_VS_BYTES};
constexpr unsigned char PS_BYTES[] = {ILC_BACKDROP_PS_BYTES};
constexpr unsigned char RESOLVE_VS_BYTES[] = {ILC_BACKDROP_RESOLVE_VS_BYTES};
constexpr unsigned char RESOLVE_PS_BYTES[] = {ILC_BACKDROP_RESOLVE_PS_BYTES};
constexpr unsigned char COMPOSE_PS_BYTES[] = {ILC_BACKDROP_COMPOSE_PS_BYTES};
constexpr unsigned char OVAL_VS_BYTES[] = {ILC_BACKDROP_OVAL_VS_BYTES};
constexpr unsigned char OVAL_PS_BYTES[] = {ILC_BACKDROP_OVAL_PS_BYTES};
static_assert(sizeof(VS_BYTES) == ILC_BACKDROP_VS_SIZE && sizeof(PS_BYTES) == ILC_BACKDROP_PS_SIZE &&
                  sizeof(RESOLVE_VS_BYTES) == ILC_BACKDROP_RESOLVE_VS_SIZE &&
                  sizeof(RESOLVE_PS_BYTES) == ILC_BACKDROP_RESOLVE_PS_SIZE &&
                  sizeof(COMPOSE_PS_BYTES) == ILC_BACKDROP_COMPOSE_PS_SIZE &&
                  sizeof(OVAL_VS_BYTES) == ILC_BACKDROP_OVAL_VS_SIZE && sizeof(OVAL_PS_BYTES) == ILC_BACKDROP_OVAL_PS_SIZE,
              "backdrop_shaders.inc");
constexpr float BLUR_SIGMA_AT_768 = 1.5f;   // the grade's blur: sigma in target pixels at 768 lines, scaled with the height
constexpr float SOFT_SIGMA_AT_768 = 3.0f;   // Focus Soft
constexpr float FLAT_NO_CAMERA = 0.45f;     // the ovals' height / width when the camera gives none

constexpr float MIN_ALPHA = 1.0f / 510.0f;     // the engine's alpha-test floor
constexpr float PASS_A_SLACK = 0.0001f;        // the depth-only pass keeps a + 0.0001 >= ref
constexpr float NO_TEST = -1.0f;

enum depth_mode : uint8_t { D_WRITE = 0, D_READ = 1, D_ALWAYS = 2 };
// The four pack blends, then the depth-only pass's colour mask 0.
enum blend_slot : uint8_t { B_NONE = 0, B_ALPHA = 1, B_ADD = 2, B_SUB = 3, B_MASK = 4, B_COUNT = 5 };

// One pass: a version 2 record, or one of a two-pass record's two passes.
struct draw_item {
    uint32_t index_start;
    uint32_t index_count;
    float discard_below;   // the shader discards a < this (NO_TEST: never)
    int16_t texture;       // -1: white
    uint8_t depth;
    uint8_t blend;
    uint8_t alpha_out;     // 1: blended alpha min(a, 0.999); 0: 1
    uint8_t cb;            // its immutable constant buffer, CB_DYNAMIC: written into cb_draw
    uint8_t pad[2];
};
constexpr uint32_t ITEM_MAX = 2 * bdpk::DRAW_MAX;
constexpr uint32_t CB_FIXED_MAX = 32;     // distinct (discard, alpha output) pairs with their own buffer
constexpr uint8_t CB_DYNAMIC = 0xFF;
draw_item g_draws[ITEM_MAX];

template <typename T>
void drop(T*& p)
{
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

struct objects {
    ID3D11Device* device;   // not counted: every object below holds it
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11VertexShader* vs_resolve;
    ID3D11PixelShader* ps_resolve;
    ID3D11InputLayout* layout;
    ID3D11Buffer* vb;
    ID3D11Buffer* ib;
    ID3D11Buffer* cb_camera;
    ID3D11Buffer* cb_draw;     // a pass's discard and alpha output beyond the fixed pairs, rewritten when they change
    ID3D11Buffer* cb_fixed[CB_FIXED_MAX];
    uint32_t cb_fixed_count;
    ID3D11Buffer* cb_pass;     // the resolve's
    ID3D11SamplerState* sampler;
    ID3D11SamplerState* sampler_clamp;
    ID3D11RasterizerState* raster;
    ID3D11BlendState* blend[B_COUNT];
    ID3D11DepthStencilState* depth_write;
    ID3D11DepthStencilState* depth_read;
    ID3D11DepthStencilState* depth_always;
    ID3D11Texture2D* white;
    ID3D11ShaderResourceView* white_srv;
    ID3D11Texture2D* tex[bdpk::TEXTURE_MAX];
    ID3D11ShaderResourceView* srv[bdpk::TEXTURE_MAX];
    uint32_t draw_count;
    uint32_t texture_count;
    uint32_t anisotropy;
    bdpk::camera cam;
};
objects g_obj = {};

// Render thread state; the counters below are read by status() on any thread.
pack::loaded* g_pack = nullptr;       // held while uploading
volatile uint32_t g_phase = PH_NONE;
volatile uint32_t g_gen = 0;
volatile uint32_t g_next_tex = 0;
volatile uint32_t g_frames = 0;
volatile uint32_t g_upload_ms = 0;
volatile uint32_t g_bytes = 0;
volatile uint32_t g_failed_object = SO_NONE;
volatile int32_t g_failed_hr = 0;
volatile uint32_t g_failed_texture = 0;
volatile uint32_t g_last_draws = 0;
volatile uint32_t g_last_maps = 0;
volatile uint32_t g_scenes = 0;
volatile uint32_t g_test_fail = SO_NONE;
volatile uint32_t g_last_scale = 0;
volatile uint32_t g_last_soft = 0;
volatile uint32_t g_last_ss_w = 0;
volatile uint32_t g_last_ss_h = 0;
volatile uint32_t g_last_sigma = 0;
volatile uint32_t g_last_taps = 0;
volatile uint32_t g_fallbacks = 0;
volatile uint32_t g_test_fail_targets = 0;
volatile uint32_t g_force_scale = 0;
volatile uint32_t g_capture = 0;
uint64_t g_upload_t0 = 0;
uint32_t g_zone = NO_ZONE;            // the taken pack's zone, its build time and source
uint32_t g_pack_ms = 0;
uint32_t g_pack_source = 0;
uint32_t g_pack_reused = 0;

// The cached image and the objects that compose it into a pool texture. Render thread only, except the key.
struct cache_objects {
    ID3D11Device* device;
    ID3D11Texture2D* tex;
    ID3D11ShaderResourceView* srv;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;          // blur, grade and fade
    ID3D11VertexShader* vs_oval;
    ID3D11PixelShader* ps_oval;
    ID3D11SamplerState* sampler;
    ID3D11RasterizerState* raster;
    ID3D11BlendState* over;         // SRC_ALPHA / INV_SRC_ALPHA, the target's alpha kept
    ID3D11Buffer* cb_pass[2];       // the horizontal blur pass, the last full-screen pass
    ID3D11Buffer* cb_ovals;
    ID3D11Texture2D* blur;          // the horizontal blur pass, the image's size and format
    ID3D11RenderTargetView* blur_rtv;
    ID3D11ShaderResourceView* blur_srv;
    uint32_t blur_tried;            // one try per image
    ID3D11Query* timer[3];          // disjoint, before, after
    uint32_t timer_frames;
    uint32_t zone, w, h, format;
    float flat;                     // the ovals' height / width under this zone's camera
};
cache_objects g_cache = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                         {}, nullptr, nullptr, nullptr, nullptr, 0, {}, 0, NO_ZONE, 0, 0, 0, FLAT_NO_CAMERA};
volatile uint64_t g_cache_key = 0;
volatile uint32_t g_bakes = 0;
volatile uint32_t g_bake_where = 0;
volatile uint32_t g_bake_us = 0;
volatile uint32_t g_bake_gpu_us = 0;
volatile uint32_t g_timer_state = 0;
volatile uint32_t g_bake_upload_frames = 0;
volatile uint32_t g_bake_upload_ms = 0;
volatile uint32_t g_bake_pack_ms = 0;
volatile uint32_t g_bake_pack_source = 0;
volatile uint32_t g_bake_pack_reused = 0;
volatile uint32_t g_copies = 0;
volatile uint32_t g_drops = 0;
volatile uint32_t g_cache_bytes = 0;
volatile uint32_t g_timer_on = 1;
volatile uint32_t g_last_fixed_cbs = 0;   // the last uploaded scene's, kept after its objects are freed
volatile uint32_t g_last_anisotropy = 0;
volatile uint32_t g_grade_on = 1;
volatile uint32_t g_last_graded = 0;
volatile uint32_t g_last_ovals = 0;
volatile uint32_t g_cache_flat = 0;       // x 1000
volatile uint32_t g_compose_us = 0;
volatile uint32_t g_blurs = 0;
volatile uint32_t g_blur_held = 0;

uint64_t qpc_now()
{
    LARGE_INTEGER v;
    return QueryPerformanceCounter(&v) ? static_cast<uint64_t>(v.QuadPart) : 0;
}

uint64_t qpc_hz()
{
    LARGE_INTEGER hz;
    return QueryPerformanceFrequency(&hz) && hz.QuadPart > 0 ? static_cast<uint64_t>(hz.QuadPart) : 1;
}

template <typename T>
bool field(uint64_t renderer, uint32_t offset, T** out)
{
    uint64_t v = 0;
    if (!load_game(&v, reinterpret_cast<const void*>(renderer + offset), sizeof(v)) || v == 0) {
        return false;
    }
    *out = reinterpret_cast<T*>(v);
    return true;
}

void release_objects()
{
    for (uint32_t k = 0; k < bdpk::TEXTURE_MAX; ++k) {
        drop(g_obj.srv[k]);
        drop(g_obj.tex[k]);
    }
    drop(g_obj.white_srv);
    drop(g_obj.white);
    drop(g_obj.depth_always);
    drop(g_obj.depth_read);
    drop(g_obj.depth_write);
    for (ID3D11BlendState*& b : g_obj.blend) {
        drop(b);
    }
    drop(g_obj.raster);
    drop(g_obj.sampler_clamp);
    drop(g_obj.sampler);
    drop(g_obj.cb_pass);
    for (ID3D11Buffer*& b : g_obj.cb_fixed) {
        drop(b);
    }
    drop(g_obj.cb_draw);
    drop(g_obj.cb_camera);
    drop(g_obj.ib);
    drop(g_obj.vb);
    drop(g_obj.layout);
    drop(g_obj.ps_resolve);
    drop(g_obj.vs_resolve);
    drop(g_obj.ps);
    drop(g_obj.vs);
    g_obj = objects{};
}

void give_back_pack()
{
    if (g_pack != nullptr) {
        pack::retire(g_pack);
        g_pack = nullptr;
    }
}

bool failed(uint32_t object, HRESULT hr, uint32_t texture = 0)
{
    __atomic_store_n(&g_failed_object, object, __ATOMIC_RELAXED);
    __atomic_store_n(&g_failed_hr, static_cast<int32_t>(hr), __ATOMIC_RELAXED);
    __atomic_store_n(&g_failed_texture, texture, __ATOMIC_RELAXED);
    release_objects();
    give_back_pack();
    __atomic_store_n(&g_phase, PH_FAILED, __ATOMIC_RELEASE);
    return false;
}

bool forced_fail(uint32_t object)
{
    return __atomic_load_n(&g_test_fail, __ATOMIC_ACQUIRE) == object;
}

template <typename T>
bool made(HRESULT hr, T* p, uint32_t object, uint32_t texture = 0)
{
    if (FAILED(hr) || p == nullptr || forced_fail(object)) {
        return failed(object, FAILED(hr) ? hr : E_FAIL, texture);
    }
    return true;
}

HRESULT immutable_buffer(ID3D11Device* d, const void* data, uint32_t bytes, UINT bind, ID3D11Buffer** out)
{
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = bytes;
    bd.Usage = D3D11_USAGE_IMMUTABLE;
    bd.BindFlags = bind;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = data;
    return d->CreateBuffer(&bd, &init, out);
}

void add_pass(uint32_t& n, const bdpk::draw_rec& r, int16_t texture, uint8_t depth, uint8_t blend, float discard_below,
              uint8_t alpha_out)
{
    draw_item& it = g_draws[n++];
    it = draw_item{};
    it.index_start = r.index_start;
    it.index_count = r.index_count;
    it.discard_below = discard_below;
    it.texture = texture;
    it.depth = depth;
    it.blend = blend;
    it.alpha_out = alpha_out;
}

// The records in pack order as passes (FORMAT.md "Rendering a version 2 pack"). ALT_STATE records are skipped; a version
// 1 record takes the state a version 2 builder gives a draw without a PS2 object.
uint32_t pass_list(const pack::loaded& p)
{
    const bdpk::info& i = p.info;
    uint32_t n = 0;
    for (uint32_t k = 0; k < i.draw_count; ++k) {
        const bdpk::draw_rec r = bdpk::draw_at(p.data, i, k);
        uint32_t f = r.flags;
        float ref = r.alpha_ref;
        if (i.version == bdpk::VERSION_1) {
            if ((f & bdpk::DRAW_SHADOW_DECAL) != 0) {
                f = (bdpk::BLEND_ALPHA << bdpk::BLEND_SHIFT) | bdpk::DRAW_NO_ZWRITE | bdpk::DRAW_ALPHA_TEST;
                ref = 0.0f;
            } else if ((f & bdpk::DRAW_CUTOUT) != 0) {
                f = bdpk::DRAW_ALPHA_TEST;
                ref = 0.5f;
            } else {
                f = 0;
                ref = 0.0f;
            }
        }
        if ((f & bdpk::DRAW_ALT_STATE) != 0) {
            continue;
        }
        const int16_t tex = static_cast<int16_t>(bdpk::material_texture(p.data, i, r.material));
        const uint8_t blend = static_cast<uint8_t>((f >> bdpk::BLEND_SHIFT) & 3u);
        const uint8_t blended = blend != B_NONE ? 1 : 0;
        const float test = ref > MIN_ALPHA ? ref : MIN_ALPHA;
        if ((f & bdpk::DRAW_NO_ZTEST) != 0) {
            add_pass(n, r, tex, D_ALWAYS, blend, test, blended);
        } else if ((f & bdpk::DRAW_TWO_PASS) != 0) {
            if (blend == B_NONE) {
                add_pass(n, r, tex, D_WRITE, B_NONE, test, 0);
            } else {
                if ((f & bdpk::DRAW_NO_ZWRITE) == 0) {
                    add_pass(n, r, tex, D_WRITE, B_MASK, ref - PASS_A_SLACK, 0);
                }
                add_pass(n, r, tex, D_READ, blend, MIN_ALPHA, 1);
            }
        } else {
            const uint8_t depth = (f & bdpk::DRAW_NO_ZWRITE) != 0 ? D_READ : D_WRITE;
            add_pass(n, r, tex, depth, blend, (f & bdpk::DRAW_ALPHA_TEST) != 0 ? test : NO_TEST, blended);
        }
    }
    return n;
}

// The fixed objects, the geometry and the draw list: the first upload frame.
bool upload_base(ID3D11Device* d, const pack::loaded& p)
{
    const bdpk::info& i = p.info;
    g_obj.device = d;
    HRESULT hr = d->CreateVertexShader(VS_BYTES, sizeof(VS_BYTES), nullptr, &g_obj.vs);
    if (!made(hr, g_obj.vs, SO_VS)) {
        return false;
    }
    hr = d->CreatePixelShader(PS_BYTES, sizeof(PS_BYTES), nullptr, &g_obj.ps);
    if (!made(hr, g_obj.ps, SO_PS)) {
        return false;
    }
    hr = d->CreateVertexShader(RESOLVE_VS_BYTES, sizeof(RESOLVE_VS_BYTES), nullptr, &g_obj.vs_resolve);
    if (!made(hr, g_obj.vs_resolve, SO_VS)) {
        return false;
    }
    hr = d->CreatePixelShader(RESOLVE_PS_BYTES, sizeof(RESOLVE_PS_BYTES), nullptr, &g_obj.ps_resolve);
    if (!made(hr, g_obj.ps_resolve, SO_PS)) {
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    static_assert(bdpk::VERTEX_STRIDE == 36, "the layout above");
    hr = d->CreateInputLayout(elements, 4, VS_BYTES, sizeof(VS_BYTES), &g_obj.layout);
    if (!made(hr, g_obj.layout, SO_LAYOUT)) {
        return false;
    }
    hr = immutable_buffer(d, p.data + i.vertex_offset, i.vertex_count * bdpk::VERTEX_STRIDE, D3D11_BIND_VERTEX_BUFFER,
                          &g_obj.vb);
    if (!made(hr, g_obj.vb, SO_VB)) {
        return false;
    }
    hr = immutable_buffer(d, p.data + i.index_offset, i.index_count * 4, D3D11_BIND_INDEX_BUFFER, &g_obj.ib);
    if (!made(hr, g_obj.ib, SO_IB)) {
        return false;
    }
    D3D11_BUFFER_DESC cb = {};
    cb.ByteWidth = 64;
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = d->CreateBuffer(&cb, nullptr, &g_obj.cb_camera);
    if (!made(hr, g_obj.cb_camera, SO_CB)) {
        return false;
    }
    cb.ByteWidth = 32;
    hr = d->CreateBuffer(&cb, nullptr, &g_obj.cb_pass);
    if (!made(hr, g_obj.cb_pass, SO_CB)) {
        return false;
    }
    cb.ByteWidth = 16;
    hr = d->CreateBuffer(&cb, nullptr, &g_obj.cb_draw);
    if (!made(hr, g_obj.cb_draw, SO_CB)) {
        return false;
    }
    // Every pack texture carries its full mip chain (bdpk checks the levels), so the anisotropic taps have mips to use.
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_ANISOTROPIC;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxAnisotropy = d->GetFeatureLevel() >= D3D_FEATURE_LEVEL_9_3 ? D3D11_MAX_MAXANISOTROPY : 2;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr = d->CreateSamplerState(&sd, &g_obj.sampler);
    if (!made(hr, g_obj.sampler, SO_SAMPLER)) {
        return false;
    }
    g_obj.anisotropy = sd.MaxAnisotropy;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy = 1;
    hr = d->CreateSamplerState(&sd, &g_obj.sampler_clamp);
    if (!made(hr, g_obj.sampler_clamp, SO_SAMPLER)) {
        return false;
    }
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    hr = d->CreateRasterizerState(&rd, &g_obj.raster);
    if (!made(hr, g_obj.raster, SO_RASTER)) {
        return false;
    }
    // none, alpha (SRC_ALPHA / INV_SRC_ALPHA / ADD), add (SRC_ALPHA / ONE / ADD), subtract (SRC_ALPHA / ONE /
    // REV_SUBTRACT), and colour mask 0 for a two-pass draw's depth-only pass. Blends keep the target's alpha.
    for (uint32_t k = 0; k < B_COUNT; ++k) {
        D3D11_BLEND_DESC bl = {};
        D3D11_RENDER_TARGET_BLEND_DESC& rt = bl.RenderTarget[0];
        const bool on = k == B_ALPHA || k == B_ADD || k == B_SUB;
        rt.BlendEnable = on ? TRUE : FALSE;
        rt.SrcBlend = on ? D3D11_BLEND_SRC_ALPHA : D3D11_BLEND_ONE;
        rt.DestBlend = k == B_ALPHA ? D3D11_BLEND_INV_SRC_ALPHA : on ? D3D11_BLEND_ONE : D3D11_BLEND_ZERO;
        rt.BlendOp = k == B_SUB ? D3D11_BLEND_OP_REV_SUBTRACT : D3D11_BLEND_OP_ADD;
        rt.SrcBlendAlpha = on ? D3D11_BLEND_ZERO : D3D11_BLEND_ONE;
        rt.DestBlendAlpha = on ? D3D11_BLEND_ONE : D3D11_BLEND_ZERO;
        rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        rt.RenderTargetWriteMask = k == B_MASK ? 0 : D3D11_COLOR_WRITE_ENABLE_ALL;
        hr = d->CreateBlendState(&bl, &g_obj.blend[k]);
        if (!made(hr, g_obj.blend[k], SO_BLEND)) {
            return false;
        }
    }
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dd.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;   // reverse Z: 1 at the near plane, 0 at the far plane
    dd.StencilEnable = FALSE;
    dd.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
    dd.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
    dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    dd.BackFace = dd.FrontFace;
    hr = d->CreateDepthStencilState(&dd, &g_obj.depth_write);
    if (!made(hr, g_obj.depth_write, SO_DEPTH)) {
        return false;
    }
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    hr = d->CreateDepthStencilState(&dd, &g_obj.depth_read);
    if (!made(hr, g_obj.depth_read, SO_DEPTH)) {
        return false;
    }
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    hr = d->CreateDepthStencilState(&dd, &g_obj.depth_always);
    if (!made(hr, g_obj.depth_always, SO_DEPTH)) {
        return false;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = td.Height = 1;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const uint32_t white = 0xFFFFFFFFu;
    D3D11_SUBRESOURCE_DATA init = {&white, 4, 4};
    hr = d->CreateTexture2D(&td, &init, &g_obj.white);
    if (!made(hr, g_obj.white, SO_WHITE)) {
        return false;
    }
    hr = d->CreateShaderResourceView(g_obj.white, nullptr, &g_obj.white_srv);
    if (!made(hr, g_obj.white_srv, SO_WHITE)) {
        return false;
    }
    g_obj.draw_count = pass_list(p);
    // One immutable constant buffer per distinct (discard, alpha output) pair, up to CB_FIXED_MAX.
    for (uint32_t k = 0; k < g_obj.draw_count; ++k) {
        draw_item& it = g_draws[k];
        it.cb = CB_DYNAMIC;
        for (uint32_t q = 0; q < k && it.cb == CB_DYNAMIC; ++q) {
            if (g_draws[q].cb != CB_DYNAMIC && g_draws[q].discard_below == it.discard_below &&
                g_draws[q].alpha_out == it.alpha_out) {
                it.cb = g_draws[q].cb;
            }
        }
        if (it.cb == CB_DYNAMIC && g_obj.cb_fixed_count < CB_FIXED_MAX) {
            const float mode[4] = {it.discard_below, static_cast<float>(it.alpha_out), 0.0f, 0.0f};
            ID3D11Buffer*& b = g_obj.cb_fixed[g_obj.cb_fixed_count];
            hr = immutable_buffer(d, mode, sizeof(mode), D3D11_BIND_CONSTANT_BUFFER, &b);
            if (!made(hr, b, SO_CB)) {
                return false;
            }
            it.cb = static_cast<uint8_t>(g_obj.cb_fixed_count++);
        }
    }
    g_obj.texture_count = i.texture_count;
    g_obj.cam = i.cam;
    __atomic_store_n(&g_last_fixed_cbs, g_obj.cb_fixed_count, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_anisotropy, g_obj.anisotropy, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_bytes, i.vertex_count * bdpk::VERTEX_STRIDE + i.index_count * 4, __ATOMIC_RELAXED);
    return true;
}

bool upload_texture(ID3D11Device* d, const pack::loaded& p, uint32_t k, uint32_t* bytes)
{
    const bdpk::texture_rec t = bdpk::texture_at(p.data, p.info, k);
    D3D11_SUBRESOURCE_DATA levels[bdpk::MIP_MAX] = {};
    uint32_t sum = 0;
    for (uint32_t m = 0; m < t.mips; ++m) {
        const bdpk::mip_rec r = bdpk::mip_at(p.data, p.info, k, m);
        levels[m].pSysMem = p.data + r.offset;
        levels[m].SysMemPitch = r.pitch;
        levels[m].SysMemSlicePitch = r.size;
        sum += r.size;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = t.width;
    td.Height = t.height;
    td.MipLevels = t.mips;
    td.ArraySize = 1;
    td.Format = static_cast<DXGI_FORMAT>(t.format);
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    HRESULT hr = d->CreateTexture2D(&td, levels, &g_obj.tex[k]);
    if (!made(hr, g_obj.tex[k], SO_TEXTURE, k)) {
        return false;
    }
    hr = d->CreateShaderResourceView(g_obj.tex[k], nullptr, &g_obj.srv[k]);
    if (!made(hr, g_obj.srv[k], SO_SRV, k)) {
        return false;
    }
    *bytes += sum;
    return true;
}

// ---- the state guard ----
struct saved_state {
    uint32_t valid;
    ID3D11DeviceContext* context;
    ID3D11InputLayout* layout;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    ID3D11Buffer* vb;
    UINT vb_stride, vb_offset;
    ID3D11Buffer* ib;
    DXGI_FORMAT ib_format;
    UINT ib_offset;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11GeometryShader* gs;
    ID3D11HullShader* hs;
    ID3D11DomainShader* ds;
    UINT vs_n, ps_n, gs_n, hs_n, ds_n;
    ID3D11ClassInstance* vs_i[CLASS_INSTANCES];
    ID3D11ClassInstance* ps_i[CLASS_INSTANCES];
    ID3D11ClassInstance* gs_i[CLASS_INSTANCES];
    ID3D11ClassInstance* hs_i[CLASS_INSTANCES];
    ID3D11ClassInstance* ds_i[CLASS_INSTANCES];
    ID3D11Buffer* vs_cb0;
    ID3D11Buffer* ps_cb1;
    ID3D11ShaderResourceView* ps_srv[PS_SRV_SAVED];
    ID3D11SamplerState* ps_sampler;
    ID3D11RasterizerState* raster;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT viewport_n;
    D3D11_RECT scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT scissor_n;
    ID3D11BlendState* blend;
    FLOAT blend_factor[4];
    UINT sample_mask;
    ID3D11DepthStencilState* depth;
    UINT stencil_ref;
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
    ID3D11DepthStencilView* dsv;
};
saved_state g_saved = {};

// The draw's own references, released by the draw or by restore_after_fault after a fault inside it.
struct draw_refs {
    ID3D11Texture2D* tex;
    ID3D11RenderTargetView* rtv;
    ID3D11Texture2D* depth;            // the offscreen depth, ss_w x ss_h
    ID3D11DepthStencilView* dsv;
    ID3D11Texture2D* ss;               // the offscreen colour the scene renders into
    ID3D11RenderTargetView* ss_rtv;
    ID3D11ShaderResourceView* ss_srv;
};
draw_refs g_refs = {};
volatile uint32_t g_fault = 0;
ID3D11Texture2D* g_captured[3] = {};   // host tests only

void drop_offscreen()
{
    drop(g_refs.dsv);
    drop(g_refs.depth);
    drop(g_refs.ss_srv);
    drop(g_refs.ss_rtv);
    drop(g_refs.ss);
}

void drop_refs()
{
    drop_offscreen();
    drop(g_refs.rtv);
    drop(g_refs.tex);
}

void capture(uint32_t k, ID3D11Texture2D* t)
{
    if (__atomic_load_n(&g_capture, __ATOMIC_ACQUIRE) != 0 && t != nullptr && g_captured[k] == nullptr) {
        t->AddRef();
        g_captured[k] = t;
    }
}

bool target_failed(uint32_t bit)
{
    return (__atomic_load_n(&g_test_fail_targets, __ATOMIC_ACQUIRE) & bit) != 0;
}

bool colour_target(ID3D11Device* d, DXGI_FORMAT f, uint32_t w, uint32_t h, ID3D11Texture2D** t,
                   ID3D11RenderTargetView** rtv, ID3D11ShaderResourceView** srv)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = td.ArraySize = 1;
    td.Format = f;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return SUCCEEDED(d->CreateTexture2D(&td, nullptr, t)) && *t != nullptr &&
           SUCCEEDED(d->CreateRenderTargetView(*t, nullptr, rtv)) && *rtv != nullptr &&
           SUCCEEDED(d->CreateShaderResourceView(*t, nullptr, srv)) && *srv != nullptr;
}

bool offscreen(ID3D11Device* d, DXGI_FORMAT f, uint32_t w, uint32_t h, uint32_t bit)
{
    draw_refs& r = g_refs;
    D3D11_TEXTURE2D_DESC dd = {};
    dd.Width = w;
    dd.Height = h;
    dd.MipLevels = dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D32_FLOAT;
    dd.SampleDesc.Count = 1;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (target_failed(bit) || !colour_target(d, f, w, h, &r.ss, &r.ss_rtv, &r.ss_srv) ||
        FAILED(d->CreateTexture2D(&dd, nullptr, &r.depth)) || r.depth == nullptr ||
        FAILED(d->CreateDepthStencilView(r.depth, nullptr, &r.dsv)) || r.dsv == nullptr) {
        drop_offscreen();
        return false;
    }
    capture(0, r.ss);
    capture(1, r.depth);
    return true;
}

uint32_t pick_scale(uint32_t w, uint32_t h)
{
    const uint32_t forced = __atomic_load_n(&g_force_scale, __ATOMIC_ACQUIRE);
    if (forced == 1 || forced == SS_SCALE) {
        return forced;
    }
    return w * SS_SCALE <= SS_EDGE_MAX && h * SS_SCALE <= SS_EDGE_MAX ? SS_SCALE : 1;
}

// Sigma grows with the target height so the blur looks the same at every resolution.
void blur_shape(uint32_t h, bool strong, float* sigma, uint32_t* taps)
{
    float s = (strong ? SOFT_SIGMA_AT_768 : BLUR_SIGMA_AT_768) * static_cast<float>(h) / 768.0f;
    const float lo = strong ? 2.0f : 1.0f;
    const float hi = strong ? 8.0f : 4.0f;
    s = s < lo ? lo : s > hi ? hi : s;
    const float reach = 2.5f * s;
    uint32_t n = static_cast<uint32_t>(reach);
    n += static_cast<float>(n) < reach ? 1u : 0u;
    *sigma = s;
    *taps = n > BLUR_TAPS_MAX ? BLUR_TAPS_MAX : n;
}

struct pass_constants {
    float texel[4];
    float job[4];
};

struct compose_constants {
    float tap[4];
    float shape[4];
    float grade[4];
};

struct oval_constants {
    float oval[OVALS_MAX][4];
    float look[4];
};

constexpr const char* SAVED[] = {"IA.layout", "IA.topology", "IA.vb0", "IA.ib", "VS", "VS.cb0", "PS", "PS.cb1", "GS",
                                 "HS", "DS", "PS.srv0-15", "PS.sampler0", "RS.state", "RS.viewports", "RS.scissors",
                                 "OM.blend", "OM.depth", "OM.targets"};
constexpr const char* BOUND[] = {"IA.layout", "IA.topology", "IA.vb0", "IA.ib", "VS", "VS.cb0", "PS", "PS.cb1", "GS",
                                 "HS", "DS", "PS.srv0-15", "PS.sampler0", "RS.state", "RS.viewports", "OM.blend",
                                 "OM.depth", "OM.targets"};

void release_instances(ID3D11ClassInstance** list, UINT n)
{
    for (UINT k = 0; k < n && k < CLASS_INSTANCES; ++k) {
        drop(list[k]);
    }
}

void save(ID3D11DeviceContext* c)
{
    saved_state& s = g_saved;
    s.context = c;
    c->IAGetInputLayout(&s.layout);
    c->IAGetPrimitiveTopology(&s.topology);
    c->IAGetVertexBuffers(0, 1, &s.vb, &s.vb_stride, &s.vb_offset);
    c->IAGetIndexBuffer(&s.ib, &s.ib_format, &s.ib_offset);
    s.vs_n = s.ps_n = s.gs_n = s.hs_n = s.ds_n = CLASS_INSTANCES;
    c->VSGetShader(&s.vs, s.vs_i, &s.vs_n);
    c->PSGetShader(&s.ps, s.ps_i, &s.ps_n);
    c->GSGetShader(&s.gs, s.gs_i, &s.gs_n);
    c->HSGetShader(&s.hs, s.hs_i, &s.hs_n);
    c->DSGetShader(&s.ds, s.ds_i, &s.ds_n);
    c->VSGetConstantBuffers(0, 1, &s.vs_cb0);
    c->PSGetConstantBuffers(1, 1, &s.ps_cb1);
    c->PSGetShaderResources(0, PS_SRV_SAVED, s.ps_srv);
    c->PSGetSamplers(0, 1, &s.ps_sampler);
    c->RSGetState(&s.raster);
    s.viewport_n = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetViewports(&s.viewport_n, s.viewports);
    s.scissor_n = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetScissorRects(&s.scissor_n, s.scissors);
    c->OMGetBlendState(&s.blend, s.blend_factor, &s.sample_mask);
    c->OMGetDepthStencilState(&s.depth, &s.stencil_ref);
    c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, s.rtv, &s.dsv);
    s.valid = 1;
}

void restore()
{
    saved_state& s = g_saved;
    if (s.valid == 0 || s.context == nullptr) {
        return;
    }
    s.valid = 0;   // first: a fault inside the restore must not run it twice
    ID3D11DeviceContext* c = s.context;
    // The targets first: our render target view leaves the output stage before the shader views come back, or a
    // saved view of the same texture would be refused as a hazard.
    UINT n = 0;
    for (UINT k = 0; k < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++k) {
        if (s.rtv[k] != nullptr) {
            n = k + 1;
        }
    }
    c->OMSetRenderTargetsAndUnorderedAccessViews(n, n != 0 ? s.rtv : nullptr, s.dsv, 0,
                                                 D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    c->OMSetBlendState(s.blend, s.blend_factor, s.sample_mask);
    c->OMSetDepthStencilState(s.depth, s.stencil_ref);
    c->IASetInputLayout(s.layout);
    c->IASetPrimitiveTopology(s.topology);
    c->IASetVertexBuffers(0, 1, &s.vb, &s.vb_stride, &s.vb_offset);
    c->IASetIndexBuffer(s.ib, s.ib_format, s.ib_offset);
    c->VSSetShader(s.vs, s.vs_n != 0 ? s.vs_i : nullptr, s.vs_n);
    c->PSSetShader(s.ps, s.ps_n != 0 ? s.ps_i : nullptr, s.ps_n);
    c->GSSetShader(s.gs, s.gs_n != 0 ? s.gs_i : nullptr, s.gs_n);
    c->HSSetShader(s.hs, s.hs_n != 0 ? s.hs_i : nullptr, s.hs_n);
    c->DSSetShader(s.ds, s.ds_n != 0 ? s.ds_i : nullptr, s.ds_n);
    c->VSSetConstantBuffers(0, 1, &s.vs_cb0);
    c->PSSetConstantBuffers(1, 1, &s.ps_cb1);
    c->PSSetShaderResources(0, PS_SRV_SAVED, s.ps_srv);
    c->PSSetSamplers(0, 1, &s.ps_sampler);
    c->RSSetState(s.raster);
    c->RSSetViewports(s.viewport_n, s.viewport_n != 0 ? s.viewports : nullptr);
    c->RSSetScissorRects(s.scissor_n, s.scissor_n != 0 ? s.scissors : nullptr);
    drop(s.layout);
    drop(s.vb);
    drop(s.ib);
    drop(s.vs);
    drop(s.ps);
    drop(s.gs);
    drop(s.hs);
    drop(s.ds);
    release_instances(s.vs_i, s.vs_n);
    release_instances(s.ps_i, s.ps_n);
    release_instances(s.gs_i, s.gs_n);
    release_instances(s.hs_i, s.hs_n);
    release_instances(s.ds_i, s.ds_n);
    drop(s.vs_cb0);
    drop(s.ps_cb1);
    for (ID3D11ShaderResourceView*& v : s.ps_srv) {
        drop(v);
    }
    drop(s.ps_sampler);
    drop(s.raster);
    drop(s.blend);
    drop(s.depth);
    for (ID3D11RenderTargetView*& v : s.rtv) {
        drop(v);
    }
    drop(s.dsv);
    s.context = nullptr;
}

bool format_ok(uint32_t f)
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return true;
    default:
        return false;
    }
}

// view * projection (right-handed, reverse Z: depth 1 at the near plane, 0 at the far plane), row vectors.
void view_proj(const bdpk::camera& cam, float aspect, float out[16])
{
    const float h = cam.cot_half_fov;
    const float w = h / aspect;
    const float a = cam.near_z / (cam.far_z - cam.near_z);
    const float p[16] = {w, 0, 0, 0, 0, h, 0, 0, 0, 0, a, -1.0f, 0, 0, a * cam.far_z, 0};
    for (uint32_t r = 0; r < 4; ++r) {
        for (uint32_t c = 0; c < 4; ++c) {
            float v = 0.0f;
            for (uint32_t k = 0; k < 4; ++k) {
                v += cam.view[r * 4 + k] * p[k * 4 + c];
            }
            out[r * 4 + c] = v;
        }
    }
}

bool set_draw_mode(ID3D11DeviceContext* c, float discard_below, uint32_t alpha_out)
{
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(c->Map(g_obj.cb_draw, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || mapped.pData == nullptr) {
        return false;
    }
    const float mode[4] = {discard_below, static_cast<float>(alpha_out), 0.0f, 0.0f};
    memcpy(mapped.pData, mode, sizeof(mode));
    c->Unmap(g_obj.cb_draw, 0);
    return true;
}

void bind(ID3D11DeviceContext* c, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, uint32_t w, uint32_t h)
{
    const UINT stride = bdpk::VERTEX_STRIDE;
    const UINT offset = 0;
    c->OMSetRenderTargetsAndUnorderedAccessViews(1, &rtv, dsv, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    c->IASetInputLayout(g_obj.layout);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->IASetVertexBuffers(0, 1, &g_obj.vb, &stride, &offset);
    c->IASetIndexBuffer(g_obj.ib, DXGI_FORMAT_R32_UINT, 0);
    c->VSSetShader(g_obj.vs, nullptr, 0);
    c->PSSetShader(g_obj.ps, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0);
    c->HSSetShader(nullptr, nullptr, 0);
    c->DSSetShader(nullptr, nullptr, 0);
    c->VSSetConstantBuffers(0, 1, &g_obj.cb_camera);
    ID3D11ShaderResourceView* none[PS_SRV_SAVED] = {};
    c->PSSetShaderResources(0, PS_SRV_SAVED, none);
    c->PSSetSamplers(0, 1, &g_obj.sampler);
    c->RSSetState(g_obj.raster);
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<FLOAT>(w);
    vp.Height = static_cast<FLOAT>(h);
    vp.MaxDepth = 1.0f;
    c->RSSetViewports(1, &vp);
}

// The passes in order. False: a constant write failed and the rest was not drawn.
bool draw_groups(ID3D11DeviceContext* c, uint32_t* calls, uint32_t* maps)
{
    const FLOAT factor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ID3D11DepthStencilState* const depth[3] = {g_obj.depth_write, g_obj.depth_read, g_obj.depth_always};
    *calls = 0;
    *maps = 0;
    int32_t bound = -2;
    int32_t blend = -1;
    int32_t dmode = -1;
    ID3D11Buffer* cbuf = nullptr;
    float discard = 0.0f;
    int32_t alpha = -1;   // what cb_draw holds
    for (uint32_t k = 0; k < g_obj.draw_count; ++k) {
        const draw_item& it = g_draws[k];
        if (it.blend != blend) {
            c->OMSetBlendState(g_obj.blend[it.blend], factor, 0xFFFFFFFFu);
            blend = it.blend;
        }
        if (it.depth != dmode) {
            c->OMSetDepthStencilState(depth[it.depth], 0);
            dmode = it.depth;
        }
        ID3D11Buffer* want = it.cb != CB_DYNAMIC ? g_obj.cb_fixed[it.cb] : g_obj.cb_draw;
        if (it.cb == CB_DYNAMIC && (alpha < 0 || it.discard_below != discard || it.alpha_out != alpha)) {
            if (!set_draw_mode(c, it.discard_below, it.alpha_out)) {
                return false;
            }
            discard = it.discard_below;
            alpha = it.alpha_out;
            ++*maps;
        }
        if (want != cbuf) {
            c->PSSetConstantBuffers(1, 1, &want);
            cbuf = want;
        }
        if (it.texture != bound) {
            ID3D11ShaderResourceView* v = it.texture >= 0 ? g_obj.srv[it.texture] : g_obj.white_srv;
            c->PSSetShaderResources(0, 1, &v);
            bound = it.texture;
        }
        c->DrawIndexed(it.index_count, it.index_start, 0);
        ++*calls;
    }
    return true;
}

// The offscreen scene into the image through one tent resolve; the output is set first, so the view it reads is never
// still an output.
void resolve(ID3D11DeviceContext* c, ID3D11RenderTargetView* out, uint32_t w, uint32_t h)
{
    const FLOAT factor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g_obj.vs_resolve, nullptr, 0);
    c->PSSetShader(g_obj.ps_resolve, nullptr, 0);
    c->PSSetSamplers(0, 1, &g_obj.sampler_clamp);
    c->OMSetBlendState(g_obj.blend[B_NONE], factor, 0xFFFFFFFFu);
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<FLOAT>(w);
    vp.Height = static_cast<FLOAT>(h);
    vp.MaxDepth = 1.0f;
    c->RSSetViewports(1, &vp);
    c->OMSetRenderTargetsAndUnorderedAccessViews(1, &out, nullptr, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    c->PSSetShaderResources(0, 1, &g_refs.ss_srv);
    c->PSSetConstantBuffers(1, 1, &g_obj.cb_pass);
    c->Draw(3, 0);
}

// Each pass sets its output first, so the view it reads is never still an output.
void compose_passes(ID3D11DeviceContext* c, ID3D11RenderTargetView* out, uint32_t w, uint32_t h, bool blurred,
                    uint32_t ovals)
{
    const FLOAT factor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ID3D11ShaderResourceView* none[PS_SRV_SAVED] = {};
    c->PSSetShaderResources(0, PS_SRV_SAVED, none);
    c->OMSetBlendState(nullptr, factor, 0xFFFFFFFFu);
    c->OMSetDepthStencilState(nullptr, 0);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(g_cache.vs, nullptr, 0);
    c->PSSetShader(g_cache.ps, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0);
    c->HSSetShader(nullptr, nullptr, 0);
    c->DSSetShader(nullptr, nullptr, 0);
    c->PSSetSamplers(0, 1, &g_cache.sampler);
    c->RSSetState(g_cache.raster);
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<FLOAT>(w);
    vp.Height = static_cast<FLOAT>(h);
    vp.MaxDepth = 1.0f;
    c->RSSetViewports(1, &vp);
    if (blurred) {
        c->OMSetRenderTargetsAndUnorderedAccessViews(1, &g_cache.blur_rtv, nullptr, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS,
                                                     nullptr, nullptr);
        c->PSSetShaderResources(0, 1, &g_cache.srv);
        c->PSSetConstantBuffers(1, 1, &g_cache.cb_pass[0]);
        if (__atomic_load_n(&g_fault, __ATOMIC_RELAXED) == 2) {
            __atomic_store_n(&g_fault, 0u, __ATOMIC_RELAXED);
            asm volatile("movq 8, %%rax" : : : "rax", "memory");   // host tests: a load from address 8
        }
        c->Draw(3, 0);
    }
    c->OMSetRenderTargetsAndUnorderedAccessViews(1, &out, nullptr, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    c->PSSetShaderResources(0, 1, blurred ? &g_cache.blur_srv : &g_cache.srv);
    c->PSSetConstantBuffers(1, 1, &g_cache.cb_pass[1]);
    c->Draw(3, 0);
    if (ovals == 0) {
        return;
    }
    c->PSSetShaderResources(0, 1, none);
    c->OMSetBlendState(g_cache.over, factor, 0xFFFFFFFFu);
    c->VSSetShader(g_cache.vs_oval, nullptr, 0);
    c->PSSetShader(g_cache.ps_oval, nullptr, 0);
    c->VSSetConstantBuffers(0, 1, &g_cache.cb_ovals);
    c->Draw(6 * ovals, 0);
}

bool write_constants(ID3D11DeviceContext* c, ID3D11Buffer* b, const void* data, uint32_t bytes)
{
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(c->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || mapped.pData == nullptr) {
        return false;
    }
    memcpy(mapped.pData, data, bytes);
    c->Unmap(b, 0);
    return true;
}

uint32_t clamp_u32(uint64_t v) { return v > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(v); }

void drop_timer()
{
    for (ID3D11Query*& q : g_cache.timer) {
        drop(q);
    }
}

void free_cache()
{
    __atomic_store_n(&g_cache_key, 0ull, __ATOMIC_RELEASE);
    drop_timer();
    drop(g_cache.blur_srv);
    drop(g_cache.blur_rtv);
    drop(g_cache.blur);
    __atomic_store_n(&g_blur_held, 0u, __ATOMIC_RELAXED);
    drop(g_cache.cb_ovals);
    for (ID3D11Buffer*& b : g_cache.cb_pass) {
        drop(b);
    }
    drop(g_cache.over);
    drop(g_cache.raster);
    drop(g_cache.sampler);
    drop(g_cache.ps_oval);
    drop(g_cache.vs_oval);
    drop(g_cache.ps);
    drop(g_cache.vs);
    drop(g_cache.srv);
    drop(g_cache.tex);
    g_cache = cache_objects{};
    g_cache.zone = NO_ZONE;
    g_cache.flat = FLAT_NO_CAMERA;
    __atomic_store_n(&g_cache_bytes, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_cache_flat, 0u, __ATOMIC_RELAXED);
}

uint32_t format_bytes(uint32_t f)
{
    return f == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8u : 4u;
}

bool make_cache(ID3D11Device* d, uint32_t w, uint32_t h, uint32_t format)
{
    cache_objects& k = g_cache;
    k.device = d;
    if (target_failed(TB_CACHE) ||
        FAILED(d->CreateVertexShader(RESOLVE_VS_BYTES, sizeof(RESOLVE_VS_BYTES), nullptr, &k.vs)) || k.vs == nullptr ||
        FAILED(d->CreatePixelShader(COMPOSE_PS_BYTES, sizeof(COMPOSE_PS_BYTES), nullptr, &k.ps)) || k.ps == nullptr ||
        FAILED(d->CreateVertexShader(OVAL_VS_BYTES, sizeof(OVAL_VS_BYTES), nullptr, &k.vs_oval)) ||
        k.vs_oval == nullptr ||
        FAILED(d->CreatePixelShader(OVAL_PS_BYTES, sizeof(OVAL_PS_BYTES), nullptr, &k.ps_oval)) || k.ps_oval == nullptr) {
        return false;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = td.ArraySize = 1;
    td.Format = static_cast<DXGI_FORMAT>(format);
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(d->CreateTexture2D(&td, nullptr, &k.tex)) || k.tex == nullptr ||
        FAILED(d->CreateShaderResourceView(k.tex, nullptr, &k.srv)) || k.srv == nullptr) {
        return false;
    }
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    D3D11_BLEND_DESC bl = {};
    D3D11_RENDER_TARGET_BLEND_DESC& rt = bl.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
    rt.DestBlendAlpha = D3D11_BLEND_ONE;
    rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_BUFFER_DESC cb = {};
    cb.ByteWidth = sizeof(compose_constants);
    cb.Usage = D3D11_USAGE_DYNAMIC;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    cb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    static_assert(sizeof(compose_constants) % 16 == 0 && sizeof(oval_constants) % 16 == 0, "constant buffer sizes");
    if (FAILED(d->CreateSamplerState(&sd, &k.sampler)) || k.sampler == nullptr ||
        FAILED(d->CreateRasterizerState(&rd, &k.raster)) || k.raster == nullptr ||
        FAILED(d->CreateBlendState(&bl, &k.over)) || k.over == nullptr ||
        FAILED(d->CreateBuffer(&cb, nullptr, &k.cb_pass[0])) || k.cb_pass[0] == nullptr ||
        FAILED(d->CreateBuffer(&cb, nullptr, &k.cb_pass[1])) || k.cb_pass[1] == nullptr) {
        return false;
    }
    cb.ByteWidth = sizeof(oval_constants);
    if (FAILED(d->CreateBuffer(&cb, nullptr, &k.cb_ovals)) || k.cb_ovals == nullptr) {
        return false;
    }
    D3D11_QUERY_DESC qd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    bool timed = __atomic_load_n(&g_timer_on, __ATOMIC_ACQUIRE) != 0 && SUCCEEDED(d->CreateQuery(&qd, &k.timer[0])) &&
                 k.timer[0] != nullptr;
    qd.Query = D3D11_QUERY_TIMESTAMP;
    timed = timed && SUCCEEDED(d->CreateQuery(&qd, &k.timer[1])) && k.timer[1] != nullptr &&
            SUCCEEDED(d->CreateQuery(&qd, &k.timer[2])) && k.timer[2] != nullptr;
    if (!timed) {
        drop_timer();
    }
    return true;
}

bool cache_stale(bool on, uint32_t zone)
{
    return g_cache.tex != nullptr && (!on || zone != g_cache.zone);
}

float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

// The image's blur target, made at the first compose that needs it and kept with the image.
bool cache_blur(ID3D11Device* d)
{
    cache_objects& k = g_cache;
    if (k.blur_rtv != nullptr) {
        return true;
    }
    if (k.blur_tried != 0) {
        return false;
    }
    k.blur_tried = 1;
    if (target_failed(TB_BLUR) ||
        !colour_target(d, static_cast<DXGI_FORMAT>(k.format), k.w, k.h, &k.blur, &k.blur_rtv, &k.blur_srv)) {
        drop(k.blur_srv);
        drop(k.blur_rtv);
        drop(k.blur);
        __atomic_add_fetch(&g_fallbacks, 1u, __ATOMIC_RELAXED);
        return false;
    }
    capture(2, k.blur);
    __atomic_add_fetch(&g_blurs, 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_blur_held, 1u, __ATOMIC_RELAXED);
    return true;
}

// Pools whose shader values are linear: the grade converts to gamma and back around its own maths.
bool linear_format(uint32_t f)
{
    return f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
           f == DXGI_FORMAT_R16G16B16A16_FLOAT;
}

// One oval in clip space (centre xy, half axes zw) for a w x h target; false when it cannot be seen.
bool oval_clip(const oval& o, float flat, uint32_t w, uint32_t h, float out[4])
{
    if (!__builtin_isfinite(o.x) || !__builtin_isfinite(o.y) || !__builtin_isfinite(o.h) || !(o.h > 0.0f) ||
        o.h > 4.0f || o.x < -0.5f || o.x > 1.5f || o.y < -0.5f || o.y > 1.5f) {
        return false;
    }
    const float rx = OVAL_WIDTH * o.h * static_cast<float>(h);
    out[0] = o.x * 2.0f - 1.0f;
    out[1] = 1.0f - o.y * 2.0f;
    out[2] = rx * 2.0f / static_cast<float>(w);
    out[3] = rx * flat * 2.0f / static_cast<float>(h);
    return true;
}

}  // namespace

bool due(uint32_t want)
{
    const uint32_t ph = __atomic_load_n(&g_phase, __ATOMIC_ACQUIRE);
    const uint32_t gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    if (!pack::on(want)) {
        return ph != PH_NONE || g_pack != nullptr;
    }
    if (gen != pack::gen_of(want) && ph != PH_NONE) {
        return true;
    }
    return ph == PH_UPLOADING || ph == PH_READY || (ph == PH_NONE && pack::failed_gen() != pack::gen_of(want));
}

int32_t pump(uint64_t renderer, uint32_t want)
{
    const uint32_t gen = pack::gen_of(want);
    if (!pack::on(want) || (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != PH_NONE &&
                            __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE) != gen)) {
        release();
        if (!pack::on(want)) {
            return SC_PENDING;
        }
    }
    const uint32_t ph = __atomic_load_n(&g_phase, __ATOMIC_ACQUIRE);
    if (ph == PH_READY) {
        return SC_DRAWN;
    }
    if (ph == PH_FAILED) {
        return SC_UPLOAD;
    }
    if (pack::failed_gen() == gen) {
        return SC_REFUSED;
    }
    ID3D11Device* device = nullptr;
    if (renderer == 0 || !field(renderer, RENDERER_DEVICE, &device)) {
        return SC_NO_RENDERER;
    }
    if (ph == PH_UPLOADING && g_obj.device != device) {
        failed(SO_NONE, E_FAIL);
        return SC_DEVICE;
    }
    if (device->GetDeviceRemovedReason() != S_OK) {
        return SC_DEVICE_REMOVED;
    }
    const uint64_t t0 = qpc_now();
    uint32_t bytes = 0;
    if (ph == PH_NONE) {
        pack::loaded* p = pack::take(gen);
        if (p == nullptr) {
            return SC_PENDING;
        }
        g_pack = p;
        g_zone = p->zone;
        g_pack_ms = p->ms;
        g_pack_source = p->source;
        g_pack_reused = p->reused;
        __atomic_store_n(&g_gen, gen, __ATOMIC_RELEASE);
        __atomic_store_n(&g_next_tex, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_frames, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_bytes, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&g_failed_object, SO_NONE, __ATOMIC_RELAXED);
        __atomic_store_n(&g_failed_hr, 0, __ATOMIC_RELAXED);
        __atomic_store_n(&g_phase, PH_UPLOADING, __ATOMIC_RELEASE);
        g_upload_t0 = t0;
        if (!upload_base(device, *p)) {
            return SC_UPLOAD;
        }
        bytes = p->info.vertex_count * bdpk::VERTEX_STRIDE + p->info.index_count * 4;
    }
    __atomic_add_fetch(&g_frames, 1u, __ATOMIC_RELAXED);
    const uint64_t limit = qpc_hz() * UPLOAD_US_PER_FRAME / 1000000ull;
    uint32_t k = __atomic_load_n(&g_next_tex, __ATOMIC_RELAXED);
    while (k < g_obj.texture_count) {
        const uint32_t next = bdpk::texture_bytes(g_pack->data, g_pack->info, k);
        if (bytes != 0 && bytes + next > UPLOAD_BYTES_PER_FRAME) {
            break;   // the next frame takes it: only a frame's first object may cross the cap
        }
        if (!upload_texture(device, *g_pack, k, &bytes)) {
            return SC_UPLOAD;
        }
        ++k;
        __atomic_store_n(&g_next_tex, k, __ATOMIC_RELAXED);
        if (qpc_now() - t0 >= limit) {
            break;
        }
    }
    __atomic_add_fetch(&g_bytes, bytes, __ATOMIC_RELAXED);
    if (k < g_obj.texture_count) {
        return SC_PENDING;
    }
    give_back_pack();
    const uint64_t ms = (qpc_now() - g_upload_t0) * 1000ull / qpc_hz();
    __atomic_store_n(&g_upload_ms, ms > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<uint32_t>(ms), __ATOMIC_RELAXED);
    __atomic_store_n(&g_phase, PH_READY, __ATOMIC_RELEASE);
    return SC_DRAWN;
}

int32_t draw(uint64_t renderer, uint64_t resource, uint32_t w, uint32_t h, target_info* info)
{
    *info = target_info{};
    if (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != PH_READY) {
        return SC_PENDING;
    }
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    if (renderer == 0 || resource == 0 || !field(renderer, RENDERER_DEVICE, &device) ||
        !field(renderer, RENDERER_CONTEXT, &context)) {
        return SC_NO_RENDERER;
    }
    if (device != g_obj.device) {
        return SC_DEVICE;
    }
    if (device->GetDeviceRemovedReason() != S_OK) {
        return SC_DEVICE_REMOVED;
    }
    ID3D11DeviceContext* immediate = nullptr;
    device->GetImmediateContext(&immediate);
    const bool own_context = immediate == context;
    drop(immediate);
    if (!own_context) {
        return SC_DEVICE;
    }
    draw_refs& r = g_refs;
    IUnknown* unknown = reinterpret_cast<IUnknown*>(resource);
    if (FAILED(unknown->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&r.tex))) ||
        r.tex == nullptr) {
        r.tex = nullptr;
        return SC_TARGET_QUERY;
    }
    D3D11_TEXTURE2D_DESC td = {};
    r.tex->GetDesc(&td);
    info->w = td.Width;
    info->h = td.Height;
    info->format = td.Format;
    info->samples = td.SampleDesc.Count;
    info->bind = td.BindFlags;
    ID3D11Device* owner = nullptr;
    r.tex->GetDevice(&owner);
    const bool same = owner == device;
    drop(owner);
    if (!same) {
        drop_refs();
        return SC_DEVICE;
    }
    if (td.Width != w || td.Height != h || td.Width < MIN_W || td.Height < MIN_H || td.SampleDesc.Count != 1 ||
        td.ArraySize != 1 || td.MipLevels < 1 || (td.BindFlags & D3D11_BIND_RENDER_TARGET) == 0 || !format_ok(td.Format)) {
        drop_refs();
        return SC_TARGET_DESC;
    }
    if (FAILED(device->CreateRenderTargetView(r.tex, nullptr, &r.rtv)) || r.rtv == nullptr) {
        drop_refs();
        return SC_VIEWS;
    }
    uint32_t fell_back = 0;
    uint32_t scale = pick_scale(w, h);
    if (!offscreen(device, td.Format, w * scale, h * scale, scale > 1 ? TB_SS : TB_SS_1X)) {
        if (scale == 1 || !offscreen(device, td.Format, w, h, TB_SS_1X)) {
            drop_refs();
            return SC_VIEWS;
        }
        scale = 1;
        fell_back = 1;
    }
    const uint32_t sw = w * scale;
    const uint32_t sh = h * scale;
    float vp[16];
    view_proj(g_obj.cam, static_cast<float>(w) / static_cast<float>(h), vp);
    const pass_constants pass = {{1.0f / static_cast<float>(sw), 1.0f / static_cast<float>(sh), 0.0f, 0.0f},
                                 {0.0f, 0.0f, 0.0f, scale > 1 ? 1.0f : 0.0f}};
    if (!write_constants(context, g_obj.cb_camera, vp, sizeof(vp)) ||
        !write_constants(context, g_obj.cb_pass, &pass, sizeof(pass))) {
        drop_refs();
        return SC_MAP;
    }
    save(context);
    const FLOAT black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    bind(context, r.ss_rtv, r.dsv, sw, sh);
    context->ClearRenderTargetView(r.ss_rtv, black);
    context->ClearDepthStencilView(r.dsv, D3D11_CLEAR_DEPTH, 0.0f, 0);
    if (__atomic_load_n(&g_fault, __ATOMIC_RELAXED) == 1) {
        __atomic_store_n(&g_fault, 0u, __ATOMIC_RELAXED);
        asm volatile("movq 8, %%rax" : : : "rax", "memory");   // host tests: a load from address 8
    }
    uint32_t calls = 0;
    uint32_t maps = 0;
    if (!draw_groups(context, &calls, &maps)) {
        restore();
        drop_refs();
        return SC_MAP;
    }
    resolve(context, r.rtv, w, h);
    restore();
    drop_refs();
    __atomic_store_n(&g_last_draws, calls, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_maps, maps, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_scale, scale, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_ss_w, sw, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_ss_h, sh, __ATOMIC_RELAXED);
    if (fell_back != 0) {
        __atomic_add_fetch(&g_fallbacks, 1u, __ATOMIC_RELAXED);
    }
    __atomic_add_fetch(&g_scenes, 1u, __ATOMIC_RELAXED);
    return SC_DRAWN;
}

void release()
{
    release_objects();
    give_back_pack();
    g_zone = NO_ZONE;
    __atomic_store_n(&g_phase, PH_NONE, __ATOMIC_RELEASE);
}

uint32_t scene_zone() { return g_zone; }

uint64_t cache_key() { return __atomic_load_n(&g_cache_key, __ATOMIC_ACQUIRE); }

int32_t bake(uint64_t renderer, uint32_t w, uint32_t h, uint32_t format, uint32_t where)
{
    if (__atomic_load_n(&g_phase, __ATOMIC_ACQUIRE) != PH_READY) {
        return SC_PENDING;
    }
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    if (renderer == 0 || !field(renderer, RENDERER_DEVICE, &device) || !field(renderer, RENDERER_CONTEXT, &context)) {
        return SC_NO_RENDERER;
    }
    if (device != g_obj.device) {
        return SC_DEVICE;
    }
    if (device->GetDeviceRemovedReason() != S_OK) {
        return SC_DEVICE_REMOVED;
    }
    const uint32_t zone = g_zone;
    if (!format_ok(format) || w < MIN_W || h < MIN_H || key_of(zone, w, h) == 0) {
        return SC_TARGET_DESC;
    }
    cache_drop();   // one image at a time
    const uint64_t t0 = qpc_now();
    if (!make_cache(device, w, h, format)) {
        free_cache();
        return SC_VIEWS;
    }
    const bool timed = g_cache.timer[0] != nullptr;
    if (timed) {
        context->Begin(g_cache.timer[0]);
        context->End(g_cache.timer[1]);
    }
    target_info info = {};
    const int32_t r = draw(renderer, reinterpret_cast<uint64_t>(g_cache.tex), w, h, &info);
    if (timed) {
        context->End(g_cache.timer[2]);
        context->End(g_cache.timer[0]);
    }
    if (r != SC_DRAWN) {
        free_cache();
        return r;
    }
    const uint64_t us = (qpc_now() - t0) * 1000000ull / qpc_hz();
    g_cache.zone = zone;
    g_cache.w = w;
    g_cache.h = h;
    g_cache.format = format;
    g_cache.flat = flatness(g_obj.cam.view, g_obj.cam.cot_half_fov);
    g_cache.timer_frames = 0;
    __atomic_store_n(&g_cache_bytes, w * h * format_bytes(format), __ATOMIC_RELAXED);
    __atomic_store_n(&g_cache_flat, static_cast<uint32_t>(g_cache.flat * 1000.0f + 0.5f), __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_where, where, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_us, clamp_u32(us), __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_gpu_us, 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_timer_state, timed ? 1u : 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_upload_frames, __atomic_load_n(&g_frames, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_upload_ms, __atomic_load_n(&g_upload_ms, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_pack_ms, g_pack_ms, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_pack_source, g_pack_source, __ATOMIC_RELAXED);
    __atomic_store_n(&g_bake_pack_reused, g_pack_reused, __ATOMIC_RELAXED);
    release();
    pack::forget_kept(zone);
    __atomic_store_n(&g_cache_key, key_of(zone, w, h), __ATOMIC_RELEASE);
    __atomic_add_fetch(&g_bakes, 1u, __ATOMIC_RELEASE);
    return SC_DRAWN;
}

int32_t describe(uint64_t renderer, uint64_t resource, uint32_t w, uint32_t h, target_info* info)
{
    *info = target_info{};
    ID3D11Device* device = nullptr;
    if (renderer == 0 || resource == 0 || !field(renderer, RENDERER_DEVICE, &device)) {
        return SC_NO_RENDERER;
    }
    ID3D11Texture2D* tex = nullptr;
    IUnknown* unknown = reinterpret_cast<IUnknown*>(resource);
    if (FAILED(unknown->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) || tex == nullptr) {
        return SC_TARGET_QUERY;
    }
    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);
    info->w = td.Width;
    info->h = td.Height;
    info->format = td.Format;
    info->samples = td.SampleDesc.Count;
    info->bind = td.BindFlags;
    ID3D11Device* owner = nullptr;
    tex->GetDevice(&owner);
    const bool same = owner == device;
    drop(owner);
    drop(tex);
    if (!same) {
        return SC_DEVICE;
    }
    if (td.Width != w || td.Height != h || td.Width < MIN_W || td.Height < MIN_H || td.SampleDesc.Count != 1 ||
        td.ArraySize != 1 || td.MipLevels < 1 || (td.BindFlags & D3D11_BIND_RENDER_TARGET) == 0 || !format_ok(td.Format)) {
        return SC_TARGET_DESC;
    }
    return SC_DRAWN;
}

int32_t compose(uint64_t renderer, uint64_t resource, const compose_in& in, target_info* info)
{
    *info = target_info{};
    if (g_cache.tex == nullptr) {
        return SC_PENDING;
    }
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    if (renderer == 0 || resource == 0 || !field(renderer, RENDERER_DEVICE, &device) ||
        !field(renderer, RENDERER_CONTEXT, &context)) {
        return SC_NO_RENDERER;
    }
    if (device != g_cache.device) {
        return SC_DEVICE;
    }
    if (device->GetDeviceRemovedReason() != S_OK) {
        return SC_DEVICE_REMOVED;
    }
    ID3D11DeviceContext* immediate = nullptr;
    device->GetImmediateContext(&immediate);
    const bool own_context = immediate == context;
    drop(immediate);
    if (!own_context) {
        return SC_DEVICE;
    }
    draw_refs& r = g_refs;
    IUnknown* unknown = reinterpret_cast<IUnknown*>(resource);
    if (FAILED(unknown->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&r.tex))) ||
        r.tex == nullptr) {
        r.tex = nullptr;
        return SC_TARGET_QUERY;
    }
    D3D11_TEXTURE2D_DESC td = {};
    r.tex->GetDesc(&td);
    info->w = td.Width;
    info->h = td.Height;
    info->format = td.Format;
    info->samples = td.SampleDesc.Count;
    info->bind = td.BindFlags;
    ID3D11Device* owner = nullptr;
    r.tex->GetDevice(&owner);
    const bool same = owner == device;
    drop(owner);
    if (!same) {
        drop_refs();
        return SC_DEVICE;
    }
    if (td.Width != g_cache.w || td.Height != g_cache.h || td.Format != g_cache.format || td.SampleDesc.Count != 1 ||
        td.ArraySize != 1 || (td.BindFlags & D3D11_BIND_RENDER_TARGET) == 0) {
        drop_refs();
        return SC_TARGET_DESC;
    }
    const float alpha = in.alpha >= 1.0f ? 1.0f : in.alpha > 0.0f ? in.alpha : 0.0f;
    const bool graded = __atomic_load_n(&g_grade_on, __ATOMIC_ACQUIRE) != 0;
    oval_constants oc = {};
    uint32_t n = 0;
    for (uint32_t k = 0; k < in.count && k < OVALS_MAX; ++k) {
        n += oval_clip(in.ovals[k], g_cache.flat, td.Width, td.Height, oc.oval[n]) ? 1 : 0;
    }
    oc.look[0] = OVAL_OPACITY * alpha;
    const bool strong = in.soft != 0;
    bool blurred = graded;
    float sigma = 0.0f;
    uint32_t taps = 0;
    const uint64_t t0 = qpc_now();
    if (!graded && n == 0 && alpha >= 1.0f) {
        context->CopySubresourceRegion(r.tex, 0, 0, 0, 0, g_cache.tex, 0, nullptr);
    } else {
        if (FAILED(device->CreateRenderTargetView(r.tex, nullptr, &r.rtv)) || r.rtv == nullptr) {
            drop_refs();
            return SC_VIEWS;
        }
        blurred = blurred && cache_blur(device);
        if (blurred) {
            blur_shape(td.Height, strong, &sigma, &taps);
        }
        const float inv2s2 = blurred ? 1.0f / (2.0f * sigma * sigma) : 0.0f;
        const float t = static_cast<float>(taps);
        const float sat = graded ? GRADE_SATURATION : 1.0f;
        const float dim = graded ? GRADE_BRIGHTNESS : 1.0f;
        const float linear = graded && linear_format(td.Format) ? 1.0f : 0.0f;
        const compose_constants across = {{1.0f / static_cast<float>(td.Width), 0.0f, 0.0f, 0.0f},
                                          {t, inv2s2, 0.0f, 0.0f},
                                          {1.0f, 1.0f, 1.0f, 0.0f}};
        const compose_constants last = {{0.0f, blurred ? 1.0f / static_cast<float>(td.Height) : 0.0f, 0.0f, 0.0f},
                                        {blurred ? t : 0.0f, inv2s2, 0.0f, 0.0f},
                                        {sat, dim, alpha, linear}};
        if ((blurred && !write_constants(context, g_cache.cb_pass[0], &across, sizeof(across))) ||
            !write_constants(context, g_cache.cb_pass[1], &last, sizeof(last)) ||
            (n != 0 && !write_constants(context, g_cache.cb_ovals, &oc, sizeof(oc)))) {
            drop_refs();
            return SC_MAP;
        }
        save(context);
        compose_passes(context, r.rtv, td.Width, td.Height, blurred, n);
        restore();
    }
    drop_refs();
    __atomic_store_n(&g_compose_us, clamp_u32((qpc_now() - t0) * 1000000ull / qpc_hz()), __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_soft, blurred && strong ? 1u : 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_sigma, static_cast<uint32_t>(sigma * 100.0f + 0.5f), __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_taps, taps, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_graded, graded ? 1u : 0u, __ATOMIC_RELAXED);
    __atomic_store_n(&g_last_ovals, n, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_copies, 1u, __ATOMIC_RELAXED);
    return SC_DRAWN;
}

bool cache_due(bool on, uint32_t zone)
{
    return g_cache.timer[0] != nullptr || cache_stale(on, zone);
}

void cache_upkeep(uint64_t renderer, bool on, uint32_t zone)
{
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    const bool fields = renderer != 0 && field(renderer, RENDERER_DEVICE, &device) &&
                        field(renderer, RENDERER_CONTEXT, &context);
    if (g_cache.timer[0] != nullptr) {
        if (!fields || device != g_cache.device) {
            drop_timer();
            __atomic_store_n(&g_timer_state, 3u, __ATOMIC_RELEASE);
        } else {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
            const HRESULT hr = context->GetData(g_cache.timer[0], &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (hr == S_OK) {
                UINT64 a = 0;
                UINT64 b = 0;
                const bool ok =
                    !dj.Disjoint && dj.Frequency != 0 &&
                    context->GetData(g_cache.timer[1], &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                    context->GetData(g_cache.timer[2], &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && b >= a;
                if (ok) {
                    __atomic_store_n(&g_bake_gpu_us, clamp_u32((b - a) * 1000000ull / dj.Frequency), __ATOMIC_RELAXED);
                }
                __atomic_store_n(&g_timer_state, ok ? 2u : 3u, __ATOMIC_RELEASE);
                drop_timer();
            } else if (++g_cache.timer_frames > TIMER_FRAMES_MAX) {
                __atomic_store_n(&g_timer_state, 3u, __ATOMIC_RELEASE);
                drop_timer();
            }
        }
    }
    if (g_cache.tex != nullptr && (cache_stale(on, zone) || !fields || device != g_cache.device)) {
        cache_drop();
    }
}

void cache_drop()
{
    if (g_cache.tex != nullptr) {
        __atomic_add_fetch(&g_drops, 1u, __ATOMIC_RELAXED);
    }
    if (g_cache.timer[0] != nullptr) {
        __atomic_store_n(&g_timer_state, 3u, __ATOMIC_RELEASE);
    }
    free_cache();
}

bool cache_held()
{
    return g_cache.device != nullptr || g_cache.tex != nullptr;
}

void restore_after_fault()
{
    restore();
    drop_refs();
}

void abandon()
{
    g_obj = objects{};
    __atomic_store_n(&g_cache_key, 0ull, __ATOMIC_RELEASE);
    g_cache = cache_objects{};
    g_cache.zone = NO_ZONE;
    g_cache.flat = FLAT_NO_CAMERA;
    __atomic_store_n(&g_blur_held, 0u, __ATOMIC_RELAXED);
    pack::retire(g_pack);   // only its bytes: the co-op thread frees them
    g_pack = nullptr;
    g_saved = saved_state{};
    g_refs = draw_refs{};
    __atomic_store_n(&g_phase, PH_NONE, __ATOMIC_RELEASE);
}

status_view status()
{
    status_view v = {};
    v.phase = __atomic_load_n(&g_phase, __ATOMIC_ACQUIRE);
    v.gen = __atomic_load_n(&g_gen, __ATOMIC_ACQUIRE);
    v.textures = __atomic_load_n(&g_next_tex, __ATOMIC_RELAXED);
    v.texture_count = g_obj.texture_count;
    v.upload_frames = __atomic_load_n(&g_frames, __ATOMIC_RELAXED);
    v.upload_ms = __atomic_load_n(&g_upload_ms, __ATOMIC_RELAXED);
    v.bytes = __atomic_load_n(&g_bytes, __ATOMIC_RELAXED);
    v.failed_object = __atomic_load_n(&g_failed_object, __ATOMIC_RELAXED);
    v.failed_hr = __atomic_load_n(&g_failed_hr, __ATOMIC_RELAXED);
    v.failed_texture = __atomic_load_n(&g_failed_texture, __ATOMIC_RELAXED);
    v.draws = __atomic_load_n(&g_last_draws, __ATOMIC_RELAXED);
    v.maps = __atomic_load_n(&g_last_maps, __ATOMIC_RELAXED);
    v.fixed_cbs = __atomic_load_n(&g_last_fixed_cbs, __ATOMIC_RELAXED);
    v.scenes = __atomic_load_n(&g_scenes, __ATOMIC_RELAXED);
    v.scale = __atomic_load_n(&g_last_scale, __ATOMIC_RELAXED);
    v.soft = __atomic_load_n(&g_last_soft, __ATOMIC_RELAXED);
    v.ss_w = __atomic_load_n(&g_last_ss_w, __ATOMIC_RELAXED);
    v.ss_h = __atomic_load_n(&g_last_ss_h, __ATOMIC_RELAXED);
    v.sigma_x100 = __atomic_load_n(&g_last_sigma, __ATOMIC_RELAXED);
    v.taps = __atomic_load_n(&g_last_taps, __ATOMIC_RELAXED);
    v.anisotropy = __atomic_load_n(&g_last_anisotropy, __ATOMIC_RELAXED);
    v.fallbacks = __atomic_load_n(&g_fallbacks, __ATOMIC_RELAXED);
    const uint64_t key = cache_key();
    v.cache_zone = key != 0 ? static_cast<uint32_t>((key >> 40) & 0xFFFFu) : NO_ZONE;
    v.cache_w = key != 0 ? static_cast<uint32_t>((key >> 16) & 0xFFFFu) : 0;
    v.cache_h = key != 0 ? static_cast<uint32_t>(key & 0xFFFFu) : 0;
    v.cache_format = key != 0 ? g_cache.format : 0;
    v.cache_flat_x1000 = key != 0 ? __atomic_load_n(&g_cache_flat, __ATOMIC_RELAXED) : 0;
    v.cache_bytes = __atomic_load_n(&g_cache_bytes, __ATOMIC_RELAXED);
    v.bakes = __atomic_load_n(&g_bakes, __ATOMIC_ACQUIRE);
    v.bake_where = __atomic_load_n(&g_bake_where, __ATOMIC_RELAXED);
    v.bake_us = __atomic_load_n(&g_bake_us, __ATOMIC_RELAXED);
    v.bake_gpu_us = __atomic_load_n(&g_bake_gpu_us, __ATOMIC_RELAXED);
    v.timer = __atomic_load_n(&g_timer_state, __ATOMIC_ACQUIRE);
    v.bake_upload_frames = __atomic_load_n(&g_bake_upload_frames, __ATOMIC_RELAXED);
    v.bake_upload_ms = __atomic_load_n(&g_bake_upload_ms, __ATOMIC_RELAXED);
    v.bake_pack_ms = __atomic_load_n(&g_bake_pack_ms, __ATOMIC_RELAXED);
    v.bake_pack_source = __atomic_load_n(&g_bake_pack_source, __ATOMIC_RELAXED);
    v.bake_pack_reused = __atomic_load_n(&g_bake_pack_reused, __ATOMIC_RELAXED);
    v.copies = __atomic_load_n(&g_copies, __ATOMIC_RELAXED);
    v.drops = __atomic_load_n(&g_drops, __ATOMIC_RELAXED);
    v.graded = __atomic_load_n(&g_last_graded, __ATOMIC_RELAXED);
    v.ovals = __atomic_load_n(&g_last_ovals, __ATOMIC_RELAXED);
    v.compose_us = __atomic_load_n(&g_compose_us, __ATOMIC_RELAXED);
    v.blur_held = __atomic_load_n(&g_blur_held, __ATOMIC_RELAXED);
    v.blurs = __atomic_load_n(&g_blurs, __ATOMIC_RELAXED);
    return v;
}

float flatness(const float view[16], float cot_half_fov)
{
    // Column 2 of the view's rotation is the camera's +Z (backwards) in world space: its y is sin(pitch down).
    const float zx = view[2];
    const float zy = view[6];
    const float zz = view[10];
    const float len = __builtin_sqrtf(zx * zx + zy * zy + zz * zz);
    if (!__builtin_isfinite(len) || len < 1e-6f || !__builtin_isfinite(cot_half_fov) || !(cot_half_fov > 0.0f)) {
        return FLAT_NO_CAMERA;
    }
    const float sp = clampf(zy / len, -1.0f, 1.0f);
    const float cp = __builtin_sqrtf(1.0f - sp * sp);
    // The foot line's ray lies atan(FOOT_NDC_Y * tan(fov / 2)) below the view axis; sin of the sum.
    const float t = FOOT_NDC_Y / cot_half_fov;
    const float n = __builtin_sqrtf(1.0f + t * t);
    const float s = sp / n + cp * t / n;
    return __builtin_isfinite(s) ? clampf(s, OVAL_FLAT_MIN, OVAL_FLAT_MAX) : FLAT_NO_CAMERA;
}

const char* result_name(int32_t r)
{
    switch (r) {
    case SC_DRAWN: return "drawn";
    case SC_PENDING: return "pending";
    case SC_NO_RENDERER: return "no renderer";
    case SC_DEVICE: return "another device";
    case SC_DEVICE_REMOVED: return "device removed";
    case SC_UPLOAD: return "upload failed";
    case SC_TARGET_QUERY: return "not a 2D texture";
    case SC_TARGET_DESC: return "texture desc does not fit";
    case SC_VIEWS: return "views failed";
    case SC_MAP: return "constants failed";
    case SC_REFUSED: return "pack refused";
    default: return "?";
    }
}

uint32_t test_saved_states(const char** out, uint32_t cap)
{
    uint32_t n = 0;
    for (const char* s : SAVED) {
        if (n < cap) {
            out[n] = s;
        }
        ++n;
    }
    return n;
}

uint32_t test_bound_states(const char** out, uint32_t cap)
{
    uint32_t n = 0;
    for (const char* s : BOUND) {
        if (n < cap) {
            out[n] = s;
        }
        ++n;
    }
    return n;
}

void test_fail_object(uint32_t object) { __atomic_store_n(&g_test_fail, object, __ATOMIC_RELEASE); }
void test_set_fault(uint32_t where) { __atomic_store_n(&g_fault, where, __ATOMIC_RELAXED); }
void test_fail_targets(uint32_t bits) { __atomic_store_n(&g_test_fail_targets, bits, __ATOMIC_RELEASE); }
void test_force_scale(uint32_t scale) { __atomic_store_n(&g_force_scale, scale, __ATOMIC_RELEASE); }
void test_capture_targets(uint32_t on) { __atomic_store_n(&g_capture, on, __ATOMIC_RELEASE); }

uint32_t test_captured_refs(uint32_t* out, uint32_t cap)
{
    uint32_t n = 0;
    for (ID3D11Texture2D*& t : g_captured) {
        if (n < cap) {
            out[n] = 0;
            if (t != nullptr) {
                t->AddRef();
                out[n] = t->Release();
            }
        }
        drop(t);
        ++n;
    }
    return n;
}

uint32_t test_read_cache(uint32_t* out, uint32_t cap)
{
    if (g_cache.tex == nullptr || g_cache.device == nullptr || cap < g_cache.w * g_cache.h ||
        format_bytes(g_cache.format) != 4) {
        return 0;
    }
    D3D11_TEXTURE2D_DESC td = {};
    g_cache.tex->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    if (FAILED(g_cache.device->CreateTexture2D(&td, nullptr, &staging)) || staging == nullptr) {
        return 0;
    }
    ID3D11DeviceContext* c = nullptr;
    g_cache.device->GetImmediateContext(&c);
    c->CopyResource(staging, g_cache.tex);
    D3D11_MAPPED_SUBRESOURCE m = {};
    uint32_t n = 0;
    if (SUCCEEDED(c->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
        for (uint32_t y = 0; y < td.Height; ++y) {
            memcpy(out + y * td.Width, static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, td.Width * 4);
        }
        c->Unmap(staging, 0);
        n = td.Width * td.Height;
    }
    drop(c);
    drop(staging);
    return n;
}

void test_set_timer(uint32_t on) { __atomic_store_n(&g_timer_on, on, __ATOMIC_RELEASE); }
void test_set_grade(uint32_t on) { __atomic_store_n(&g_grade_on, on, __ATOMIC_RELEASE); }

void test_reset()
{
    release();
    free_cache();
    g_timer_on = 1;
    g_grade_on = 1;
    g_last_graded = 0;
    g_last_ovals = 0;
    g_compose_us = 0;
    g_blurs = 0;
    g_last_fixed_cbs = 0;
    g_last_anisotropy = 0;
    g_bakes = 0;
    g_bake_where = 0;
    g_bake_us = 0;
    g_bake_gpu_us = 0;
    g_timer_state = 0;
    g_bake_upload_frames = 0;
    g_bake_upload_ms = 0;
    g_bake_pack_ms = 0;
    g_bake_pack_source = 0;
    g_bake_pack_reused = 0;
    g_copies = 0;
    g_drops = 0;
    g_pack_ms = 0;
    g_pack_source = 0;
    g_pack_reused = 0;
    g_saved = saved_state{};
    g_refs = draw_refs{};
    g_fault = 0;
    g_gen = 0;
    g_next_tex = 0;
    g_frames = 0;
    g_upload_ms = 0;
    g_bytes = 0;
    g_failed_object = SO_NONE;
    g_failed_hr = 0;
    g_failed_texture = 0;
    g_last_draws = 0;
    g_last_maps = 0;
    g_scenes = 0;
    g_test_fail = SO_NONE;
    g_last_scale = 0;
    g_last_soft = 0;
    g_last_ss_w = 0;
    g_last_ss_h = 0;
    g_last_sigma = 0;
    g_last_taps = 0;
    g_fallbacks = 0;
    g_test_fail_targets = 0;
    g_force_scale = 0;
    g_capture = 0;
    for (ID3D11Texture2D*& t : g_captured) {
        drop(t);
    }
}

}  // namespace ilc::overlay::backdrop::scene
