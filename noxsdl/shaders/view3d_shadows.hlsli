// The 3D view's light with Dynamic Shadows on (view3d_shadows.cpp). The map's lights come summed on a texture of the
// floor, as the 2D view adds them up, stopped by walls alone (LightMap::summed); here the sun (or moon) is added, and
// what stands in the way of it and of the nearest lamps, by the depth maps drawn from them, takes its share off. The sum
// is eased towards full light as it was without those shadows, and they take their part of the outcome
// (fx_light_shadow's way).
//
// Included by view3d_model, view3d_figure, view3d_scene and view3d_material with SHADOWS defined.
#define SHADOW_LAMPS 12 // (ShadowMaps::kLamps)

cbuffer Shadows : register(b1, space3)
{
    float4 s_eye;    // the eye: x, y, height; w: how dark the shadows are (what they leave, to this power)
    float4 s_view;   // its cosine and sine; across to clip x; depth to clip y
    float4 s_floor;  // the lights' sum: its corner on the map, 1 over its sides
    float4 s_more;   // x: up to clip y; y: how much a surface's turn to the lights shows (relief); z: how far past the art's
                     // brightness the lights may go; w: how far the view is from above
    float4 s_sunX;   // the world to the sun's map (0-1 each way) and its depth
    float4 s_sunY;
    float4 s_sunZ;
    float4 s_sunWay; // the way to it; w: 1 it shines, 2 and something's moving in its light
    float4 s_sunLit; // what it puts where it falls; w: the map's side, world units
    float4 s_sunLess; // and what's off the map's own light under the sky; w: its depth, world units
    float4 s_sunMoves; // where on its map what's moving is: left, top, right, bottom
    float4 s_ambient; // the map's own light
    float4 s_lampAt[SHADOW_LAMPS];     // where its map is drawn from; w: its strength (fx_light's numerator)
    float4 s_lampColour[SHADOW_LAMPS]; // w: its falloff with the distance squared
    float4 s_lampMap[SHADOW_LAMPS];    // x: how much its shadows count, y: which of its faces have something still, a bit each, then moving; z: its map's far
                                       // end, w: its row of the walls' table
    float4 s_lampHome[SHADOW_LAMPS];   // its place in the sum; z: how much brighter where it's weak, w: 1 over its size
    float4 s_lampSway[SHADOW_LAMPS];   // how far its flame has swayed from where its map is drawn from; z: that way's length
};

Texture2DArray s_sun : register(t4, space2);   // [what stands still, what moves]
Texture2DArray s_lamps : register(t5, space2); // [lamp, lamp + SHADOW_LAMPS]: six ways, three across
Texture2D s_open : register(t6, space2);       // the map's cells: 1 under the open sky
Texture2D s_sum : register(t7, space2);        // the lights' sum on the floor; alpha: how bright, with the shade at things' feet
Texture2D u_table : register(t8, space2);      // the lights' rows (light_row.hlsli)
Texture2D s_ways : register(t9, space2);       // where the lights come from, times how bright they are; alpha: how bright
Texture2DArray s_sunDepth : register(t10, space2);   // (s_sun and s_lamps to be read as they are)
Texture2DArray s_lampsDepth : register(t11, space2);
SamplerComparisonState s_sun_sampler : register(s4, space2);
SamplerComparisonState s_lamps_sampler : register(s5, space2);
SamplerState s_open_sampler : register(s6, space2);
SamplerState s_sum_sampler : register(s7, space2);
SamplerState s_table_sampler : register(s8, space2);
SamplerState s_ways_sampler : register(s9, space2);
SamplerState s_sunDepth_sampler : register(s10, space2);
SamplerState s_lampsDepth_sampler : register(s11, space2);

#include "light_row.hlsli"

static const float kLampNear = 5.0;             // (view3d_shadows.cpp's: change both)
static const float kLampInside = 504.0 / 512.0; // a way's quarter turn within its square
static const float2 kLampSides = float2(1152.0, 768.0);
static const float kSunSide = 2048.0;
static const float kFlameWide = 7.0;            // how wide a flame is: the further a shadow falls, the softer
static const float kSunWide = 0.035;            // the sun, for each unit
static const float3 kBrightness = float3(0.3, 0.59, 0.11);
static const float kFull = 0.7;                 // (fx_light_shadow's kEased)

static const float2 kDisc[12] = {float2(0.204, 0.0), float2(-0.261, 0.239), float2(0.040, -0.455), float2(0.328, 0.428),
                                 float2(-0.603, -0.107), float2(0.571, -0.363), float2(-0.191, 0.711), float2(-0.360, -0.704),
                                 float2(0.789, 0.289), float2(-0.822, 0.343), float2(0.389, -0.852), float2(0.332, 0.943)};

// How much of a place the map leaves lit. `wide` the blur in texels for each depth between it and what's in the way,
// worked out from `back`: a map's depth to world units is `back.x / (back.y - depth)`, or with back.y 0 `depth * back.x`.
float litShare(Texture2DArray map, SamplerComparisonState how, Texture2DArray plain, SamplerState near_, float2 at, float2 low, float2 high,
               float layer, float depth, float2 texel, float2 back, float wide)
{
    // What's in the way, on average: five fours of texels.
    float sum = 0.0, count = 0.0;
    [unroll] for (int i = 0; i < 5; ++i) {
        const float2 off = i == 0 ? float2(0.0, 0.0) : float2(i & 1 ? 2.2 : -2.2, i > 2 ? 2.2 : -2.2);
        const float4 d = plain.GatherRed(near_, float3(clamp(at + off * texel, low, high), layer));
        const float4 nearer = step(d, depth);
        sum += dot(nearer, d);
        count += dot(nearer, 1.0);
    }
    [branch] if (count < 0.5) {
        return 1.0;
    }
    [branch] if (count > 19.5) {
        return 0.0;
    }
    const float block = sum / count;
    const float there = back.y > 0.0 ? back.x / max(back.y - depth, 1e-5) : depth * back.x;
    const float before = back.y > 0.0 ? back.x / max(back.y - block, 1e-5) : block * back.x;
    // (A flame's edge widens by how much further on it falls; the sun's by the way alone.)
    const float blur = clamp(back.y > 0.0 ? wide * (there - before) / max(before * there, 1e-3) : wide * (there - before), 0.9, 4.0);
    float lit = 0.0;
    [unroll] for (int k = 0; k < 12; ++k) {
        lit += map.SampleCmpLevelZero(how, float3(clamp(at + kDisc[k] * blur * texel, low, high), layer), depth);
    }
    return lit / 12.0;
}

// Where on a lamp's map a way from it is.
struct LampPlace {
    float2 at, low, high;
    float w;    // how far along the side's own way
    float face;
};
LampPlace lampPlace(float3 v)
{
    LampPlace o;
    const float3 a = abs(v);
    float2 t;
    if (a.x >= a.y && a.x >= a.z) {
        o.w = a.x;
        t = v.yz;
        o.face = v.x > 0.0 ? 0.0 : 1.0;
    } else if (a.y >= a.z) {
        o.w = a.y;
        t = v.zx;
        o.face = v.y > 0.0 ? 2.0 : 3.0;
    } else {
        o.w = a.z;
        t = v.xy;
        o.face = v.z > 0.0 ? 4.0 : 5.0;
    }
    const float2 square = float2(fmod(o.face, 3.0), floor(o.face / 3.0));
    const float2 texel = 1.0 / kLampSides;
    o.at = (t / max(o.w, 1e-3) * kLampInside * float2(0.5, -0.5) + 0.5 + square) / float2(3.0, 2.0);
    o.low = square / float2(3.0, 2.0) + 1.5 * texel;
    o.high = (square + 1.0) / float2(3.0, 2.0) - 1.5 * texel;
    return o;
}

// How much of a flame's light gets to a place, `v` from where its map is drawn from, the flame having swayed from there.
// What's in the way `d` along of the `w` to the place then throws its shadow `w / d - 1` times the sway the other way: the
// map's looked at so far on, `d` being what's found in the way. So the maps needn't be drawn again.
float swayedShare(int i, float3 v, uint in_, float layer)
{
    static const float kNearest = 30.0, kMost = 8.0; // (what's nearer to the flame sways as if it were so far; texels)
    const float3 sway = float3(s_lampSway[i].xy, 0.0);
    const LampPlace here = lampPlace(v);
    const float most = clamp(min(here.w / kNearest - 1.0, kMost * here.w / (kLampSides.y * 0.25 * s_lampSway[i].z)), 0.0, 50.0);
    const LampPlace places[3] = {here, lampPlace(v + sway * most * 0.5), lampPlace(v + sway * most)};
    const float far = s_lampMap[i].z;
    const float2 back = float2(kLampNear * far / (far - kLampNear), far / (far - kLampNear));
    const float2 texel = 1.0 / kLampSides;
    const float depth = back.y * (1.0 - kLampNear / here.w);
    float sum = 0.0, count = 0.0;
    [unroll] for (int k = 0; k < 5; ++k) {
        const int which = k == 0 ? 1 : k == 1 || k == 4 ? 0 : 2;
        [branch] if (in_ >> (uint)places[which].face & 1u) {
            const float2 off = k == 0 ? float2(0.0, 0.0) : float2(k & 1 ? 2.2 : -2.2, k > 2 ? 2.2 : -2.2);
            const float4 d = s_lampsDepth.GatherRed(s_lampsDepth_sampler, float3(clamp(places[which].at + off * texel, places[which].low, places[which].high), layer));
            const float4 nearer = step(d, depth);
            sum += dot(nearer, d);
            count += dot(nearer, 1.0);
        }
    }
    [branch] if (count < 0.5) {
        return 1.0;
    }
    [branch] if (count > 19.5) {
        return 0.0;
    }
    const float before = back.x / max(back.y - sum / count, 1e-5);
    const LampPlace on = lampPlace(v + sway * clamp(here.w / max(before, 1.0) - 1.0, 0.0, most));
    [branch] if (!(in_ >> (uint)on.face & 1u)) {
        return 1.0;
    }
    const float blur = clamp(kFlameWide * 0.125 * kLampSides.y * (here.w - before) / max(before * here.w, 1e-3), 0.9, 4.0);
    // (Moved aside, a place on the same wall may be nearer to the flame than this one: it's not in the way.)
    const float to = back.y * (1.0 - kLampNear / max(lerp(on.w, before, 0.35), kLampNear));
    float lit = 0.0;
    [unroll] for (int j = 0; j < 12; ++j) {
        lit += s_lamps.SampleCmpLevelZero(s_lamps_sampler, float3(clamp(on.at + kDisc[j] * blur * texel, on.low, on.high), layer), to);
    }
    return lit / 12.0;
}

float lampShare(int i, float3 p)
{
    const float3 v = p - s_lampAt[i].xyz;
    [branch] if (s_lampSway[i].z > 0.01) {
        const uint both = (uint)s_lampMap[i].y;
        float left = 1.0;
        [branch] if (max(abs(v.x), max(abs(v.y), abs(v.z))) > kLampNear) {
            [branch] if (both & 63u) {
                left = swayedShare(i, v, both & 63u, float(i));
            }
            [branch] if ((both >> 6 & 63u) && left > 0.0) {
                left = min(left, swayedShare(i, v, both >> 6 & 63u, float(i + SHADOW_LAMPS)));
            }
        }
        return left;
    }
    const float3 a = abs(v);
    float w, face;
    float2 t;
    if (a.x >= a.y && a.x >= a.z) {
        w = a.x;
        t = v.yz;
        face = v.x > 0.0 ? 0.0 : 1.0;
    } else if (a.y >= a.z) {
        w = a.y;
        t = v.zx;
        face = v.y > 0.0 ? 2.0 : 3.0;
    } else {
        w = a.z;
        t = v.xy;
        face = v.z > 0.0 ? 4.0 : 5.0;
    }
    const uint in_ = (uint)s_lampMap[i].y >> (uint)face;
    [branch] if (w <= kLampNear || (in_ & 65u) == 0u) {
        return 1.0; // (nothing's in that face)
    }
    t = t / w * kLampInside * float2(0.5, -0.5) + 0.5;
    const float2 square = float2(fmod(face, 3.0), floor(face / 3.0));
    const float2 texel = 1.0 / kLampSides;
    const float2 at = (t + square) / float2(3.0, 2.0);
    const float2 low = square / float2(3.0, 2.0) + 1.5 * texel, high = (square + 1.0) / float2(3.0, 2.0) - 1.5 * texel;
    const float far = s_lampMap[i].z;
    const float depth = far / (far - kLampNear) * (1.0 - kLampNear / w);
    const float2 back = float2(kLampNear * far / (far - kLampNear), far / (far - kLampNear));
    const float wide = kFlameWide * 0.25 * kLampSides.y * 0.5; // (half a flame, across half a square at 1 unit)
    float share = 1.0;
    [branch] if (in_ & 1u) {
        share = litShare(s_lamps, s_lamps_sampler, s_lampsDepth, s_lampsDepth_sampler, at, low, high, float(i), depth, texel, back, wide);
    }
    [branch] if ((in_ & 64u) && share > 0.0) {
        share = min(share, litShare(s_lamps, s_lamps_sampler, s_lampsDepth, s_lampsDepth_sampler, at, low, high, float(i + SHADOW_LAMPS), depth, texel, back, wide));
    }
    return share;
}

float sunShare(float3 q)
{
    const float4 w = float4(q, 1.0);
    const float3 at = float3(dot(s_sunX, w), dot(s_sunY, w), dot(s_sunZ, w));
    float share = 1.0;
    if (all(at.xy > 0.002) && all(at.xy < 0.998)) {
        const float2 texel = 1.0 / kSunSide;
        const float2 back = float2(s_sunLess.w, 0.0);
        const float wide = kSunWide * kSunSide / s_sunLit.w;
        share = litShare(s_sun, s_sun_sampler, s_sunDepth, s_sunDepth_sampler, at.xy, 0.0, 1.0, 0.0, at.z, texel, back, wide);
        [branch] if (s_sunWay.w > 1.5 && share > 0.0 && all(at.xy > s_sunMoves.xy) && all(at.xy < s_sunMoves.zw)) {
            share = min(share, litShare(s_sun, s_sun_sampler, s_sunDepth, s_sunDepth_sampler, at.xy, 0.0, 1.0, 1.0, at.z, texel, back, wide));
        }
    }
    return share;
}

// The sum as it's shown (fx_light_shadow's eased).
float3 easedSum(float3 sum, float3 ambient)
{
    const float3 room = 1.0 - ambient;
    const float3 x = (sum - ambient) / max(room, 1e-4);
    const float3 over = max(x, kFull);
    float3 most = ambient + room * (1.0 - (1.0 - kFull) * exp((kFull - over) / (1.0 - kFull)));
    [branch] if (s_more.z > 0.0) {
        const float3 light = sum - ambient;
        const float warm = saturate((light.r / max(max(light.g, light.b), 1e-4) - 0.25) * 2.0);
        const float3 left = (1.0 - kFull) * room + s_more.z * (0.15 + 0.85 * warm);
        most = ambient + room * kFull + left * (1.0 - exp((kFull - over) * room / left));
    }
    return float3(x.r > kFull ? most.r : sum.r, x.g > kFull ? most.g : sum.g, x.b > kFull ? most.b : sum.b);
}

float4 sumAt(float2 at)
{
    return max(s_sum.SampleLevel(s_sum_sampler, (at - s_floor.xy) * s_floor.zw, 0.0), 0.0);
}

// The light at `p`, the lights' sum there (`at` on the map) being `there`. `before`: what it is of that alone, with the
// shade in its alpha.
// `kind`: 1 a surface with its normal; 2 a picture standing at `p`, lit alike all over; 3 the floor (nothing's
// shadowed by it: exact at the foot of things); 4 leaves, cloth and people, lit from either side.
float3 shadowed(float3 p, float3 n, float kind, float2 at, out float3 before)
{
    const float4 there = sumAt(at);
    const bool faces = kind < 1.5;
    const float bright = dot(there.rgb, kBrightness);
    float whole = max(kind > 2.5 && kind < 3.5 ? there.a : bright, 1e-3);
    const float had = pow(clamp(whole / max(bright, 1e-3), 1e-4, 1.0), s_eye.w);
    before = min(easedSum(there.rgb, s_ambient.rgb), 1.0) * had;
    float3 sum = there.rgb;
    float lost = 0.0;
    float least = min(whole, dot(s_ambient.rgb, kBrightness));
    float3 ambient = s_ambient.rgb;
    [branch] if (s_sunWay.w > 0.5) {
        const float open = s_open.SampleLevel(s_open_sampler, (p.xy + (faces ? n.xy * 8.13 : 0.0)) / 5888.0, 0.0).r;
        [branch] if (open > 0.004) {
            const float3 more = (s_sunLit.rgb - s_sunLess.rgb) * open;
            sum += more;
            ambient += more;
            whole += dot(more, kBrightness);
            least = max(least - dot(s_sunLess.rgb, kBrightness) * open, 0.0);
            const float turned = faces ? saturate(dot(n, s_sunWay.xyz) * 2.5 + 1.0) : 1.0;
            float share = 0.0;
            [branch] if (turned > 0.0) {
                share = sunShare(p + (faces ? n * 2.8 : kind < 2.5 ? s_sunWay.xyz * 16.0 : kind > 3.5 ? s_sunWay.xyz * 2.0 : 0.0));
            }
            lost += dot(s_sunLit.rgb, kBrightness) * open * (1.0 - share * turned);
        }
    }
    [loop] for (int i = 0; i < SHADOW_LAMPS; ++i) {
        const float2 off = at - s_lampHome[i].xy;
        const float over = s_lampAt[i].w / (1.0 + s_lampColour[i].w * dot(off, off)) - 4.0;
        [branch] if (s_lampMap[i].x <= 0.0 || over <= 0.05) {
            continue;
        }
        // (Too small a part of the light there to see a shadow in it: it goes without.)
        const float gives = dot(s_lampColour[i].rgb, kBrightness) * lifted(over / 32.0, s_lampHome[i].z) * s_lampMap[i].x;
        const float shows = saturate(gives / (0.05 * whole) - 1.0);
        [branch] if (shows <= 0.0) {
            continue;
        }
        // (As much of it as the sum has.)
        const float2 q = off * s_lampHome[i].w;
        const float d = length(q);
        const float open = wallLeft((int)s_lampMap[i].w, rayAt(q, d), d);
        [branch] if (open <= 0.0) {
            continue;
        }
        const float3 to = s_lampAt[i].xyz - p;
        const float distance = max(length(to), 1.0);
        const float3 way = to / distance;
        const float turned = faces ? saturate(dot(n, way) * 1.5 + 1.0) : 1.0;
        float share = 0.0;
        [branch] if (turned > 0.0) {
            // (Towards the light as well: the relief of a wall's stones throws nothing on itself.)
            share = lampShare(i, p + (faces ? n * (2.0 + 0.02 * distance) + way * min(6.0, distance * 0.2)
                                      : kind < 2.5 ? way * min(16.0, distance * 0.7) + float3(0.0, 0.0, 6.0)
                                      : kind > 3.5 ? way * 2.0 : 0.0));
        }
        lost += gives * shows * open * (1.0 - share * turned);
    }
    const float left = max(whole - lost, least) / max(whole, 1e-3);
    float3 lit = min(easedSum(sum, min(ambient, 1.0)), 1.0) * (had * pow(clamp(left, 1e-4, 1.0), s_eye.w));
    [branch] if (s_more.y > 0.0 && (faces || kind > 3.5)) {
        // Which way it faces, of all the lights there. (One lit from behind stays easy to see.)
        const float4 from = s_ways.SampleLevel(s_ways_sampler, (at - s_floor.xy) * s_floor.zw, 0.0);
        const float part = from.w / max(from.w + dot(s_ambient.rgb, kBrightness), 0.03);
        float factor = 1.0 + s_more.y * part * (dot(n, from.xyz) / max(from.w, 1e-4) - 0.3);
        // A pool on the walls round the flames' height.
        const float high = (p.z - 45.0) / 45.0;
        factor *= 1.0 + s_more.y * part * (1.0 - abs(n.z)) * (faces ? 0.18 - 0.4 * min(high * high, 1.2) : 0.0);
        lit *= clamp(factor, faces ? 0.55 : 0.78, 1.5);
    }
    // (From above a thing's top gets as much of the lamps as its picture does in the 2D view.)
    lit *= 1.0 - 0.16 * s_more.w * (faces ? saturate(n.z) : 0.0);
    return lit;
}

// The same past the near world, where neither the sum nor the shadows reach: `light` the map's own there (view3d_farlight.hpp),
// the sun with it, as each surface is turned to it.
float3 farLit(float2 at, float3 n, float kind, float3 light)
{
    float3 sum = light, ambient = s_ambient.rgb;
    float lost = 0.0;
    float least = dot(ambient, kBrightness);
    [branch] if (s_sunWay.w > 0.5) {
        const float open = s_open.SampleLevel(s_open_sampler, (at + (kind < 1.5 ? n.xy * 8.13 : 0.0)) / 5888.0, 0.0).r;
        const float3 more = (s_sunLit.rgb - s_sunLess.rgb) * open;
        sum += more;
        ambient += more;
        least = max(least - dot(s_sunLess.rgb, kBrightness) * open, 0.0);
        lost = kind < 1.5 ? dot(s_sunLit.rgb, kBrightness) * open * (1.0 - saturate(dot(n, s_sunWay.xyz) * 2.5 + 1.0)) : 0.0;
    }
    const float whole = max(dot(sum, kBrightness), 1e-3);
    return min(easedSum(sum, min(ambient, 1.0)), 1.0) * pow(clamp(max(whole - lost, min(least, whole)) / whole, 1e-4, 1.0), s_eye.w);
}

// Where a point of the view is in the world, from its place in clip space (View3D::drawDepth's).
float3 worldOf(float4 clip)
{
    const float across = clip.x / s_view.z;
    const float up = (clip.y - clip.w * s_view.w) / s_more.x;
    return float3(s_eye.x + clip.w * s_view.x - across * s_view.y, s_eye.y + clip.w * s_view.y + across * s_view.x, s_eye.z + up);
}

// The colour of a picture, or of the floor, lit already (faded by the fog), with the shadows.
float3 reshaded(float3 c, float4 clip, float4 foot)
{
    const float3 p = worldOf(clip);
    const float3 across = ddx(p), down = ddy(p);
    if (foot.w < 0.5) {
        return c;
    }
    float3 n = cross(across, down);
    n = dot(n, n) > 1e-12 ? normalize(n) : float3(0.0, 0.0, 1.0);
    if (dot(n, s_eye.xyz - p) < 0.0) {
        n = -n;
    }
    const float3 at = foot.w > 1.5 && foot.w < 2.5 ? foot.xyz : p;
    float3 before;
    const float3 lit = shadowed(at, n, foot.w, at.xy + (foot.w < 1.5 ? n.xy * 8.13 : 0.0), before);
    return c * (lit / max(before, 1.0 / 255.0));
}
