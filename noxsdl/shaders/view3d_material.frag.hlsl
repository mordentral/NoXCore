// The 3D view's depth-buffered world (view3d_gpu.cpp), for sprites with material pixels (weapons, armour, robes): noxsdl's
// material shader (shaders/material.frag.hlsl, nearest filtering) with scene.frag's alpha cut-off.
//
// The image and its material bytes (0 plain, n = colour n - 1) come from two textures: the same
// one for an image with its material bytes beside it (twice its width), the BC7 page and its
// material page for the image pack's BC7 images (GpuAtlas). A material pixel becomes
// grey * colour >> 8 per channel.
//
// Up close (a texel over a pixel; u_fog.w 1: the original art) the four coloured texels round the
// point are blended by their alpha, as view3d_scene.frag.hlsl smooths; further off the nearest.
// Its mask (u_mask, on the mask atlas) hides its baked shadow's pixels, as the scene shader's does.
cbuffer Materials : register(b0, space3)
{
    float4 u_colour[7]; // RGB 0-255 by material colour index
    float4 u_params;    // y, z: the image's width and height in texels; w: the alpha cut-off
    float4 u_place;     // x, y: the image's corner in the texture; z, w: the texture's size
    float4 u_labels;    // x, y: the image's corner in the material texture
    float4 u_fog;       // rgb: the distance's fog colour (added by the vertex's share); w: 1 smoothed up close
    float4 u_mask;      // the mask's place on the atlas (w 0: none), over the image's own texels
    float4 u_foot;      // view3d_scene.frag's
    float4 u_body;   // view3d_through.hlsli
    float4 u_room;
};
#include "view3d_through.hlsli"
#ifdef SHADOWS
#include "view3d_shadows.hlsli"
#endif

Texture2D u_texture : register(t0, space2);
Texture2D u_labels_texture : register(t1, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_labels_sampler : register(s1, space2);
Texture2D u_masks : register(t2, space2);
SamplerState u_masks_sampler : register(s2, space2);

struct PSInput {
    float4 v_color : TEXCOORD0;
    float4 v_uv : TEXCOORD1; // z: the fog colour's share
#ifdef SHADOWS
    float4 v_clip : TEXCOORD2;
#endif
    float4 pos : SV_Position;
};

// The image's texel p (its own coordinates, clamped to it), its material coloured in; clear where masked.
float4 texel(int2 p)
{
    const int2 last = int2((int)u_params.y - 1, (int)u_params.z - 1);
    p = clamp(p, int2(0, 0), last);
    float4 c = u_texture.Load(int3(p + int2(u_place.xy), 0));
    if (u_mask.z > 0.0) {
        const float2 rel = (float2(p) + 0.5) / u_params.yz;
        const int2 at = clamp(int2(floor(rel * u_mask.zw)), int2(0, 0), int2(u_mask.zw) - 1);
        if (u_masks.Load(int3(int2(u_mask.xy) + at, 0)).r > 0.5) {
            c.a = 0.0;
        }
    }
    const float m = round(u_labels_texture.Load(int3(p + int2(u_labels.xy), 0)).r * 255.0);
    if (m > 0.5) {
        const float3 grey = round(c.rgb * 255.0);
        const float3 colour = u_colour[(int)min(m - 1.0, 6.0)].rgb;
        c.rgb = floor(grey * colour / 256.0) / 255.0;
    }
    return c;
}

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // (nothing of it shines by itself, and it hides what does)
};

PSOutput main(PSInput input)
{
    if (seenThrough(input.pos, u_body, u_room, 0.0)) {
        discard;
    }
    const float2 pos = input.v_uv.xy * u_place.zw - u_place.xy; // in the image's own texels
    const float2 across = fwidth(pos);
    float4 c;
    if (u_fog.w > 0.5 && max(across.x, across.y) < 1.0) {
        const float2 q = pos - 0.5;
        const float2 cell = floor(q);
        const float2 f = q - cell;
        const int2 i = int2(cell);
        const float4 a = texel(i);
        const float4 b = texel(i + int2(1, 0));
        const float4 e = texel(i + int2(0, 1));
        const float4 d = texel(i + int2(1, 1));
        const float4 top = lerp(float4(a.rgb * a.a, a.a), float4(b.rgb * b.a, b.a), f.x);
        const float4 bottom = lerp(float4(e.rgb * e.a, e.a), float4(d.rgb * d.a, d.a), f.x);
        const float4 p = lerp(top, bottom, f.y);
        c = float4(p.a > 0.0 ? p.rgb / p.a : float3(0.0, 0.0, 0.0), p.a);
    } else {
        c = texel(int2(floor(pos)));
    }
    c *= input.v_color;
    if (c.a < u_params.w) {
        discard;
    }
#ifdef SHADOWS
    c.rgb = reshaded(c.rgb, input.v_clip, u_foot);
#endif
    c.rgb += u_fog.rgb * input.v_uv.z;
    PSOutput o;
    o.colour = c;
    o.glow = float4(0.0, 0.0, 0.0, c.a);
    return o;
}
