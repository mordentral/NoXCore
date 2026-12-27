// The 3D view's particles (view3d.cpp addEffects): quads facing the eye, drawn after the world with
// its depth (hidden behind walls, not hiding each other). No texture: the look is worked out here,
// chosen by the texture coordinate's whole part, its fraction being the place on the quad (0-1):
//   u / 4: 0 glow     the effects' glow disc (fx_glow: the game's falloff), added on;
//                     the vertex alpha its intensity
//          1 core     a solid dot, soft at its edge (the sparks' and particles' centres)
//          2 puff     soft smoke (fx_puff: a round body broken up by value noise), v / 4 its seed
//          3 ribbon   a glowing line (beams, trails): bright down the middle, gone at the edges
//          5 line     a ribbon that throws no halo (the ring under what the crosshair is on)
struct PSInput {
    float4 v_color : TEXCOORD0;
    float4 v_uv : TEXCOORD1; // (z: the scene's fog share, not used here)
};

#include "noise_common.hlsli"

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself, for the halo round it (view3d_gpu.hpp)
};

PSOutput main(PSInput input)
{
    const float mode = floor(input.v_uv.x / 4.0);
    const float seed = floor(input.v_uv.y / 4.0);
    const float2 uv = float2(input.v_uv.x - mode * 4.0, input.v_uv.y - seed * 4.0);
    PSOutput o;
    const float2 p = uv * 2.0 - 1.0;
    float a = 0.0;
    float3 rgb = input.v_color.rgb;
    if (mode < 0.5) {
        const float halfWidth = sqrt(max(0.0, 1.0 - p.y * p.y));
        if (halfWidth > 0.0 && abs(p.x) < halfWidth) {
            a = (1.0 - abs(p.y)) * (1.0 - abs(p.x) / halfWidth);
        }
    } else if (mode < 1.5) {
        const float r2 = dot(p, p);
        a = saturate((1.0 - r2) * 4.0);
    } else if (mode < 2.5) {
        const float r2 = dot(p, p);
        if (r2 < 1.0) {
            const float body = (1.0 - r2) * (1.0 - r2);
            const float2 q = p * 1.7 + seed * 0.37;
            const float n = 0.6 * noise(q) + 0.4 * noise(q * 2.3 + 5.1);
            a = body * (0.5 + 0.9 * n);
            rgb *= 0.85 + 0.3 * n - 0.1 * p.y;
        }
    } else {
        const float across = 1.0 - abs(p.y);
        a = across * across;
    }
    if (a <= 0.0) {
        discard;
    }
    o.colour = float4(saturate(rgb), saturate(input.v_color.a * a));
    // (Smoke doesn't shine.)
    o.glow = float4(mode < 4.5 && (mode < 1.5 || mode > 2.5) ? o.colour.rgb : float3(0.0, 0.0, 0.0), o.colour.a);
    return o;
}
