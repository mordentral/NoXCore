// The 3D view's depth-buffered world (view3d_gpu.cpp): a texel times the vertex colour; under the alpha cut-off the
// pixel is dropped, so a sprite's transparent parts neither show nor hide what's behind them. The distance's
// fog colour is added on by the vertex's share (the colour already faded by the rest).
//
// The original art (u_extra.x 1: drawn with the nearest sampler) is smoothed up close: where a texel covers more
// than a pixel, the four texels round the point blended (by their alpha: a clear texel's colour doesn't darken
// the edge), so its outline follows the blend's alpha at the cut-off rather than the texels' squares. Further
// off it's the nearest texel, as drawn.
//
// A sprite with a mask (u_mask.zw its size, at u_mask.xy on the mask atlas) doesn't draw the pixels it marks
// (its art's baked shadow, which the 3D view casts itself): the mask laid over the sprite's place in its
// texture (u_place), whatever the texture's size.
cbuffer Params : register(b0, space3)
{
    float4 u_params; // x: the alpha cut-off (0 for blended draws); yzw: the fog colour
    float4 u_extra;  // x: 1 smoothed up close; y: 1 a light of its own (a flame, a missile)
    float4 u_mask;   // the mask's place on the atlas (w 0: none)
    float4 u_place;  // the sprite's place in its texture, 0-1
    float4 u_foot;   // w: how the shadows fall on it (shadowed()'s `kind`; 0: not at all); a picture's place
    float4 u_body;   // view3d_through.hlsli
    float4 u_room;
};
#include "view3d_through.hlsli"
#ifdef SHADOWS
#include "view3d_shadows.hlsli"
#endif

#include "view3d_lava_common.hlsli"

Texture2D u_texture : register(t0, space2);
Texture2D u_masks : register(t1, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_masks_sampler : register(s1, space2);

struct PSInput {
    float4 v_color : TEXCOORD0;
    float4 v_uv : TEXCOORD1; // z: the fog colour's share
#ifdef SHADOWS
    float4 v_clip : TEXCOORD2;
#endif
    float4 pos : SV_Position;
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself, for the halo round it (view3d_gpu.hpp)
};

// Whether the mask marks the sprite's point at texture coordinate uv.
bool masked(float2 uv)
{
    if (u_mask.z <= 0.0) {
        return false;
    }
    const float2 rel = (uv - u_place.xy) / u_place.zw;
    const int2 at = clamp(int2(floor(rel * u_mask.zw)), int2(0, 0), int2(u_mask.zw) - 1);
    return u_masks.Load(int3(int2(u_mask.xy) + at, 0)).r > 0.5;
}

PSOutput main(PSInput input)
{
    if (seenThrough(input.pos, u_body, u_room, 0.0)) {
        discard;
    }
    float4 t;
    float w, h;
    u_texture.GetDimensions(w, h);
    const float2 size = float2(w, h);
    const float2 pos = input.v_uv.xy * size;
    const float2 across = fwidth(pos);
    if (u_extra.x > 0.5 && max(across.x, across.y) < 1.0) {
        const float2 q = pos - 0.5;
        const float2 cell = floor(q);
        const float2 f = q - cell;
        const int2 last = int2((int)w - 1, (int)h - 1);
        const int2 i = int2(cell);
        float4 a = u_texture.Load(int3(clamp(i, int2(0, 0), last), 0));
        float4 b = u_texture.Load(int3(clamp(i + int2(1, 0), int2(0, 0), last), 0));
        float4 e = u_texture.Load(int3(clamp(i + int2(0, 1), int2(0, 0), last), 0));
        float4 d = u_texture.Load(int3(clamp(i + int2(1, 1), int2(0, 0), last), 0));
        // (A masked texel counts as clear.)
        a.a *= masked((cell + 0.5) / size) ? 0.0 : 1.0;
        b.a *= masked((cell + float2(1.5, 0.5)) / size) ? 0.0 : 1.0;
        e.a *= masked((cell + float2(0.5, 1.5)) / size) ? 0.0 : 1.0;
        d.a *= masked((cell + 1.5) / size) ? 0.0 : 1.0;
        const float4 top = lerp(float4(a.rgb * a.a, a.a), float4(b.rgb * b.a, b.a), f.x);
        const float4 bottom = lerp(float4(e.rgb * e.a, e.a), float4(d.rgb * d.a, d.a), f.x);
        const float4 p = lerp(top, bottom, f.y);
        t = float4(p.a > 0.0 ? p.rgb / p.a : float3(0.0, 0.0, 0.0), p.a);
    } else {
        if (masked(input.v_uv.xy)) {
            discard;
        }
        t = u_texture.Sample(u_sampler, input.v_uv.xy);
        // The mask is in the original's pixels: a finer picture's shadow runs a little past its steps.
        if (u_mask.z > 0.0 && max(t.r, max(t.g, t.b)) < 0.12) {
            const float2 step = u_place.zw / u_mask.zw;
            if (masked(input.v_uv.xy + float2(step.x, 0.0)) || masked(input.v_uv.xy - float2(step.x, 0.0)) ||
                masked(input.v_uv.xy + float2(0.0, step.y)) || masked(input.v_uv.xy - float2(0.0, step.y))) {
                discard;
            }
        }
    }
    float4 c = t * input.v_color;
    if (c.a < u_params.x) {
        discard;
    }
    PSOutput o;
    o.glow = float4(u_extra.y * brightPart(c.rgb), c.a);
#ifdef SHADOWS
    c.rgb = reshaded(c.rgb, input.v_clip, u_foot);
#endif
    c.rgb += u_params.yzw * input.v_uv.z;
    o.colour = c;
    return o;
}
