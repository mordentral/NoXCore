// What hangs in the air under nox.weather's fog, snow and rain (air_light.cpp, GPU renderer), lit by the
// light it's in: the game's lights, softened as the air scatters them, so each has a glow round it and
// what stands in one's way a dark shaft behind it. Not in the game. A quad over the view, uv 0-1 across
// it; what comes out is screened over the scene, black where there's nothing.

Texture2D u_texture : register(t0, space2); // the light over the view, softened (AirLight)
SamplerState u_sampler : register(s0, space2);

cbuffer Haze : register(b0, space3)
{
    float4 u_view;    // the view in the world: left, top, width, height
    float4 u_ambient; // rgb: the ambient light, a: how thick the air is, 0-1
    float4 u_air;     // rgb: its own colour, a: how much it shows of the lights
    float4 u_drift;   // xy: how far it has drifted, world units, z: how patchy it is, w: how much it shows of the ambient light
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

float hash(float2 p)
{
    p = frac(p * float2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return frac((p.x + p.y) * p.x);
}

float noise(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(hash(i), hash(i + float2(1, 0)), u.x), lerp(hash(i + float2(0, 1)), hash(i + float2(1, 1)), u.x), u.y);
}

// Banks and wisps: four sizes of noise, each finer one drifting a little faster.
float banks(float2 world, float2 drift)
{
    float sum = 0.0;
    float share = 0.5;
    float2 p = world / 340.0;
    float2 d = drift / 340.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        sum += share * noise(p - d + float(i) * 17.3);
        share *= 0.5;
        p = float2(0.8 * p.x - 0.6 * p.y, 0.6 * p.x + 0.8 * p.y) * 2.03; // (turned, so no grid shows)
        d = float2(0.8 * d.x - 0.6 * d.y, 0.6 * d.x + 0.8 * d.y) * 2.03 * 1.15;
    }
    return sum / 0.9375;
}

float4 main(PSInput input) : SV_Target0
{
    const float3 light = u_texture.Sample(u_sampler, input.v_uv).rgb;
    const float2 world = u_view.xy + input.v_uv * u_view.zw;
    const float thick = u_ambient.a * lerp(1.0, 0.35 + 1.3 * smoothstep(0.28, 0.72, banks(world, u_drift.xy)), u_drift.z);
    // The lights over the ambient light, mostly in the colour the two have together (what's added alone has a
    // white lamp blue on a map with a warm ambient light).
    const float3 more = max(light - u_ambient.rgb, 0.0);
    const float most = max(more.r, max(more.g, more.b));
    const float3 tint = lerp(light / max(max(light.r, max(light.g, light.b)), 1e-4), more / max(most, 1e-4), 0.3);
    // (Of the ambient light's colour only half: fog is grey, whatever the ground under it.)
    const float3 even = lerp(u_ambient.rgb, dot(u_ambient.rgb, float3(0.3, 0.59, 0.11)), 0.5);
    const float3 lit = even * u_drift.w + tint * most * u_air.a;
    // (A grain under one step of the screen's colours, or so faint a slope shows in bands.)
    const float grain = (hash(input.v_uv * 4096.0 + frac(u_drift.xy)) - 0.5) / 255.0;
    return float4(saturate(u_air.rgb * lit * thick + grain * saturate(thick * 8.0)), 1.0) * input.v_color;
}
