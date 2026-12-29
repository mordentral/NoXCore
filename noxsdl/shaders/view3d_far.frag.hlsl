// The 3D view's ground past the near world (view3d_far.cpp): the map's floor seen from above, one picture of it all, in
// the map's own light, fading into the sky with distance. What shines by itself (lava) has no alpha there.
cbuffer Params : register(b0, space3)
{
    float4 u_fog;   // what the distance fades to; w: 1 the way there from the near ground
    float4 u_eye;   // x, y, height; w: the fog's end
    float4 u_light; // the light texture's corner, z: its side in texels; w: the fog's length
    float4 u_place; // the picture's corner on the map, and 1 over its sides
    float4 u_about; // the middle of the near ground
};

Texture2D u_floor : register(t0, space2);
Texture2D u_map_light : register(t1, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_light_sampler : register(s1, space2);

#ifdef SHADOWS
#include "view3d_shadows.hlsli"
#endif

struct PSInput {
    float2 at : TEXCOORD0;
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
};

PSOutput main(PSInput input)
{
    const float distance = length(input.at - u_eye.xy), about = length(input.at - u_about.xy);
    const float4 floor_ = u_floor.Sample(u_sampler, (input.at - u_place.xy) * u_place.zw);
    static const float kNearby = 760.0, kOver = 140.0; // (view3d_far.hpp's)
    if (u_fog.w < 0.5 && about < kNearby) {
        discard;
    }
    const float2 cell = float2(input.at.x - input.at.y, input.at.x + input.at.y) / 23.0 - u_light.xy;
    float3 light = u_map_light.SampleLevel(u_light_sampler, cell / u_light.z, 0.0).rgb;
#ifdef SHADOWS
    light = farLit(input.at, float3(0.0, 0.0, 1.0), 3.0, light);
#endif
    float3 c = floor_.rgb * lerp(float3(1.0, 1.0, 1.0), light, floor_.a);
    float left = saturate((u_eye.w - distance) / u_light.w);
    // (Where the map has no floor it's black, as near by; but not all the way to the sky.)
    left *= lerp(saturate((2.0 * kNearby - about) / kNearby), 1.0, saturate(max(floor_.r, max(floor_.g, floor_.b)) * 40.0));
    c = lerp(u_fog.rgb, c, left);
    PSOutput o;
    o.colour = float4(c, u_fog.w > 0.5 ? smoothstep(0.0, 1.0, (about - (kNearby - kOver)) / kOver) : 1.0);
    o.glow = float4(0.0, 0.0, 0.0, o.colour.a);
    return o;
}
