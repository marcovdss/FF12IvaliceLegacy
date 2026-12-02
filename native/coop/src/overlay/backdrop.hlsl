// The menu backdrop scene (a .bdpk map); compiled into backdrop_shaders.inc by tools/gen_overlay_shaders.py.

cbuffer camera : register(b0) {
    row_major float4x4 view_proj;
};

cbuffer draw_mode : register(b1) {
    float4 mode;   // x: discard a below this; y: 1 blended (alpha out min(a, 0.999)), 0 alpha out 1
};

struct vs_in {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float2 uv : TEXCOORD0;
    float4 colour : COLOR0;
};

struct ps_in {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
    float4 colour : COLOR0;
};

Texture2D albedo : register(t0);
SamplerState linear_wrap : register(s0);

ps_in vs_main(vs_in i)
{
    ps_in o;
    o.pos = mul(float4(i.pos, 1.0), view_proj);
    o.uv = i.uv;
    o.colour = i.colour;
    return o;
}

float4 ps_main(ps_in i) : SV_Target
{
    const float4 t = albedo.Sample(linear_wrap, i.uv);
    const float4 f = i.colour * (255.0 / 128.0);   // PS2-scaled vertex colour: 0x80 is 1.0
    const float a = t.a * f.a;                      // the engine's 2 x COLOR0.a x tex.a, not saturated
    clip(a - mode.x);
    return float4(t.rgb * saturate(f.rgb), mode.y > 0.5 ? min(a, 0.999) : 1.0);
}

// ---- the resolve: the supersampled scene into the cached image through a 2x tent filter ----

cbuffer resolve_pass : register(b1) {
    float4 texel;   // xy: one source texel in uv
    float4 job;     // w: 1 for the 2x tent filter
};

struct full_out {
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

Texture2D source : register(t0);
SamplerState linear_clamp : register(s0);

full_out vs_resolve(uint id : SV_VertexID)
{
    full_out o;
    const float2 t = float2((id << 1) & 2, id & 2);
    o.uv = t;
    o.pos = float4(t * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

float4 ps_resolve(full_out i) : SV_Target
{
    float3 c;
    if (job.w > 0.5) {
        // Four bilinear taps 0.75 texel off a 2x2 block's corner: a [1 3 3 1] / 8 tent on each axis.
        const float2 d = texel.xy * 0.75;
        c = source.SampleLevel(linear_clamp, i.uv + float2(-d.x, -d.y), 0).rgb;
        c += source.SampleLevel(linear_clamp, i.uv + float2(d.x, -d.y), 0).rgb;
        c += source.SampleLevel(linear_clamp, i.uv + float2(-d.x, d.y), 0).rgb;
        c += source.SampleLevel(linear_clamp, i.uv + float2(d.x, d.y), 0).rgb;
        c *= 0.25;
    } else {
        c = source.SampleLevel(linear_clamp, i.uv, 0).rgb;
    }
    return float4(c, 1.0);
}

// ---- the compose: the cached image into a pool texture through the focus blur, the even grade and the fade ----

cbuffer compose_pass : register(b1) {
    float4 tap;     // xy: one Gaussian tap step in uv (one target pixel along the pass's axis)
    float4 shape;   // x: taps each side (0: one plain sample); y: 1 / (2 sigma^2)
    float4 grade;   // x: saturation; y: brightness; z: fade alpha; w: 1 when the target holds linear values
};

float4 ps_compose(full_out i) : SV_Target
{
    const int r = (int)shape.x;
    float3 c = 0.0;
    float sum = 0.0;
    [loop] for (int k = -r; k <= r; ++k) {
        const float w = exp(-(float)(k * k) * shape.y);
        c += w * source.SampleLevel(linear_clamp, i.uv + tap.xy * (float)k, 0).rgb;
        sum += w;
    }
    c /= sum;
    // The grade works on gamma-encoded values, as a UNORM target holds them.
    if (grade.w > 0.5) {
        c = pow(abs(c), 1.0 / 2.2);
    }
    const float l = dot(c, float3(0.299, 0.587, 0.114));
    c = lerp(float3(l, l, l), c, grade.x) * grade.y;
    if (grade.w > 0.5) {
        c = pow(abs(c), 2.2);
    }
    return float4(c * grade.z, 1.0);
}

// ---- the feet ovals: a soft dark ellipse under each party copy, over the graded image ----

cbuffer oval_set : register(b0) {
    float4 oval[4];   // xy: centre in clip space; zw: half axes in clip space
    float4 look;      // x: peak opacity
};

struct oval_out {
    float4 pos : SV_Position;
    float2 local : TEXCOORD0;
    float peak : TEXCOORD1;
};

oval_out vs_oval(uint id : SV_VertexID)
{
    const float2 corner[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
    const float4 o = oval[id / 6];
    const float2 q = corner[id % 6];
    oval_out v;
    v.pos = float4(o.xy + q * o.zw, 0.0, 1.0);
    v.local = q;
    v.peak = look.x;
    return v;
}

float4 ps_oval(oval_out i) : SV_Target
{
    const float t = 1.0 - smoothstep(0.5, 1.0, length(i.local));
    return float4(0.0, 0.0, 0.0, i.peak * t);
}
