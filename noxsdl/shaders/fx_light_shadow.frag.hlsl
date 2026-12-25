// One light of the per-pixel light map with dynamic shadows (lighting.cpp, light_shadow.hpp): fx_light's
// formula, then what stands between the light and the pixel, from the light's row of the shadow table.
//
// The quad is fx_light's, but its alpha also carries the row: row + (min(I, 31) + 4) / 64, the numerator
// being 35 at most. Row 0: no shadows, fx_light's own result. A row's texel k is the direction
// (k + 0.5) * 2 pi / 512 (y down), its distances over floor(I) as q is:
//     r  where a wall stops the light for good
//     g  where an object's shadow starts
//     b  where that shadow ends (0: no object that way; 100: it doesn't end)
//     a  the light's share that way (from a little way out: what stands at a cone's light is lit whole)
// A shadow that ends fades towards its end, over the last u_tip of its length: the further from the object,
// the more of a real light gets past its edge.
// Seven neighbouring rays are weighed round the pixel's own direction, over 1 ray each way at an object
// and up to 3 further behind it, so a shadow's edge is softer the further it falls. (Neighbours, never
// spaced out: a thin shadow would come out in stripes.) How far behind is taken from all seven: just
// outside a shadow the middle ray meets nothing. A wall's own edge is always weighed over 1 ray, so
// an object's shadow by a wall doesn't let light round it, and a ray the wall stops has no say in an
// object's shadow (it would thin the one of something that stands against it).
//
// lightshadow::wallShare and objectShare (light_shadow.cpp) work the same out on the CPU for the sprites:
// change both.
//
// After its rays a row has two texels of the light itself (lightshadow::RowTexels): how much brighter than the game's
// it is where it's weakest, how many outlines it throws, how many of others' it leaves out, its formula's numerator;
// and how bright its colour is.
//
// Outlines are what creatures and trees throw instead (shadow_outlines.hpp), four texels each from the ninth after the
// rays (lightshadow::OutlineTexels):
//     0  xy where the light is taken to be, over floor(I); zw the way from there to the thing's feet, over its length
//     1  that length and the light's height, world units; how far the masks go below the feet and above them
//     2  and to their left and right; how much of the shadow there is; the second mask's share
//     3  where the feet are in the atlas, in the first mask and in the second
// The mask is a flat picture standing at the feet, square on to that way, a pixel for each world unit. The line
// from the light to a place on the floor meets it 1 / along of the way: there the mask says how much of the light
// is stopped. The higher it's met, the wider the flame shines round its edge, so the softer the shadow.
// One of what lies on the floor has a height below 0: the mask is its shape there, moved so far away from the light.
//
// The last ones are other lights', which a light carried about leaves out, as dark as those are bright: the six texels
// before the outlines have where each one's light is, over floor(I), this light's floor(I) over that one's, and its row
// (lightshadow::CutTexels). What that light doesn't get to isn't left out.
//
// The lights add up in a float target, past full light where they overlap: the colour as it would be without the things'
// shadows (the walls' are in it), the alpha how bright it is with them. It's drawn over the scene by this shader too, with an
// alpha below 0 and the map's ambient light as its colour: eased(), and as much of that as the shadows leave, all colours
// alike (LightMap::eased is its CPU twin). So a shadow is as dark as the light it takes was bright, and never coloured: a
// green light's among purple ones would be purple. Eased with them, one light's shadow would be lost in the others' light.
// (Alpha -3: the sum with its shadows, as it is. -4: a texture's light added to the sum, times the vertices' colour.)

Texture2D u_texture : register(t0, space2); // the white pixel, or the lights' sum
Texture2D u_table : register(t1, space2);   // the lights' rows
Texture2D u_atlas : register(t2, space2);   // the outlines' masks, in its alpha
SamplerState u_sampler : register(s0, space2);
SamplerState u_tableSampler : register(s1, space2);
SamplerState u_atlasSampler : register(s2, space2);

cbuffer Look : register(b0, space3)
{
    float u_softness;       // how much wider an edge gets, rays for each floor(I) behind the object
    float u_objectStrength; // how much of a light an object takes: 1, all of it
    float u_tip;            // how much of a shadow's length its far end fades over
    float u_haze;           // how much the air scatters the light, 0-1 (fog, snow; weather.hpp)
    float u_hot;            // how far past the art's own brightness the sum may go (light_mood.hpp)
    float u_deep;           // how dark the things' shadows are: what they leave, to this power (Options' Shadows)
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

#include "light_row.hlsli"

static const int kCut = 514;     // a row's first CutTexels (lightshadow::kLightTexels after the rays)
static const int kOutline = 520; // and its first outline (lightshadow::kFirstOutline)
static const float2 kAtlas = float2(2048.0, 1024.0); // ShadowOutlines::kWidth, kHeight
static const float kFlame = 3.0; // how much softer an outline's shadow gets towards its far end
// How much of the light an outline takes, at its feet and at its top: more than an object's wedge, which would
// be a black patch at that; an outline is thin enough to stay clear.
static const float kAtFeet = 1.0;
static const float kAtTop = 0.85;
// In haze: how much of a shadow the scattered light fills in, and how fast a light fades on its way, for each
// floor(I) (lightshadow::kHazeFill, kHazeFade).
static const float kHazeFill = 0.5;
static const float kHazeFade = 0.35;

// How much of the way from the ambient light to full light a sum gets before it's eased (lighting.cpp's).
static const float kEased = 0.7;

float3 eased(float3 sum, float3 ambient)
{
    const float3 room = 1.0 - ambient;
    const float3 x = (sum - ambient) / max(room, 1e-4);
    float3 most = ambient + room * (1.0 - (1.0 - kEased) * exp((kEased - max(x, kEased)) / (1.0 - kEased)));
    [branch] if (u_hot > 0.0) {
        // (Fire and white light do; magic's blue and green hardly, or grass would glow green in either.)
        const float3 light = sum - ambient;
        const float warm = saturate((light.r / max(max(light.g, light.b), 1e-4) - 0.25) * 2.0);
        const float3 left = (1.0 - kEased) * room + u_hot * (0.15 + 0.85 * warm);
        most = ambient + room * kEased + left * (1.0 - exp((kEased - max(x, kEased)) * room / left));
    }
    return float3(x.r > kEased ? most.r : sum.r, x.g > kEased ? most.g : sum.g, x.b > kEased ? most.b : sum.b);
}

// The mask round `place` (atlas pixels), `blur` to each side.
float maskAt(float2 place, float blur)
{
    static const float2 kRing[6] = {float2(1.0, 0.0), float2(0.5, 0.866), float2(-0.5, 0.866), float2(-1.0, 0.0), float2(-0.5, -0.866), float2(0.5, -0.866)};
    float sum = 2.0 * u_atlas.SampleLevel(u_atlasSampler, place / kAtlas, 0.0).a;
    for (int i = 0; i < 6; ++i) {
        sum += u_atlas.SampleLevel(u_atlasSampler, (place + kRing[i] * blur) / kAtlas, 0.0).a;
    }
    return sum / 8.0;
}

// How dark the shadows of another light, the row's, look at `q` from it: as much as it gives there, or rather more.
float darkness(int row, float2 q)
{
    const float4 light = u_table.Load(int3((int)kRays, row, 0));
    const float amount = amountAt(light.w, q);
    [branch] if (amount <= 0.0) {
        return 0.0;
    }
    const float d = length(q);
    const float without = 1.0 - min(lifted(amount, light.x) * u_table.Load(int3((int)kRays + 1, row, 0)).x, 1.0);
    return (1.0 - without * without * without) * wallLeft(row, rayAt(q, d), d);
}

// How much of the light the outlines stop at `q`: the one that stops most. The row's `thrown` first, then its `cuts`.
float outlined(int row, int thrown, int cuts, float2 q)
{
    float cover = 0.0;
    [loop] for (int n = 0; n < thrown + cuts; ++n) {
        const int at = kOutline + n * 4;
        const float4 from = u_table.Load(int3(at, row, 0));
        const float2 s = q - from.xy;
        const float along = dot(s, from.zw); // (1: as far as the feet)
        const float4 size = u_table.Load(int3(at + 1, row, 0));
        [branch] if (size.y < 0.0) {
            const float over = length(from.zw); // (floor(I) over the way to it)
            const float2 way = from.zw / over;
            const float2 place = (s - way / over) * over * size.x + way * size.y;
            const float4 sides = u_table.Load(int3(at + 2, row, 0));
            [branch] if (place.x > -sides.x - 1.0 && place.x < sides.y + 1.0 && place.y > -size.w - 1.0 && place.y < size.z + 1.0) {
                float mask = maskAt(u_table.Load(int3(at + 3, row, 0)).xy + place, 0.8) * sides.z;
                [branch] if (n >= thrown && mask > cover) {
                    const float4 cut = u_table.Load(int3(kCut + n - thrown, row, 0));
                    mask *= darkness((int)cut.w, (q - cut.xy) * cut.z);
                }
                cover = max(cover, mask);
            }
        } else if (along > 0.5) {
            const float high = size.y * (1.0 - 1.0 / along);
            const float blur = 0.4 + kFlame * max(saturate(1.0 - 1.0 / along), u_haze * 0.8);
            [branch] if (high < size.w + blur && high > -size.z - blur) {
                const float4 sides = u_table.Load(int3(at + 2, row, 0));
                const float across = dot(s, float2(-from.w, from.z)) / along * size.x;
                [branch] if (across < sides.y + blur && across > -sides.x - blur) {
                    const float4 feet = u_table.Load(int3(at + 3, row, 0));
                    const float2 place = float2(across, -high);
                    float mask = maskAt(feet.xy + place, blur);
                    [branch] if (sides.w > 0.0) {
                        mask = lerp(mask, maskAt(feet.zw + place, blur), sides.w);
                    }
                    mask *= sides.z * lerp(kAtFeet, kAtTop, saturate(high / max(size.w, 1.0)));
                    [branch] if (n >= thrown && mask > cover) {
                        const float4 cut = u_table.Load(int3(kCut + n - thrown, row, 0));
                        mask *= darkness((int)cut.w, (q - cut.xy) * cut.z);
                    }
                    cover = max(cover, mask);
                }
            }
        }
    }
    return cover;
}

// How bright a light is.
static const float3 kBright = float3(0.3, 0.59, 0.11);

float4 main(PSInput input) : SV_Target0
{
    [branch] if (input.v_color.a < 0.0) {
        const float4 lights = max(u_texture.SampleLevel(u_sampler, input.v_uv, 0.0), 0.0);
        [branch] if (input.v_color.a < -3.5) {
            const float3 light = input.v_color.rgb * lights.rgb;
            return float4(light, dot(light, kBright));
        }
        const float left = pow(clamp(lights.a / max(dot(lights.rgb, kBright), 1e-4), 1e-4, 1.0), u_deep);
        [branch] if (input.v_color.a < -2.5) {
            return float4(lights.rgb * left, 1.0);
        }
        // (-2: halved, for a blend that doubles it.)
        return float4(eased(lights.rgb, input.v_color.rgb) * left * (input.v_color.a < -1.5 ? 0.5 : 1.0), 1.0);
    }
    const float2 q = input.v_uv * 2.0 - 1.0; // offset / floor(I)
    const float row = floor(input.v_color.a);
    const float numerator = (input.v_color.a - row) * 64.0;
    float amount = amountAt(numerator, q);
    float taken = 0.0;
    [branch] if (row > 0.5 && amount > 0.0) {
        const float d = length(q);
        const float ray = rayAt(q, d);
        const float middle = floor(ray + 0.5);
        float4 t[7];
        float behind = 0.0;
        int i;
        for (i = 0; i < 7; ++i) {
            const int k = (int)(middle + float(i) - 3.0 + kRays) & 511;
            t[i] = u_table.Load(int3(k, (int)row, 0));
            behind = max(behind, d < t[i].b && d < t[i].r ? d - t[i].g : 0.0);
        }
        const float halfWidth = clamp(1.0 + behind * u_softness + u_haze, 1.0, 3.0);
        float wall = 0.0, walls = 0.0, open = 0.0, opens = 0.0;
        for (i = 0; i < 7; ++i) {
            const float off = abs(middle + float(i) - 3.0 - ray);
            const float narrow = max(0.0, 1.5 - off);
            const float wide = d < t[i].r ? max(0.0, halfWidth + 0.5 - off) : 0.0;
            wall += narrow * (d < t[i].r ? lerp(1.0, t[i].a, saturate(d * 4.0 - 0.5)) : 0.0);
            walls += narrow;
            const float tip = t[i].b < 100.0 ? saturate((t[i].b - d) / max((t[i].b - t[i].g) * u_tip, 1e-5)) : 1.0;
            open += wide * (d > t[i].g && d < t[i].b ? 1.0 - u_objectStrength * tip : 1.0);
            opens += wide;
        }
        const float3 light = u_table.Load(int3((int)kRays, (int)row, 0)).xyz;
        amount = lifted(amount, light.x) * exp(-kHazeFade * u_haze * d) * wall / walls;
        [branch] if (amount > 0.0) {
            const float share = min(opens > 0.0 ? open / opens : 1.0, 1.0 - outlined((int)row, (int)light.y, (int)light.z, q));
            taken = amount * (1.0 - share) * (1.0 - kHazeFill * u_haze);
            amount -= taken;
        }
    }
    const float4 white = u_texture.Sample(u_sampler, saturate(input.v_uv));
    const float3 colour = input.v_color.rgb * white.rgb;
    return float4(colour * (amount + taken), dot(colour, kBright) * amount);
}
