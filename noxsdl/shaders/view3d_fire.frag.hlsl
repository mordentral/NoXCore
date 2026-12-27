// The 3D view's flames (view3d_fire.cpp): a particle, over what's there by as much as it's solid and adding its light to
// that; behind things and softly into them, by the world's own depth.
#include "view3d_fire_common.hlsli"
#include "noise_common.hlsli"

cbuffer Params : register(b0, space3)
{
    float4 u_depth; // depth to clip z: times, plus; z: the clock, seconds
    float4 u_range; // the depth buffer's part the flames are in: where it begins, 1 over how long it is (what's past it is behind them)
};

Texture2D u_world : register(t0, space2);
SamplerState u_world_sampler : register(s0, space2);

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself, for the halo round it (view3d_gpu.hpp)
};

// Noise that rises `speed` (whole) cells a second, the same again after the clock's round.
float rising(float2 p, float speed)
{
    p.y -= u_depth.z * speed;
    const float2 i = floor(p), f = p - i;
    const float2 u = f * f * (3.0 - 2.0 * f);
    const float round = kRound * speed;
    const float low = i.y - round * floor(i.y / round), high = low + 1.0 < round ? low + 1.0 : 0.0;
    return lerp(lerp(hash(float2(i.x, low)), hash(float2(i.x + 1.0, low)), u.x), lerp(hash(float2(i.x, high)), hash(float2(i.x + 1.0, high)), u.x), u.y);
}

PSOutput main(VSOutput input)
{
    const float2 at = input.at.xy;
    float body = saturate(1.0 - dot(at, at));
    if (body <= 0.0) {
        discard;
    }
    const float age = input.body.a, wild = input.tip.a;
    float3 c;
    float a;
    if (input.more.x < 0.5) {
        // Tongues: the noise stretched upwards and bent sideways by a slower one, with two finer ones bent by the coarser for
        // ragged edges (the finest goes where it'd be under two pixels). What's left of the flame there, against its
        // outline's shape, is its heat too: hottest deep inside, red at every edge and round every hole. All of it by
        // the place in the flame alone: a particle's own round edge is soft and doesn't show in it.
        const float up = max(input.at.w, 0.0), across = input.at.z;
        const float side = across / (0.63 - 0.43 * min(up, 1.0));
        const float most = 1.08 - 0.58 * up - 0.62 * side * side - 3.5 * max(0.13 - input.at.w, 0.0) * wild - 0.2 * input.thin;
        const float fine = saturate(1.6 - 4.6 * 2.0 * fwidth(input.at.z) * input.noise.x);
        if (most + 0.5 * min(up, 1.0) <= 0.12) {
            discard; // (next to nothing of the noise is under that)
        }
        float2 cell = float2(across * input.noise.x + input.more.y, input.at.w * input.noise.y * 0.55);
        cell.x += (rising(float2(cell.x * 0.45, cell.y * 0.7), 2.0) - 0.5) * 2.6 * (0.3 + min(up, 1.0)) * wild;
        const float n = rising(cell, 3.0);
        const float m = rising(cell * float2(2.1, 2.2) + float2(7.3 + 1.2 * n, 0.0), 7.0);
        const float s = fine > 0.0 && wild > 0.0 ? lerp(0.5, rising(cell * float2(4.6, 4.4) + float2(3.1 + 1.6 * m, 0.0), 13.0), fine) : 0.5;
        const float frayed = lerp(0.5, 0.5 * n + 0.32 * m + 0.18 * s, lerp(0.3, 1.0, wild));
        const float left = most - frayed - (n - 0.47) * 0.9 * min(up, 1.0) * wild; // (further up the coarse one: tongues, and gaps between them)
        a = smoothstep(0.0, 0.05, left) * smoothstep(0.0, 0.3, body) * input.core.a * (1.0 - 0.7 * input.thin);
        const float heat = left - (0.5 * m + 0.5 * s - 0.42) * smoothstep(0.05, 0.25, left) * wild + (0.06 - 0.08 * min(up, 1.0)) * wild - 0.25 * (1.0 - input.core.a);
        c = heat < 0.15 ? lerp(input.tip.rgb, input.body.rgb, smoothstep(0.0, 0.15, heat)) : lerp(input.body.rgb, input.core.rgb, smoothstep(0.15, 0.41, heat));
    } else {
        const bool smoke = input.more.x > 1.5;
        if (smoke) {
            body *= body * (0.5 + 0.9 * noise(at * 1.6 + input.more.y));
        }
        a = body * input.core.a;
        c = lerp(input.body.rgb, input.core.rgb, smoothstep(0.1, 0.75, body));
    }
    const float world = u_depth.y / ((u_world.Load(int3(int2(input.pos.xy), 0)).r - u_range.x) * u_range.y - u_depth.x);
    a *= saturate((world - input.depth) / input.more.z);
    if (a <= 0.002) {
        discard;
    }
    const bool smoke = input.more.x > 1.5;
    PSOutput o;
    o.colour = float4(c * a, a * (smoke ? 1.0 : 0.9)) * input.more.w;
    o.glow = float4(smoke ? 0.0 : c * a, a) * input.more.w;
    return o;
}
