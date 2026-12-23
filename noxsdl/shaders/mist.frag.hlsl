// Dynamic shadows' light in the air (ground_mist.cpp): low mist, and dust in it, lit by the lights with their shadows.
// What comes out is screened over the scene, black where there's nothing.
//
// The first pass, small: u_texture is the lights over the floor. What's seen at a pixel is seen through the air in front of
// it, which stands over the floor further down the screen, a unit of height for each unit down; so it goes up through that
// air a step at a time, taking the light on the floor under it. The second, the view's size: u_texture is the first's.

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

cbuffer Mist : register(b0, space3)
{
    float4 u_view;    // the view in the world: left, top, width, height
    float4 u_ambient; // rgb: the ambient light, a: how thick it is
    float4 u_drift;   // xy: how far it has drifted, world units; z: seconds; w: 1, the second pass
    float4 u_dust;    // x: how bright the dust is; y: the zoom
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

static const int kSteps = 10;
static const float kHigh = 64.0; // units: as high as it goes
static const float kLow = 24.0;  // it's thinner by a factor of e each this much up
static const float kCell = 26.0; // the dust: at most one in each square this size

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

// Wisps, flatter than they're wide, the finer ones drifting past the others.
float wisps(float2 p, float2 drift)
{
    const float2 q = (p - drift) * float2(1.0, 1.5);
    const float sum = 0.55 * noise(q / 150.0) + 0.3 * noise(q / 62.0 - drift / 190.0 + 7.7) + 0.15 * noise(q / 25.0 + drift / 120.0 + 31.1);
    return 0.1 + 2.6 * smoothstep(0.38, 0.68, sum);
}

// What a light puts there over the map's own light: dim light hardly shows in the air, strong light does. Where many
// overlap it isn't many times as thick, and white light shows less than coloured: over a dark floor it's only grey.
float3 over(float3 light)
{
    const float3 more = max(light - u_ambient.rgb, 0.0);
    const float most = max(more.r, max(more.g, more.b));
    const float colour = 1.0 - min(more.r, min(more.g, more.b)) / max(most, 1e-4);
    return more * (smoothstep(0.3, 1.15, most) * 1.5 / (1.0 + 0.9 * most) * lerp(0.4, 1.0, saturate(colour * 1.8)));
}

float4 air(float2 uv)
{
    const float2 world = u_view.xy + uv * u_view.zw;
    float3 sum = 0.0;
    float3 bare = 0.0;
    float most = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        const float high = (float(i) + 0.5) / float(kSteps) * kHigh;
        const float share = exp(-high / kLow);
        const float2 under = float2(world.x, world.y + high);
        const float3 light = over(u_texture.SampleLevel(u_sampler, (under - u_view.xy) / u_view.zw, 0.0).rgb);
        // (Further up, the wisps over the same floor are others.)
        sum += light * share * wisps(under + float2(high * 0.15, -high * 0.8), u_drift.xy);
        bare += light * share;
        most += share;
    }
    // (Richer in colour than the light is, or a white one's looks like milk over the floor.)
    sum /= most;
    sum = max(lerp(dot(sum, float3(0.3, 0.55, 0.15)).xxx, sum, 1.35), 0.0);
    return float4(sum, dot(bare / most, float3(0.3, 0.55, 0.15)));
}

// The dust in the square `cell`: a speck that wanders about in it and glints now and then.
float speck(float2 cell, float2 world)
{
    const float a = hash(cell + 3.1);
    const float b = hash(cell + 47.7);
    const float c = hash(cell + 91.3);
    if (c > 0.6) {
        return 0.0;
    }
    const float t = u_drift.z;
    const float2 at = (cell + 0.5 + 0.32 * float2(sin(t * (0.17 + 0.2 * a) + b * 6.28), cos(t * (0.13 + 0.2 * b) + a * 6.28))
                       + 0.1 * float2(sin(t * 0.9 + a * 30.0), cos(t * 0.8 + b * 30.0))) * kCell;
    const float size = lerp(0.4, 0.8, a) + 0.45 / u_dust.y;
    const float2 d = (world - at) / size;
    const float glint = 0.35 + 0.65 * pow(0.5 + 0.5 * sin(t * (0.6 + b) + c * 40.0), 2.0);
    return exp(-dot(d, d)) * glint;
}

float4 main(PSInput input) : SV_Target0
{
    [branch] if (u_drift.w < 0.5) {
        return air(input.v_uv);
    }
    const float4 mist = u_texture.Sample(u_sampler, input.v_uv);
    const float2 world = u_view.xy + input.v_uv * u_view.zw;
    // (It drifts up the screen, with the air.)
    const float2 with_ = world - u_drift.xy * float2(0.5, 0.0) + float2(0.0, u_drift.z * 3.0);
    const float dust = speck(floor(with_ / kCell), with_);
    const float3 tint = mist.rgb / max(max(mist.r, max(mist.g, mist.b)), 1e-4);
    const float grain = (hash(input.v_uv * 4096.0 + frac(u_drift.xy)) - 0.5) / 255.0;
    const float3 shown = mist.rgb * u_ambient.a;
    return float4(saturate(shown / (1.0 + 0.8 * shown) + lerp(tint, 1.0, 0.35) * dust * saturate(mist.a * 5.0) * u_dust.x + grain * saturate(mist.a * 20.0)), 1.0);
}
