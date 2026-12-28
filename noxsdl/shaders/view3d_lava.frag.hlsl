// The 3D view's lava floor (view3d_lava.cpp): the floor's own triangles again, over it, where a mask says there's lava
// (its share of each point, so its edge against the ground is where the floor has it, as soft as there). The crust
// takes the map's light; the bright cracks shine by themselves.
cbuffer Params : register(b0, space3)
{
    float4 u_fog;   // the fog's colour
    float4 u_place; // the floor picture's corner on the map (the mask's too); z: its side in units, w: the mask's
    float4 u_light; // the light texture's corner, z: its side in texels
    float4 u_drift; // the layers' (view3d_lava_common.hlsli)
    float4 u_more;
};

Texture2D u_mask : register(t0, space2);
Texture2D u_lava : register(t1, space2);
Texture2D u_map_light : register(t2, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_lava_sampler : register(s1, space2);
SamplerState u_light_sampler : register(s2, space2);

#include "view3d_lava_common.hlsli"

struct PSInput {
    float4 v_color : TEXCOORD0; // what the distance leaves of the colour
    float4 v_uv : TEXCOORD1;    // z: the fog colour's share
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
};

PSOutput main(PSInput input)
{
    const float2 across = input.v_uv.xy * u_place.z;
    const float share = u_mask.Sample(u_sampler, across / u_place.w).a;
    const float2 world = u_place.xy + across;
    float shine;
    const float3 lava = lavaAt(u_lava, u_lava_sampler, world, u_drift, u_more, shine);
    if (share < 0.004) {
        discard;
    }
    const float2 cell = float2(world.x - world.y, world.x + world.y) / 23.0 - u_light.xy;
    const float3 light = u_map_light.SampleLevel(u_light_sampler, cell / u_light.z, 0.0).rgb;
    const float3 c = lava * lavaLight(light, u_more.y * (0.45 + 0.55 * shine)) * input.v_color.rgb;
    PSOutput o;
    o.colour = float4(c + u_fog.rgb * input.v_uv.z, share);
    o.glow = float4(brightPart(c) * shine * 0.5, share);
    return o;
}
