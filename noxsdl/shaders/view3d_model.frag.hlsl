// The 3D view's models (view3d_store.cpp): the texture, lit by the map's light where it stands,
// shaded by its face's turn, fading to the fog with distance as everything in the view does.
//
// The map's light comes on a texture of the area round the eye, a texel to each diamond between the
// lines walls stand on (turned 45 degrees to the map). A point takes it a little out along its
// normal, so a wall's two sides have each their own side's light.
//
// What shines by itself (an obelisk's panes, a lamp's glass, coals) has a second picture: its colour at full strength,
// black where nothing shines; it comes over the lit texture by the instance's strength, whatever the room's light.
// Lava's (a fountain's) runs down it: brighter and darker as the lava floor's surface is (view3d_lava_common.hlsli), and in
// the room's light's colour, as that is.
cbuffer Params : register(b0, space3)
{
    float4 u_fog;    // the fog's colour; w: the alpha cut-off
    float4 u_colour; // the part's colour; w: 1 not lit by the map
    float4 u_eye;    // x, y, height; w: the fog's end
    float4 u_light;  // the light texture's corner, its side in texels; w: the fog's length
    float4 u_sides;  // x: 1 seen from both sides (its normals turned to the eye), y: 1 blended over what's behind it, 2 a solid part of what fades; zw: the way the view looks
    float4 u_sky;    // the sky's colour at the top (the fog's is its horizon); w: 1 lava; under 0: a stone wall's picture that goes on from wall to wall, less one over how wide it is
    float4 u_drift;  // the lava's layers
    float4 u_more;   // x: its pictures a unit, y: how strongly it shines, zw: the third layer
    float4 u_body;   // view3d_through.hlsli
    float4 u_room;
    float4 u_close;
};
#include "view3d_through.hlsli"

Texture2D u_texture : register(t0, space2);
Texture2D u_map_light : register(t1, space2);
Texture2D u_glow : register(t2, space2);
Texture2D u_lava : register(t3, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_light_sampler : register(s1, space2);
SamplerState u_glow_sampler : register(s2, space2);
SamplerState u_lava_sampler : register(s3, space2);

#ifdef SHADOWS
Texture2D u_second : register(t12, space2); // (after view3d_shadows.hlsli's)
SamplerState u_second_sampler : register(s12, space2);
#else
Texture2D u_second : register(t4, space2);
SamplerState u_second_sampler : register(s4, space2);
#endif

#include "view3d_in_two.hlsli"
#include "view3d_lava_common.hlsli"

#ifdef SHADOWS
#include "view3d_shadows.hlsli"
#endif

struct PSInput {
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
    float3 normal : TEXCOORD2;
    nointerpolation float4 look : TEXCOORD3;
    nointerpolation float shine : TEXCOORD4;
    nointerpolation float3 dye : TEXCOORD5;
    nointerpolation float2 columns : TEXCOORD6;
    float4 pos : SV_Position;
};

// The sky behind a point `up` for each unit away (view3d_sky.frag.hlsl's rise): what's far off fades to it.
float3 skyAt(float up)
{
    static const float2 kBands[8] = {float2(0.0, 0.0), float2(0.08749, 0.01542), float2(0.21256, 0.08243), float2(0.40403, 0.24629),
                                     float2(0.70021, 0.52206), float2(1.19175, 0.82690), float2(2.47509, 1.0), float2(11.43, 1.0)};
    float share = up > 0.0 ? 1.0 : 0.0;
    for (int i = 0; i < 7; ++i) {
        if (up >= kBands[i].x && up < kBands[i + 1].x) {
            share = lerp(kBands[i].y, kBands[i + 1].y, (up - kBands[i].x) / (kBands[i + 1].x - kBands[i].x));
        }
    }
    return lerp(u_fog.rgb, u_sky.rgb, share);
}

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself, for the halo round it (view3d_gpu.hpp)
};

PSOutput main(PSInput input)
{
    if (seenThrough(input.pos, u_body, u_room, u_close.xy)) {
        discard;
    }
    // (Walls stand along the map's two diagonals: root two times x is how far along one is, either way, round corners too. What
    // of its stones is turned to x is seen by y instead, and what lies flat, a wall's top, from above.)
    const float3 turned = abs(input.normal);
    const float2 sheet = turned.z > 0.8 * length(turned) ? input.world.xy : float2(input.world.x * 1.41421356, -input.world.z);
    float4 c = u_texture.Sample(u_sampler, u_sky.w < 0.0 ? sheet * -u_sky.w : input.uv);
    const float4 aside = u_texture.Sample(u_sampler, u_sky.w < 0.0 ? float2(input.world.y * 1.41421356, -input.world.z) * -u_sky.w : input.uv);
    if (u_sky.w >= 0.0) {
        c.rgb = togetherColour(c.rgb, u_second.Sample(u_second_sampler, input.uv).rgb);
    }
    c = u_sky.w < 0.0 && turned.z <= 0.8 * length(turned) ? lerp(c, aside, smoothstep(0.86, 0.96, turned.x / max(length(turned.xy), 1e-4))) : c;
    if (c.a < u_fog.w || input.world.x < input.columns.x || input.world.x >= input.columns.y) {
        discard;
    }
    // (What isn't dyed of a dyed thing, a flag's emblem, is a quarter there in its picture.)
    c.rgb *= u_colour.rgb * lerp(float3(1.0, 1.0, 1.0), input.dye, u_sides.y > 0.5 && u_sides.y < 1.5 ? 1.0 : saturate(c.a * 1.34 - 0.34));
    c.a = u_sides.y > 1.5 ? input.look.x : u_sides.y > 0.5 ? c.a * input.look.x : 1.0;
    const float3 toEye = u_eye.xyz - input.world;
    float3 shining = u_glow.Sample(u_glow_sampler, input.uv).rgb * input.shine;
    if (u_sky.w > 0.5) {
        // (Ten pictures down while the first layer goes one: all the layers are where they were again then.)
        const float3 n = normalize(input.normal + float3(0.0, 0.0, 1e-6));
        float bright;
        const float down = -input.world.z * 0.7 - u_drift.x * 10.0 / u_more.x;
        // (Seen along each of the map's ways, by how far the surface turns there.)
        const float a = brightness(lavaAt(u_lava, u_lava_sampler, float2(input.world.y, down), u_drift, u_more, bright));
        const float b = brightness(lavaAt(u_lava, u_lava_sampler, float2(input.world.x, down), u_drift, u_more, bright));
        const float upright = lerp(a, b, smoothstep(0.2, 0.8, n.y * n.y / max(dot(n.xy, n.xy), 1e-4)));
        // (What lies flat, a pool, is seen from above, as the lava floor is, and only creeps.)
        const float flat = brightness(lavaAt(u_lava, u_lava_sampler, input.world.xy, u_drift, u_more, bright));
        shining *= 0.35 + 1.3 * smoothstep(0.3, 0.75, lerp(upright, flat, smoothstep(0.6, 0.85, abs(n.z))));
    }
    if (u_colour.w < 0.5) {
        float3 n = normalize(input.normal + float3(0.0, 0.0, 1e-6));
        if (u_sides.x > 0.5 && dot(n, toEye) < 0.0) {
            n = -n;
        }
        // Half a diamond out along the normal: from a wall's line to the middle of the one beside it.
        const float2 at = input.world.xy + n.xy * 8.13;
        const float2 cell = float2(at.x - at.y, at.x + at.y) / 23.0 - u_light.xy;
        float3 light = input.look.y < 0.0 ? u_map_light.SampleLevel(u_light_sampler, cell / u_light.z, 0.0).rgb : input.look.yzw;
        // The textures come from the game's pictures and hold their light already (from the lower
        // right): only what was evened out between a wall's two faces is put back, about 1.
        const float side = dot(n.xy, float2(0.7071, 0.7071));
        const float turn = 0.92 + 0.11 * side * side + 0.03 * side + 0.1 * saturate(n.z);
#ifdef SHADOWS
        float3 before;
        [branch] if (input.look.y < 0.0) {
            // (Past the near world the map's own light: view3d_far.hpp's kNearby less kOver, of its kSeen. Never from above.)
            const float away = smoothstep(0.0, 1.0, (length(toEye.xy) - (u_eye.w - 3000.0) - 620.0) / 140.0);
            const float kind = u_sides.x > 0.5 ? 4.0 : 1.0;
            const float3 own = light;
            [branch] if (away < 1.0) {
                light = shadowed(input.world, n, kind, at, before);
            }
            [branch] if (away > 0.0) {
                light = lerp(light, farLit(at - n.xy * 8.13, n, kind, own), away);
            }
        }
        c.rgb *= light * turn;
#else
        c.rgb *= light * turn;
#endif
        if (u_sky.w > 0.5) {
            shining *= lavaLight(light, u_more.y);
        }
        // Light in the glass, and not on it: what's lit of the glass is hidden by it, and it's as bright as before
        // but deeper, or the two and the halo together are paler than the game's.
        const float most = max(shining.r, max(shining.g, shining.b)), grey = 0.4 * min(shining.r, min(shining.g, shining.b));
        shining = (shining - grey) * (1.12 * most / max(most - grey, 1e-3));
        c.rgb = min(c.rgb * (1.0 - 0.7 * saturate(most)) + shining, max(c.rgb, 1.0));
    }
    const float left = saturate((u_eye.w - length(toEye.xy)) / u_light.w);
    if (left < 1.0) {
        // (A dark opening stays dark, but for the last of the way.)
        const bool dark = u_colour.w > 0.5 && max(u_colour.r, max(u_colour.g, u_colour.b)) < 0.02;
        c.rgb = lerp(skyAt(-toEye.z / max(-dot(toEye.xy, u_sides.zw), 1.0)), c.rgb, dark ? smoothstep(0.0, 0.3, left) : left);
    }
    PSOutput o;
    o.colour = c;
    const float share = saturate(max(shining.r, max(shining.g, shining.b)));
    o.glow = float4(brightPart(c.rgb) * share * left, c.a);
    return o;
}
