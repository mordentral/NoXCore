// The 3D view's rain and snow (view3d_weather.cpp): a drop's streak, its splash or a flake, in the light there, behind
// what the world's own depth has before it.
#include "view3d_weather_common.hlsli"

cbuffer Params : register(b0, space3)
{
    float4 u_depth;   // depth to clip z: times, plus
    float4 u_ambient; // the light where no lamp's is; w: 1 the lights' sum is there
    float4 u_colour;  // w: how solid
    float4 u_lit;     // how bright with no light at all, and how much more in full light
};

Texture2D u_world : register(t0, space2);
Texture2D u_sum : register(t1, space2); // the lights' sum on the floor (LightMap::summed)
SamplerState u_world_sampler : register(s0, space2);
SamplerState u_sum_sampler : register(s1, space2);

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // (none: only what it hides of the others')
};

PSOutput main(VSOutput input)
{
    float a = input.more.y * u_colour.a;
    const float world = u_depth.y / (u_world.Load(int3(int2(input.pos.xy), 0)).r - u_depth.x);
    if (input.more.x < 0.5) {
        a *= (1.0 - input.at.x * input.at.x) * smoothstep(-1.0, 0.7, input.at.y);
        a *= saturate((world - input.depth) / 3.0);
    } else if (input.more.x < 1.5) {
        const float from = length(input.at);
        a *= (1.0 - smoothstep(0.1, 0.24, abs(from - 0.74))) * (1.0 - input.more.z);
        // (Only where there's ground right under it.)
        a *= abs(world - input.depth) < 4.0 + 0.06 * input.depth ? 1.0 : 0.0;
    } else if (input.more.x > 3.5) {
        // A gust: weather.frag's, faded at both ends.
        a *= (1.0 - smoothstep(0.35, 1.0, abs(input.at.x))) * pow(saturate(sin(saturate(input.at.y * 0.5 + 0.5) * 3.14159265)), 1.5);
        a *= saturate((world - input.depth) / 3.0);
    } else if (input.more.x > 2.5) {
        // A mote of dust: a soft edge and a brighter core.
        const float from = length(input.at);
        a *= saturate((1.0 - smoothstep(0.55, 1.0, from)) * 0.75 + (1.0 - smoothstep(0.0, 0.45, from)) * 0.35);
        a *= saturate((world - input.depth) / 3.0);
    } else {
        a *= smoothstep(0.0, 0.7, 1.0 - dot(input.at, input.at));
        a *= saturate((world - input.depth) / 3.0);
    }
    if (a <= 0.003) {
        discard;
    }
    float3 light = u_ambient.rgb;
    if (u_ambient.w > 0.5 && all(input.light == saturate(input.light))) {
        light = max(light, u_sum.SampleLevel(u_sum_sampler, input.light, 0.0).rgb);
    }
    const float3 c = saturate(u_colour.rgb * (u_lit.x + u_lit.y * min(light, 1.3)));
    PSOutput o;
    o.colour = float4(c * a, a);
    o.glow = float4(0.0, 0.0, 0.0, a);
    return o;
}
