// The mist in an exit (view3d_mist.cpp): along each way one looks, from where that enters it to what stands in it or lies
// behind, by the world's own depth. It's as thick at each place as that is deep, so a passage fades out of sight and who
// walks into it goes with it (a doorway's leaves its first part clear, and lets nothing be seen at its end); it thins out over the walls' tops and to a side where no wall is, and drifts a little.
#include "noise_common.hlsli"

cbuffer Params : register(b0, space3)
{
    float4 u_depth;  // depth to clip z: times, plus; seconds; how much of it there is
    float4 u_eye;    // the eye in the exit: across, out, up; w: how thick it gets
    float4 u_size;   // how far it goes across, one way and the other; how deep; how high
    float4 u_colour; // w: 1 open to the first side, 2 to the other, 3 both
    float4 u_fog;    // what the distance fades to; w: where all is that
    float4 u_more;   // the length of that fade; the noise's own place; z: 1 a doorway; w: 1 with a roof
};

Texture2D u_world : register(t0, space2);
SamplerState u_world_sampler : register(s0, space2);

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself: nothing, but it's before what does
};

struct PSInput {
    float3 at : TEXCOORD0;
    float depth : TEXCOORD1;
    float4 pos : SV_Position;
};

// How it billows at a place, 0-1.
float billow(float3 p)
{
    const float2 at = float2(p.x + p.z * 0.45 + u_more.y, p.y * 0.8 + p.z * 1.1);
    return 0.65 * noise(at * 0.021 + float2(u_depth.z * 0.05, u_depth.z * 0.09)) + 0.35 * noise(at * 0.055 - float2(u_depth.z * 0.08, -u_depth.z * 0.06));
}

PSOutput main(PSInput input)
{
    const float3 way = input.at - u_eye.xyz;
    const float3 low = float3(-u_size.x, 0.0, -1.0), high = float3(u_size.y, u_size.z, u_size.w);
    const float3 safe = way + (1.0 - step(1e-4, abs(way))) * 2e-4;
    const float3 a = (low - u_eye.xyz) / safe, b = (high - u_eye.xyz) / safe;
    const float3 first = min(a, b);
    const float from = max(max(first.x, first.y), max(first.z, 0.0));
    const float world = u_depth.y / (u_world.Load(int3(int2(input.pos.xy), 0)).r - u_depth.x);
    const float to = min(world / max(input.depth, 0.01), 1.0);
    if (to <= from) {
        discard;
    }
    static const int kSteps = 6;
    const float whole = length(way), each = whole * (to - from) / float(kSteps);
    const bool openFirst = u_colour.w == 1.0 || u_colour.w == 3.0, openOther = u_colour.w > 1.5;
    // (Its billows are wide: worked out at two places along the way, the same whatever stands before them, and between those
    // it goes over from one to the other.)
    const float near = billow(u_eye.xyz + way * lerp(from, 1.0, 0.25)), far = billow(u_eye.xyz + way * lerp(from, 1.0, 0.7));
    float thick = 0.0, seen = 0.0, up = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        const float along = from + (to - from) * (float(i) + 0.5) / float(kSteps);
        const float3 p = u_eye.xyz + way * along;
        const float in01 = saturate(p.y / u_size.z);
        float t = p.y * (1.0 - smoothstep(u_size.w * 0.5, u_size.w, p.z) * (1.0 - u_more.w));
        t *= lerp(1.0, 4.0 * in01 * in01 * in01, u_more.z);
        if (openFirst) {
            t *= smoothstep(0.0, 60.0, p.x + u_size.x);
        }
        if (openOther) {
            t *= smoothstep(0.0, 60.0, u_size.y - p.x);
        }
        const float n = lerp(near, far, saturate(((along - from) / (1.0 - from) - 0.25) / 0.45));
        t *= 0.55 + 0.9 * n;
        thick += t;
        seen += n * t;
        up += p.z * t;
    }
    const float share = (1.0 - exp(-2.0 * u_eye.w * thick * each / (u_size.z * u_size.z))) * u_depth.w;
    if (share <= 0.003) {
        discard;
    }
    const float n = seen / max(thick, 1e-4);
    float3 c = u_colour.rgb * (0.86 + 0.28 * n);
    // (A doorway is darker the farther in.)
    c *= lerp(1.0, 1.25 - 0.9 * saturate(share), u_more.z);
    // Over the walls' tops it's before the sky or the dark: there it goes over into that, or it'd look like a glow.
    c = lerp(c, u_fog.rgb, smoothstep(0.45, 0.8, up / max(thick * u_size.w, 1e-4)) * (1.0 - u_more.z));
    c = lerp(c, u_fog.rgb, saturate((whole * from - (u_fog.w - u_more.x)) / u_more.x));
    c += (hash(input.pos.xy) - 0.5) / 255.0; // (or its slow steps would show as bands)
    PSOutput o;
    o.colour = float4(c * share, share);
    o.glow = float4(0.0, 0.0, 0.0, share);
    return o;
}
