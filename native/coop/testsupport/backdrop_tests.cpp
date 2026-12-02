// Host tests only: the main menu backdrop. The scene runs on WARP.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11.h>
#include <string.h>

#include "ilc/bridge_defaults.h"
#include "overlay/backdrop.h"
#include "overlay/backdrop_pack.h"
#include "overlay/backdrop_scene.h"
#include "overlay/bdpk.h"
#include "overlay/shaders.inc"
#include "runtime/guard.h"

using namespace ilc;
namespace bd = ilc::overlay::backdrop;

namespace {

// (id, a, b, c): 1 acquire, 2 release, 3 copy, 4 scene colour, 5 renderer, 6 create.
constexpr uint32_t LOG_CAP = 64;
struct call_rec {
    uint32_t id;
    uint32_t reserved;
    uint64_t a;
    uint64_t b;
    uint64_t c;
};
call_rec g_log[LOG_CAP];
uint32_t g_n = 0;
uint64_t g_handle = 0;
uint64_t g_renderer = 0;
uint64_t g_scene = 0;
uint32_t g_w = 1920;
uint32_t g_h = 1080;
uint32_t g_create_code = 0;
uint64_t g_create_write = 0;   // written to texture +0x38 by the create stub

void rec(uint32_t id, uint64_t a, uint64_t b, uint64_t c)
{
    if (g_n < LOG_CAP) {
        g_log[g_n] = {id, 0, a, b, c};
        ++g_n;
    }
}

uint64_t s_acquire(float sx, float sy)
{
    uint32_t x = 0;
    uint32_t y = 0;
    memcpy(&x, &sx, 4);
    memcpy(&y, &sy, 4);
    rec(1, x, y, 0);
    return g_handle;
}
void s_release(uint64_t h) { rec(2, h, 0, 0); }
void s_copy(uint64_t ctx, uint64_t src, uint64_t dst, uint32_t mode, uint8_t flag)
{
    rec(3, ctx, src, dst);
    rec(3, mode, flag, 0);
}
uint64_t s_scene(uint64_t renderer, uint8_t slot)
{
    rec(4, renderer, slot, 0);
    return g_scene;
}
uint64_t s_renderer()
{
    rec(5, 0, 0, 0);
    return g_renderer;
}

uint32_t s_w() { return g_w; }
uint32_t s_h() { return g_h; }
uint32_t s_create(uint64_t tex)
{
    rec(6, tex, 0, 0);
    if (g_create_write != 0) {
        memcpy(reinterpret_cast<void*>(tex + 0x38), &g_create_write, 8);
    }
    const uint32_t one = 1;
    memcpy(reinterpret_cast<void*>(tex + 0xBC), &one, 4);
    return g_create_code;
}

const bd::game_api STUBS = {s_acquire, s_release, s_copy, s_scene, s_renderer, s_w, s_h, s_create};

}

extern "C" {

uint32_t ILCT_BdSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(bd::counters), sizeof(bd::status_view)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}
void ILCT_BdReset(void)
{
    bd::test_reset();
    g_n = 0;
    g_handle = g_renderer = g_scene = 0;
    g_w = 1920;
    g_h = 1080;
    g_create_code = 0;
    g_create_write = 0;
    bd::test_set_api(&STUBS);
}
// Writes `resource` to texture +0x38, sets +0xBC = 1 and returns `code`.
void ILCT_BdCreateStub(uint32_t code, uint64_t resource)
{
    g_create_code = code;
    g_create_write = resource;
}
void ILCT_BdBase(uint64_t base) { bd::test_set_base(static_cast<uintptr_t>(base)); }
void ILCT_BdWorld(uint64_t handle, uint64_t renderer, uint64_t scene)
{
    g_handle = handle;
    g_renderer = renderer;
    g_scene = scene;
}
void ILCT_BdSize(uint32_t w, uint32_t h)
{
    g_w = w;
    g_h = h;
}
void ILCT_BdChoice(uint32_t c) { bd::test_set_choice(static_cast<uint8_t>(c)); }
void ILCT_BdForcePins(int32_t ok) { bd::test_force_pins(ok); }
void ILCT_BdRenderResult(int32_t drawn) { bd::test_render_result(drawn); }
void ILCT_BdLive(void)
{
    guard::attach();
    bd::stage_live();
}
void ILCT_BdPage(void) { bd::stage_page(); }
void ILCT_BdOff(void) { bd::stage_off(); }
int32_t ILCT_BdComposite(uint64_t ctx)
{
    guard::attach();
    return bd::composite(ctx) ? 1 : 0;
}
void ILCT_BdTick(void) { bd::tick(); }
// Returns 1 when render ran.
int32_t ILCT_BdFrame(uint64_t renderer)
{
    guard::attach();
    if (!bd::render_due()) {
        return 0;
    }
    bd::render(renderer);
    return 1;
}
uint32_t ILCT_BdCalls(uint32_t* ids, uint64_t* a, uint64_t* b, uint64_t* c, uint32_t cap)
{
    const uint32_t n = g_n < cap ? g_n : cap;
    for (uint32_t k = 0; k < n; ++k) {
        ids[k] = g_log[k].id;
        a[k] = g_log[k].a;
        b[k] = g_log[k].b;
        c[k] = g_log[k].c;
    }
    g_n = 0;
    return n;
}
void ILCT_BdStats(bd::counters* out) { memcpy(out, const_cast<bd::counters*>(bd::stats()), sizeof(*out)); }
void ILCT_BdStatus(bd::status_view* out) { *out = bd::status(); }
void ILCT_BdStep(uint64_t now) { bd::step(now); }
uint32_t ILCT_BdFrames(void) { return bd::test_frames(); }

}  // extern "C"

namespace {

namespace pk = ilc::overlay::backdrop::pack;
namespace sc = ilc::overlay::backdrop::scene;
namespace bk = ilc::overlay::bdpk;

template <typename T>
void release_ref(T*& p)
{
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

constexpr unsigned char OV_VS[] = {ILC_OVERLAY_VS_BYTES};
constexpr unsigned char OV_PS[] = {ILC_OVERLAY_PS_BYTES};

struct sentinel {
    ID3D11InputLayout* layout;
    ID3D11Buffer* vb;
    ID3D11Buffer* ib;
    ID3D11Buffer* cb;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11Texture2D* tex;
    ID3D11ShaderResourceView* srv;
    ID3D11SamplerState* sampler;
    ID3D11RasterizerState* raster;
    ID3D11BlendState* blend;
    ID3D11DepthStencilState* depth;
    ID3D11Texture2D* rt;
    ID3D11RenderTargetView* rtv;
    ID3D11Texture2D* ds;
    ID3D11DepthStencilView* dsv;
    ID3D11ShaderResourceView* target_srv;   // bound in PS slot 2 (the hazard drill)
};

struct bd_warp {
    HMODULE d3d11;
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    ID3D11Texture2D* target;    // stands in for the RT-pool texture's resource
    ID3D11Texture2D* staging;
    uint32_t w, h;
    sentinel s;
    alignas(16) uint8_t renderer[0x200];
};
bd_warp g_bw = {};

using create_fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                   ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

void free_sentinel()
{
    sentinel& s = g_bw.s;
    release_ref(s.target_srv);
    release_ref(s.dsv);
    release_ref(s.ds);
    release_ref(s.rtv);
    release_ref(s.rt);
    release_ref(s.depth);
    release_ref(s.blend);
    release_ref(s.raster);
    release_ref(s.sampler);
    release_ref(s.srv);
    release_ref(s.tex);
    release_ref(s.ps);
    release_ref(s.vs);
    release_ref(s.cb);
    release_ref(s.ib);
    release_ref(s.vb);
    release_ref(s.layout);
}

HRESULT plain_buffer(UINT bytes, UINT bind, ID3D11Buffer** out)
{
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = bytes;
    bd.Usage = D3D11_USAGE_DEFAULT;
    bd.BindFlags = bind;
    return g_bw.device->CreateBuffer(&bd, nullptr, out);
}

HRESULT plain_texture(uint32_t w, uint32_t h, DXGI_FORMAT f, UINT bind, ID3D11Texture2D** out)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = td.ArraySize = 1;
    td.Format = f;
    td.SampleDesc.Count = 1;
    td.BindFlags = bind;
    return g_bw.device->CreateTexture2D(&td, nullptr, out);
}

bool make_sentinel()
{
    ID3D11Device* d = g_bw.device;
    sentinel& s = g_bw.s;
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_WIREFRAME;
    rd.CullMode = D3D11_CULL_FRONT;
    rd.ScissorEnable = TRUE;
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MAX;
    bl.RenderTarget[0].RenderTargetWriteMask = 0x5;
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = TRUE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_GREATER;
    dd.StencilEnable = TRUE;
    dd.StencilReadMask = dd.StencilWriteMask = 0xFF;
    dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_INCR;
    dd.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL;
    dd.BackFace = dd.FrontFace;
    return SUCCEEDED(d->CreateInputLayout(elements, 6, OV_VS, sizeof(OV_VS), &s.layout)) &&
           SUCCEEDED(plain_buffer(256, D3D11_BIND_VERTEX_BUFFER, &s.vb)) &&
           SUCCEEDED(plain_buffer(64, D3D11_BIND_INDEX_BUFFER, &s.ib)) &&
           SUCCEEDED(plain_buffer(64, D3D11_BIND_CONSTANT_BUFFER, &s.cb)) &&
           SUCCEEDED(d->CreateVertexShader(OV_VS, sizeof(OV_VS), nullptr, &s.vs)) &&
           SUCCEEDED(d->CreatePixelShader(OV_PS, sizeof(OV_PS), nullptr, &s.ps)) &&
           SUCCEEDED(plain_texture(4, 4, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_SHADER_RESOURCE, &s.tex)) &&
           SUCCEEDED(d->CreateShaderResourceView(s.tex, nullptr, &s.srv)) &&
           SUCCEEDED(d->CreateSamplerState(&sd, &s.sampler)) && SUCCEEDED(d->CreateRasterizerState(&rd, &s.raster)) &&
           SUCCEEDED(d->CreateBlendState(&bl, &s.blend)) && SUCCEEDED(d->CreateDepthStencilState(&dd, &s.depth)) &&
           SUCCEEDED(plain_texture(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, &s.rt)) &&
           SUCCEEDED(d->CreateRenderTargetView(s.rt, nullptr, &s.rtv)) &&
           SUCCEEDED(plain_texture(64, 64, DXGI_FORMAT_D24_UNORM_S8_UINT, D3D11_BIND_DEPTH_STENCIL, &s.ds)) &&
           SUCCEEDED(d->CreateDepthStencilView(s.ds, nullptr, &s.dsv)) &&
           SUCCEEDED(d->CreateShaderResourceView(g_bw.target, nullptr, &s.target_srv));
}

const FLOAT SENTINEL_FACTOR[4] = {0.125f, 0.25f, 0.5f, 0.75f};
constexpr UINT SENTINEL_MASK = 0x0F0F0F0Fu;
constexpr UINT SENTINEL_REF = 7;
const D3D11_VIEWPORT SENTINEL_VP[2] = {{1.0f, 2.0f, 30.0f, 20.0f, 0.25f, 0.75f}, {3.0f, 4.0f, 10.0f, 12.0f, 0.0f, 1.0f}};
const D3D11_RECT SENTINEL_SCISSOR[2] = {{5, 6, 50, 40}, {1, 1, 9, 9}};

struct bd_parse_out {
    uint32_t draws, textures, texture_bytes, camera_source;
    float cot, near_z, far_z, pad;
    float view[16];
};

}

extern "C" {

void ILCT_BdWarpFree(void)
{
    free_sentinel();
    release_ref(g_bw.staging);
    release_ref(g_bw.target);
    release_ref(g_bw.context);
    release_ref(g_bw.device);
    memset(g_bw.renderer, 0, sizeof(g_bw.renderer));
}

// *texture = the render target standing in for the RT-pool texture. Returns the fake renderer (device +0x108,
// context +0x110), 0 without D3D11.
uint64_t ILCT_BdWarpInit(uint32_t w, uint32_t h, uint32_t format, uint64_t* texture)
{
    ILCT_BdWarpFree();
    *texture = 0;
    if (g_bw.d3d11 == nullptr) {
        g_bw.d3d11 = LoadLibraryW(L"d3d11.dll");
    }
    const auto create = g_bw.d3d11 == nullptr ? nullptr
                                              : reinterpret_cast<create_fn>(reinterpret_cast<void*>(
                                                    GetProcAddress(g_bw.d3d11, "D3D11CreateDevice")));
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    // Bit 31 of `format`: the machine's GPU instead of WARP.
    const D3D_DRIVER_TYPE driver = (format & 0x80000000u) != 0 ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
    format &= 0x7FFFFFFFu;
    if (create == nullptr || FAILED(create(nullptr, driver, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                           &g_bw.device, nullptr, &g_bw.context))) {
        return 0;
    }
    D3D11_TEXTURE2D_DESC sd = {};
    sd.Width = w;
    sd.Height = h;
    sd.MipLevels = sd.ArraySize = 1;
    sd.Format = static_cast<DXGI_FORMAT>(format);
    sd.SampleDesc.Count = 1;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(plain_texture(w, h, static_cast<DXGI_FORMAT>(format),
                             D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, &g_bw.target)) ||
        FAILED(g_bw.device->CreateTexture2D(&sd, nullptr, &g_bw.staging)) || !make_sentinel()) {
        ILCT_BdWarpFree();
        return 0;
    }
    g_bw.w = w;
    g_bw.h = h;
    const uint64_t dv = reinterpret_cast<uint64_t>(g_bw.device);
    const uint64_t cv = reinterpret_cast<uint64_t>(g_bw.context);
    memcpy(g_bw.renderer + 0x108, &dv, 8);
    memcpy(g_bw.renderer + 0x110, &cv, 8);
    *texture = reinterpret_cast<uint64_t>(g_bw.target);
    return reinterpret_cast<uint64_t>(g_bw.renderer);
}

// Row-major, 4 bytes per pixel.
uint32_t ILCT_BdWarpRead(uint32_t* out, uint32_t cap)
{
    if (g_bw.context == nullptr || cap < g_bw.w * g_bw.h) {
        return 0;
    }
    g_bw.context->CopyResource(g_bw.staging, g_bw.target);
    D3D11_MAPPED_SUBRESOURCE m = {};
    if (FAILED(g_bw.context->Map(g_bw.staging, 0, D3D11_MAP_READ, 0, &m))) {
        return 0;
    }
    for (uint32_t y = 0; y < g_bw.h; ++y) {
        memcpy(out + y * g_bw.w, static_cast<const uint8_t*>(m.pData) + y * m.RowPitch, g_bw.w * 4);
    }
    g_bw.context->Unmap(g_bw.staging, 0);
    return g_bw.w * g_bw.h;
}

// PS slot 2 holds the target's own view.
void ILCT_BdWarpSentinel(void)
{
    ID3D11DeviceContext* c = g_bw.context;
    sentinel& s = g_bw.s;
    const UINT stride = 44;
    const UINT offset = 4;
    c->OMSetRenderTargets(1, &s.rtv, s.dsv);
    c->IASetInputLayout(s.layout);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
    c->IASetVertexBuffers(0, 1, &s.vb, &stride, &offset);
    c->IASetIndexBuffer(s.ib, DXGI_FORMAT_R16_UINT, 2);
    c->VSSetShader(s.vs, nullptr, 0);
    c->PSSetShader(s.ps, nullptr, 0);
    c->VSSetConstantBuffers(0, 1, &s.cb);
    c->PSSetConstantBuffers(1, 1, &s.cb);
    ID3D11ShaderResourceView* views[4] = {s.srv, s.srv, s.target_srv, s.srv};
    c->PSSetShaderResources(0, 4, views);
    c->PSSetSamplers(0, 1, &s.sampler);
    c->RSSetState(s.raster);
    c->RSSetViewports(2, SENTINEL_VP);
    c->RSSetScissorRects(2, SENTINEL_SCISSOR);
    c->OMSetBlendState(s.blend, SENTINEL_FACTOR, SENTINEL_MASK);
    c->OMSetDepthStencilState(s.depth, SENTINEL_REF);
}

// Bit per slot that lost its sentinel: 0 layout, 1 topology, 2 vb, 3 ib, 4 vs, 5 ps, 6 gs/hs/ds, 7 vs cb0, 8 ps cb1,
// 9 ps srv 0..15, 10 sampler, 11 raster, 12 viewports, 13 scissors, 14 blend, 15 depth, 16 targets.
uint32_t ILCT_BdWarpCheck(void)
{
    ID3D11DeviceContext* c = g_bw.context;
    sentinel& s = g_bw.s;
    uint32_t bad = 0;
    ID3D11InputLayout* layout = nullptr;
    c->IAGetInputLayout(&layout);
    bad |= layout != s.layout ? 1u << 0 : 0u;
    release_ref(layout);
    D3D11_PRIMITIVE_TOPOLOGY topo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    c->IAGetPrimitiveTopology(&topo);
    bad |= topo != D3D11_PRIMITIVE_TOPOLOGY_POINTLIST ? 1u << 1 : 0u;
    ID3D11Buffer* vb = nullptr;
    UINT stride = 0;
    UINT offset = 0;
    c->IAGetVertexBuffers(0, 1, &vb, &stride, &offset);
    bad |= vb != s.vb || stride != 44 || offset != 4 ? 1u << 2 : 0u;
    release_ref(vb);
    ID3D11Buffer* ib = nullptr;
    DXGI_FORMAT ibf = DXGI_FORMAT_UNKNOWN;
    UINT ibo = 0;
    c->IAGetIndexBuffer(&ib, &ibf, &ibo);
    bad |= ib != s.ib || ibf != DXGI_FORMAT_R16_UINT || ibo != 2 ? 1u << 3 : 0u;
    release_ref(ib);
    ID3D11VertexShader* vs = nullptr;
    c->VSGetShader(&vs, nullptr, nullptr);
    bad |= vs != s.vs ? 1u << 4 : 0u;
    release_ref(vs);
    ID3D11PixelShader* ps = nullptr;
    c->PSGetShader(&ps, nullptr, nullptr);
    bad |= ps != s.ps ? 1u << 5 : 0u;
    release_ref(ps);
    ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr;
    ID3D11DomainShader* ds = nullptr;
    c->GSGetShader(&gs, nullptr, nullptr);
    c->HSGetShader(&hs, nullptr, nullptr);
    c->DSGetShader(&ds, nullptr, nullptr);
    bad |= gs != nullptr || hs != nullptr || ds != nullptr ? 1u << 6 : 0u;
    release_ref(gs);
    release_ref(hs);
    release_ref(ds);
    ID3D11Buffer* cb = nullptr;
    c->VSGetConstantBuffers(0, 1, &cb);
    bad |= cb != s.cb ? 1u << 7 : 0u;
    release_ref(cb);
    c->PSGetConstantBuffers(1, 1, &cb);
    bad |= cb != s.cb ? 1u << 8 : 0u;
    release_ref(cb);
    ID3D11ShaderResourceView* views[16] = {};
    c->PSGetShaderResources(0, 16, views);
    const ID3D11ShaderResourceView* want[4] = {s.srv, s.srv, s.target_srv, s.srv};
    for (uint32_t k = 0; k < 16; ++k) {
        if (views[k] != (k < 4 ? want[k] : nullptr)) {
            bad |= 1u << 9;
        }
        release_ref(views[k]);
    }
    ID3D11SamplerState* sampler = nullptr;
    c->PSGetSamplers(0, 1, &sampler);
    bad |= sampler != s.sampler ? 1u << 10 : 0u;
    release_ref(sampler);
    ID3D11RasterizerState* raster = nullptr;
    c->RSGetState(&raster);
    bad |= raster != s.raster ? 1u << 11 : 0u;
    release_ref(raster);
    D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT vn = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetViewports(&vn, vp);
    bad |= vn != 2 || memcmp(vp, SENTINEL_VP, sizeof(SENTINEL_VP)) != 0 ? 1u << 12 : 0u;
    D3D11_RECT sr[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE] = {};
    UINT sn = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetScissorRects(&sn, sr);
    bad |= sn != 2 || memcmp(sr, SENTINEL_SCISSOR, sizeof(SENTINEL_SCISSOR)) != 0 ? 1u << 13 : 0u;
    ID3D11BlendState* blend = nullptr;
    FLOAT factor[4] = {};
    UINT mask = 0;
    c->OMGetBlendState(&blend, factor, &mask);
    const bool blend_same = blend == s.blend && memcmp(factor, SENTINEL_FACTOR, sizeof(factor)) == 0 && mask == SENTINEL_MASK;
    bad |= blend_same ? 0u : 1u << 14;
    release_ref(blend);
    ID3D11DepthStencilState* depth = nullptr;
    UINT ref = 0;
    c->OMGetDepthStencilState(&depth, &ref);
    bad |= depth != s.depth || ref != SENTINEL_REF ? 1u << 15 : 0u;
    release_ref(depth);
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
    bool targets = rtv[0] == s.rtv && dsv == s.dsv;
    for (uint32_t k = 0; k < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++k) {
        targets = targets && (k == 0 || rtv[k] == nullptr);
        release_ref(rtv[k]);
    }
    release_ref(dsv);
    bad |= targets ? 0u : 1u << 16;
    return bad;
}

// fallback 1: rbn1009's built-in pose. The bytes end at a PAGE_NOACCESS page, so overreads fault. 0xFFFFFFFF: no memory.
uint32_t ILCT_BdParse(const uint8_t* data, uint32_t size, const char* map, uint32_t fallback, bd_parse_out* out)
{
    static const bk::pose pose = {{65.948f, 1.820f, 45.809f}, {61.069f, 0.780f, 45.468f}, 56.0f};
    *out = bd_parse_out{};
    constexpr SIZE_T PAGE = 4096;
    const SIZE_T body = (static_cast<SIZE_T>(size) + PAGE - 1) / PAGE * PAGE;
    uint8_t* region = static_cast<uint8_t*>(VirtualAlloc(nullptr, body + PAGE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    DWORD old = 0;
    if (region == nullptr || !VirtualProtect(region + body, PAGE, PAGE_NOACCESS, &old)) {
        if (region != nullptr) {
            VirtualFree(region, 0, MEM_RELEASE);
        }
        return 0xFFFFFFFFu;
    }
    uint8_t* copy = region + body - size;
    if (size != 0) {
        memcpy(copy, data, size);
    }
    bk::info i = {};
    const uint32_t e = bk::parse(copy, size, map, fallback != 0 ? &pose : nullptr, &i);
    VirtualFree(region, 0, MEM_RELEASE);
    *out = bd_parse_out{};
    out->draws = i.draw_count;
    out->textures = i.texture_count;
    out->texture_bytes = i.texture_bytes;
    out->camera_source = i.cam.source;
    out->cot = i.cam.cot_half_fov;
    out->near_z = i.cam.near_z;
    out->far_z = i.cam.far_z;
    memcpy(out->view, i.cam.view, sizeof(out->view));
    return e;
}
uint32_t ILCT_BdCrc(const uint8_t* data, uint32_t size) { return bk::crc32(data, size, 0); }

void ILCT_BdPackRoot(const wchar_t* x64_dir) { pk::test_set_root(x64_dir); }
void ILCT_BdPackInline(int32_t on) { pk::test_inline(on); }
void ILCT_BdPackStep(uint64_t now) { pk::step(now); }
uint32_t ILCT_BdPackWanted(void) { return pk::wanted(); }
uint32_t ILCT_BdPackResident(void) { return pk::test_resident(); }
uint32_t ILCT_BdPackBusy(void) { return pk::test_worker_busy(); }
void ILCT_BdPackStatus(pk::status_view* out) { *out = pk::status(); }
void ILCT_BdPackStats(pk::counters* out) { memcpy(out, const_cast<pk::counters*>(pk::stats()), sizeof(*out)); }
uint32_t ILCT_BdPackSizes(uint32_t* out, uint32_t cap)
{
    const uint32_t v[] = {sizeof(pk::counters), sizeof(pk::status_view), sizeof(sc::status_view), sizeof(bd_parse_out)};
    const uint32_t n = sizeof(v) / sizeof(v[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k] = v[k];
    }
    return n;
}
void ILCT_BdMenuClosed(void) { bd::menu_closed(); }
void ILCT_BdForceLocation(int64_t location) { bd::test_force_location(location); }
void ILCT_BdSceneStatus(sc::status_view* out) { *out = sc::status(); }
void ILCT_BdSceneFail(uint32_t object) { sc::test_fail_object(object); }
// which 0: save list, 1: bind list; one name per line.
uint32_t ILCT_BdSceneStates(uint32_t which, char* out, uint32_t cap)
{
    const char* names[64];
    const uint32_t n = which == 0 ? sc::test_saved_states(names, 64) : sc::test_bound_states(names, 64);
    uint32_t at = 0;
    for (uint32_t k = 0; k < n && k < 64; ++k) {
        for (const char* p = names[k]; *p != '\0' && at + 1 < cap; ++p) {
            out[at++] = *p;
        }
        if (at + 1 < cap) {
            out[at++] = '\n';
        }
    }
    out[at] = '\0';
    return at;
}
// As overlay.cpp's backdrop_frame reports one.
void ILCT_BdNoteFault(void) { bd::note_fault(); }

// 0 nothing due, 1 ran, 2 faulted (state restored, backdrop off).
int32_t ILCT_BdFrameGuarded(uint64_t renderer)
{
    guard::attach();
    if (!bd::render_due()) {
        return 0;
    }
    static uint64_t r = 0;
    r = renderer;
    if (guard::call([](void* a) { bd::render(*static_cast<const uint64_t*>(a)); }, &r) == guard::FAULTED) {
        guard::call([](void*) { bd::restore_after_fault(); }, nullptr);
        bd::note_fault();
        return 2;
    }
    return 1;
}
void ILCT_BdSceneFault(uint32_t where) { sc::test_set_fault(where); }
void ILCT_BdFocus(uint32_t f) { bd::test_set_focus(static_cast<uint8_t>(f)); }
// Returns focus() << 8 | choice().
uint32_t ILCT_BdConfigure(uint32_t backdrop, uint32_t focus)
{
    ilc_settings s = default_settings();
    s.menu_backdrop = static_cast<uint8_t>(backdrop);
    s.menu_backdrop_focus = static_cast<uint8_t>(focus);
    bd::configure_from_settings(s);
    return static_cast<uint32_t>(bd::focus()) << 8 | bd::choice();
}
void ILCT_BdSceneFailTargets(uint32_t bits) { sc::test_fail_targets(bits); }
void ILCT_BdSceneForceScale(uint32_t scale) { sc::test_force_scale(scale); }
void ILCT_BdSceneCapture(uint32_t on) { sc::test_capture_targets(on); }
// Reference counts with only the test's own left (0: none).
uint32_t ILCT_BdSceneCapturedRefs(uint32_t* out, uint32_t cap) { return sc::test_captured_refs(out, cap); }

// -1 the game's, 0 / 1 forced.
void ILCT_BdForceField(int32_t settled) { bd::test_force_field(settled); }
void ILCT_BdBeat(uint64_t ms) { bd::test_set_beat(ms); }
void ILCT_BdAgeLoad(uint32_t ms) { bd::test_age_load(ms); }
void ILCT_BdFade(uint32_t ms, int64_t elapsed_ms) { bd::test_set_fade(ms, elapsed_ms); }
void ILCT_BdCacheDrop(void) { sc::cache_drop(); }
uint32_t ILCT_BdCacheRead(uint32_t* out, uint32_t cap) { return sc::test_read_cache(out, cap); }
uint64_t ILCT_BdCacheKey(void) { return sc::cache_key(); }
uint64_t ILCT_BdKeyOf(uint32_t zone, uint32_t w, uint32_t h) { return sc::key_of(zone, w, h); }
void ILCT_BdTimer(uint32_t on) { sc::test_set_timer(on); }
// 1 = on, the default after a reset.
void ILCT_BdGrade(uint32_t on) { sc::test_set_grade(on); }
// n ovals of (x, y, h), as LM-12 calls it.
void ILCT_BdOvals(const float* xyh, uint32_t n)
{
    sc::oval v[sc::OVALS_MAX] = {};
    for (uint32_t k = 0; k < n && k < sc::OVALS_MAX; ++k) {
        v[k] = {xyh[k * 3], xyh[k * 3 + 1], xyh[k * 3 + 2]};
    }
    bd::set_ovals(v, n);
}
// Returns the count; *gen = their generation.
uint32_t ILCT_BdOvalRead(float* out, uint32_t cap, uint32_t* gen)
{
    sc::oval v[sc::OVALS_MAX] = {};
    const uint32_t n = bd::test_read_ovals(v, sc::OVALS_MAX, gen);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        out[k * 3] = v[k].x;
        out[k * 3 + 1] = v[k].y;
        out[k * 3 + 2] = v[k].h;
    }
    return n;
}
float ILCT_BdFlatness(const float* view, float cot_half_fov) { return sc::flatness(view, cot_half_fov); }
// 1: the record reads as being written, so the render thread gets no ovals, generation 0.
void ILCT_BdHoldOvals(uint32_t on) { bd::test_hold_ovals(on); }

// AddRef then Release.
uint32_t ILCT_BdWarpRefs(uint32_t* out, uint32_t cap)
{
    sentinel& s = g_bw.s;
    IUnknown* objs[] = {s.layout, s.vb, s.ib, s.cb, s.vs, s.ps, s.srv, s.sampler, s.raster, s.blend, s.depth,
                        s.rtv, s.dsv, s.target_srv, g_bw.target};
    const uint32_t n = sizeof(objs) / sizeof(objs[0]);
    for (uint32_t k = 0; k < n && k < cap; ++k) {
        objs[k]->AddRef();
        out[k] = objs[k]->Release();
    }
    return n;
}

}  // extern "C"
