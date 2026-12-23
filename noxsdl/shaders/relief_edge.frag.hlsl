// Dynamic shadows' relief (relief.cpp): the light on the edges of what stands, over the whole view. Towards a light,
// the last few units before a thing's outline are bright: that's what makes someone stand out from the dark behind
// them. Each of the three colours goes its own way, so with a fire on one side and a mana crystal on the other, one
// edge is orange and the other blue.

Texture2D u_who : register(t0, space2);   // relief_who's
Texture2D u_light : register(t1, space2); // light_way's three
Texture2D u_across : register(t2, space2);
Texture2D u_down : register(t3, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_lightSampler : register(s1, space2);
SamplerState u_acrossSampler : register(s2, space2);
SamplerState u_downSampler : register(s3, space2);

cbuffer Edge : register(b0, space3)
{
    float4 u_view;    // the size of the world the light covers
    float4 u_ambient; // the map's own light; w, the zoom
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
    float4 v_position : SV_Position;
};

static const float3 kBright = float3(0.3, 0.59, 0.11);
static const float kFlame = 45.0; // (as relief's)
static const float kWide = 5.5;   // how wide an edge is, world units
static const int kSteps = 7;

static float2 g_last; // the view's last pixel

// (Past the view's edge it's as at it: what's cut off there has no edge.)
bool same(float2 pixel, float who)
{
    return abs(u_who.Load(int3((int2)clamp(pixel, 0.0, g_last), 0)).r - who) < 0.002;
}

// How much of the edge towards `to` (its length: how far from straight above) is at `pixel`.
float edge(float2 pixel, float2 to, float who, float zoom)
{
    const float sideways = length(to);
    [branch] if (sideways < 0.1) {
        return 0.0;
    }
    const float2 way = to / sideways * zoom;
    float far = kWide;
    [loop] for (int i = 1; i <= kSteps; ++i) {
        const float d = kWide * float(i) / float(kSteps);
        if (!same(pixel + way * d, who)) {
            far = d - 0.5 * kWide / float(kSteps);
            break;
        }
    }
    const float near_ = 1.0 - far / kWide;
    // (A staff or a blade is all edge: it takes some body behind it.)
    const float body = (same(pixel - way * 3.0, who) ? 0.4 : 0.0) + (same(pixel - way * 6.0, who) ? 0.35 : 0.0) + (same(pixel - way * 9.0, who) ? 0.25 : 0.0);
    return near_ * near_ * smoothstep(0.1, 0.6, sideways) * body;
}

float4 main(PSInput input) : SV_Target0
{
    const float2 pixel = input.v_position.xy;
    u_who.GetDimensions(g_last.x, g_last.y);
    g_last -= 1.0;
    const float4 who = u_who.Load(int3((int2)pixel, 0));
    [branch] if (who.r == 0.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    const float zoom = u_ambient.w;
    const float high = who.b * 255.0;
    const float2 where = (pixel / zoom + float2(0.0, high)) / u_view.xy;
    const float4 light = u_light.SampleLevel(u_lightSampler, where, 0.0);
    const float3 lx = u_across.SampleLevel(u_acrossSampler, where, 0.0).rgb;
    const float3 ly = u_down.SampleLevel(u_downSampler, where, 0.0).rgb;
    const float lum = max(dot(light.rgb, kBright), 1e-3);
    const float own = dot(u_ambient.rgb, kBright);
    // (What's in something's shadow gets less than the light there is.)
    const float gets = saturate((who.g - own) / max(min(lum, 1.0 - own), 0.03));
    [branch] if (gets < 0.02 || lum < 0.02) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    // On the screen, what's further back is higher up, and so is what's above.
    const float rise = light.a / lum * (1.0 - high / kFlame);
    float3 at;
    for (int c = 0; c < 3; ++c) {
        const float much = max(light[c], 1e-3);
        at[c] = edge(pixel, float2(lx[c] / much, (ly[c] / much - rise) * 0.707), who.r, zoom);
    }
    const float left = saturate(1.15 - own); // (a bright map leaves less to be seen)
    // (No light is of one colour alone: a fire's edge is orange, not red.)
    const float3 part = min(light.rgb, 1.0) * at;
    const float3 mixed = float3(dot(part, float3(1.0, 0.25, 0.1)), dot(part, float3(0.32, 0.75, 0.28)), dot(part, float3(0.1, 0.25, 1.0))) / 1.35;
    return float4(mixed * gets * who.a * left, 1.0);
}
