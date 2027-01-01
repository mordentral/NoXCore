// The 3D view's characters (view3d_figures.cpp): the layer's own picture in the colours it's worn in, its fine shape
// from the normal picture, shaded as the game's art is (its light from the upper right, behind who looks), in the
// map's light, fading to the fog as everything does.
cbuffer Params : register(b0, space3)
{
    float4 u_fog;   // the fog's colour
    float4 u_eye;   // x, y, height; w: the fog's end
    float4 u_light; // the light texture's corner, its side in texels; w: the fog's length
    float4 u_sky;   // the sky's colour at the top
    float4 u_way;   // the way the view looks; z: 1 our own body; w: how far it's from above (1), 0 in first person
    float4 u_body;  // view3d_through.hlsli (not our own)
    float4 u_room;
    float4 u_close;
};
#include "view3d_through.hlsli"

#ifdef SHADOWS
#include "view3d_shadows.hlsli"
#endif

cbuffer Worn : register(b2, space3)
{
    float4 u_dyes[8]; // by the zone picture's byte
    float4 u_look;    // x: alpha, yzw: its light instead of the map's (under 0: the map's)
    float4 u_shine;   // the highlight's strength and power; z: 1 all of it in one colour (the first dye); w: 1 what's under the floor not drawn
    float4 u_tint;    // the highlight's own colour; w: 1 gear, its metal a little dull; up to 2 a weapon's, polished
};

Texture2D u_texture : register(t0, space2);
Texture2D u_map_light : register(t1, space2);
Texture2D u_normals : register(t2, space2); // across, up; the third: the soft shade
Texture2D u_zones : register(t3, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_light_sampler : register(s1, space2);
SamplerState u_normal_sampler : register(s2, space2);
SamplerState u_zone_sampler : register(s3, space2);

#ifdef SHADOWS // (after view3d_shadows.hlsli's)
Texture2D u_colour_second : register(t12, space2);
Texture2D u_shade_second : register(t13, space2);
SamplerState u_colour_second_sampler : register(s12, space2);
SamplerState u_shade_second_sampler : register(s13, space2);
#else
Texture2D u_colour_second : register(t4, space2);
Texture2D u_shade_second : register(t5, space2);
SamplerState u_colour_second_sampler : register(s4, space2);
SamplerState u_shade_second_sampler : register(s5, space2);
#endif
#include "view3d_in_two.hlsli"

struct PSInput {
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float arm : TEXCOORD3;
    float4 pos : SV_Position;
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
};

static const float kHighlight = 130.0 / 255.0; // (the pack export's kDullKnee)
static const float kDarkest = 18.0 / 255.0;    // of a figure's own: only its shadow is darker
static const int kFine = 5;
static const float2 kFineAt[kFine] = {float2(0.0, 0.0), float2(0.38, 0.12), float2(-0.12, 0.38), float2(-0.38, -0.12), float2(0.12, -0.38)};

// `finer`: from a picture so many times as large as the view has room for.
float3 dyeAt(float2 uv, float finer)
{
    // The four texels round the place, each its own zone's colour: the zones themselves can't be mixed.
    const float level = floor(max(u_zones.CalculateLevelOfDetail(u_zone_sampler, uv) - finer, 0.0) + 0.5);
    float w, h, levels;
    u_zones.GetDimensions(level, w, h, levels);
    const float2 at = uv * float2(w, h) - 0.5;
    const float2 low = floor(at), part = at - low, most = float2(w, h) - 1.0;
    float3 sum = 0.0;
    for (int i = 0; i < 4; ++i) {
        const float2 step = float2(i & 1, i >> 1);
        const int zone = (int)(u_zones.Load(int3(clamp(low + step, 0.0, most), level)).r * 255.0 + 0.5);
        const float2 share = lerp(1.0 - part, part, step);
        sum += u_dyes[min(zone, 7)].rgb * share.x * share.y;
    }
    return sum;
}

PSOutput main(PSInput input)
{
    if (seenThrough(input.pos, u_body, u_room, u_close.xy)) {
        discard;
    }
    const float3 toEye = u_eye.xyz - input.world;
    const float distance = length(toEye);
    if (u_shine.w > 0.5 && input.world.z < 0.0) {
        discard;
    }
    if (u_way.z > 0.5) {
        // Our own body: what's right at the eye goes, in a fine pattern, and the insides that would show there.
        const float grain = frac(52.9829189 * frac(dot(floor(input.pos.xy), float2(0.06711056, 0.00583715))));
        if (distance < lerp(2.5, 4.0, grain) || input.arm < 0.0 || (distance < 16.0 && dot(input.normal, toEye) < 0.0)) {
            discard;
        }
    }
    float3 c = togetherColour(u_texture.Sample(u_sampler, input.uv).rgb, u_colour_second.Sample(u_colour_second_sampler, input.uv).rgb);
    float3 bent = u_normals.Sample(u_normal_sampler, input.uv).rgb;
    bent.b = togetherShade(bent, u_shade_second.Sample(u_shade_second_sampler, input.uv).rgb);
    const float3 dye = dyeAt(input.uv, 0.0);

    // The picture's own ways across and up, from how it lies here.
    float3 n = normalize(input.normal + float3(0.0, 0.0, 1e-6));
    const float3 px = ddx(input.world), py = ddy(input.world);
    const float2 ux = ddx(input.uv), uy = ddy(input.uv);
    const float3 ox = cross(py, n), oy = cross(n, px);
    const float3 across = ox * ux.x + oy * uy.x, down = ox * ux.y + oy * uy.y;
    const float size = rsqrt(max(max(dot(across, across), dot(down, down)), 1e-20));
    const float2 turn = bent.xy * 2.0 - 1.0;
    const float flip = dot(cross(px, py), n) < 0.0 ? -1.0 : 1.0;
    n = normalize((across * turn.x - down * turn.y) * size * flip + n * sqrt(saturate(1.0 - dot(turn, turn))) + float3(0.0, 0.0, 1e-6));

    // (The light keeps to the view: from above it's turned down with it, as it was when the 2D view's pictures were taken.)
    float lean, level;
    sincos(u_way.w * 0.78539816, lean, level);
    const float3 way = u_way.x * float3(0.0, 0.39, 0.0) - u_way.y * float3(0.39, 0.0, 0.0) + float3(u_way.xy, 0.0) * (0.62 * lean - 0.67 * level) +
                       float3(0.0, 0.0, 0.62 * level + 0.67 * lean);
    const float3 view = toEye / max(distance, 1e-3);
    if (u_shine.z > 0.5) {
        c = dot(c, float3(0.3, 0.59, 0.11)) * u_dyes[0].rgb;
    } else {
        c *= dye;
    }
    // (Metal mirrors what's round it, the sky more than the ground: its side away from the light isn't black.)
    const float mirrors = saturate((u_shine.x - 0.2) * 5.0);
    const float about = mirrors * lerp(0.68, 1.0, saturate(0.5 - 0.5 * reflect(view, n).z));
    // (Metal that's lit fully, and its highlight, a little dull, as the game's own figures are.)
    const float lit = 0.35 + 0.89 * saturate(dot(n, way) + 0.09);
    const float polished = mirrors * saturate(u_tint.w - 1.0), dull = mirrors * saturate(u_tint.w) - polished;
    float shade = max(lerp(lit, min(lit, 1.0 + (lit - 1.0) * 0.6), dull), about);
    if (polished > 0.0) {
        // (A weapon's metal: the ground dark, the horizon bright and a wide light in it, so a flat blade isn't all one
        // shade: what it mirrors changes along it, and as it moves.)
        const float3 seen = reflect(-view, n);
        const float round = lerp(0.4, 1.1, smoothstep(-0.6, 0.35, seen.z)) + 0.8 * exp(-14.0 * seen.z * seen.z);
        const float wide = pow(saturate(0.5 + 0.5 * dot(seen, normalize(way))), 6.0);
        const float edge = pow(1.0 - saturate(dot(n, view)), 4.0);
        shade = lerp(shade, round + 1.9 * wide + 0.5 * edge, polished);
    }
    c *= shade;
    c += lerp(1.0, 0.78, dull) * u_shine.x * pow(saturate(dot(n, normalize(way + view))), u_shine.y) * dye * u_tint.rgb;
    c *= bent.b;
    [branch] if (u_way.w > 0.0) {
        // From above as those pictures are shaded: darker away from the light, no metal's mirror, clothes' and gear's
        // highlights held back, and never quite black, all before the colours they're worn in.
        const float shaded = (0.24 + 1.03 * saturate(dot(n, way) + 0.1)) * bent.b;
        const float3 shines = 0.94 * u_shine.x * pow(saturate(dot(n, normalize(way + view))), u_shine.y) * bent.b * u_tint.rgb;
        // (So small, a texel of the picture is wider than a sleeve and has the hair's beside it in it: several finer ones instead.)
        float3 bare = 0.0, worn = 0.0, dyes = 0.0;
        for (int i = 0; i < kFine; ++i) {
            const float2 at = input.uv + ux * kFineAt[i].x + uy * kFineAt[i].y;
            const float3 one = togetherColour(u_texture.SampleGrad(u_sampler, at, ux * 0.25, uy * 0.25).rgb,
                                              u_colour_second.SampleGrad(u_colour_second_sampler, at, ux * 0.25, uy * 0.25).rgb);
            const float3 its = dyeAt(at, 2.0);
            bare += one / kFine;
            dyes += its / kFine;
            worn += one * its / kFine;
        }
        const float3 p = bare * shaded + shines;
        const float grey = dot(p, 1.0 / 3.0);
        const float less = u_tint.w > 0.0 && grey > kHighlight ? (kHighlight + (grey - kHighlight) * 0.78) / grey : 1.0;
        const float more = max(kDarkest - max(p.r, max(p.g, p.b)), 0.0);
        c = lerp(c, u_shine.z > 0.5 ? (dot(p, float3(0.3, 0.59, 0.11)) * less + more) * u_dyes[0].rgb : (worn * shaded + shines * dyes) * less + more * dyes, u_way.w);
    }

    const float3 out_ = normalize(input.normal + float3(0.0, 0.0, 1e-6));
    const float2 cell = float2(input.world.x - input.world.y, input.world.x + input.world.y) / 23.0 - u_light.xy;
    float3 light = u_look.y < 0.0 ? u_map_light.SampleLevel(u_light_sampler, cell / u_light.z, 0.0).rgb : u_look.yzw;
#ifdef SHADOWS
    if (u_look.y < 0.0) {
        float3 before;
        light = shadowed(input.world, out_, 4.0, input.world.xy, before);
    }
#endif
    c = min(c * light, 1.0);
    const float left = saturate((u_eye.w - length(toEye.xy)) / u_light.w);
    c = lerp(u_fog.rgb, c, left);
    PSOutput o;
    o.colour = float4(c, u_look.x);
    o.glow = float4(0.0, 0.0, 0.0, u_look.x);
    return o;
}
