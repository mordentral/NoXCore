// Dynamic shadows' relief (relief.cpp): how much brighter or darker than the one light it was drawn in each pixel of a
// picture is, by which way the thing's surface faces there and where the light comes from. Half of it, for a blend that
// doubles it.
//   v_color  rg: twice the picture's size (texels), and kOff, and where the pixel is in the picture, 0-1
//            b: how high it is over the line on the floor the thing stands on, world units
//            a: twice what it's of (Relief::Kind; 8 more: a piece of something; and 16 times the cell across a wall's is
//            in, or how bright the one light is; 4096 more: it's coloured as it's drawn), and kOff, and its alpha

Texture2D u_texture : register(t0, space2); // the picture
Texture2D u_light : register(t1, space2);   // light_way's three
Texture2D u_across : register(t2, space2);
Texture2D u_down : register(t3, space2);
Texture2D u_bounce : register(t4, space2);  // the light bounced off the floor (bounce.frag.hlsl's)
Texture2D u_who : register(t5, space2);     // which thing is where (relief_who's)
SamplerState u_sampler : register(s0, space2);
SamplerState u_lightSampler : register(s1, space2);
SamplerState u_acrossSampler : register(s2, space2);
SamplerState u_downSampler : register(s3, space2);
SamplerState u_bounceSampler : register(s4, space2);
SamplerState u_whoSampler : register(s5, space2);

cbuffer Relief : register(b0, space3)
{
    float4 u_view;     // the world's place and size the light covers
    float4 u_ambient;  // the map's own light; w, the zoom
    float4 u_strength; // of what stands, walls, the floor, what lies on it
    float4 u_given;    // the world's place and size the bounced light covers; size 0: there's none
    float4 u_more;     // x: how much a light on the floor (lava) lights a wall's foot more than its top
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
    float4 v_position : SV_Position;
};

static const float kLeast = 0.45;  // the darkest and the brightest a pixel gets, of what it was
static const float kMost = 1.7;
static const float kColour = 0.75; // how much of the light's own colour a slope shows
static const float kRounded = 0.72; // how much of what's rounded faces the way the whole does, on average
static const float kOurSide = 0.7; // how much brighter what stands is for a light on the side of it we see
                                   // (none darker for one behind it: it'd be hard to see)
static const float kGiven = 0.5;   // how much light things and walls get off the floor, and how much of its colour
static const float kGivenColour = 0.5;

#include "relief_shape.hlsli"

float4 main(PSInput input) : SV_Target0
{
    const Shape shape = shapeOf(input);
    [branch] if (shape.cover < 0.004) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    [branch] if (shape.kind == 0 || shape.kind == 7) {
        return float4(0.5, 0.5, 0.5, shape.cover);
    }
    const int what = shape.what;
    const int kind = shape.kind;
    const bool wall = shape.wall;
    const float cover = shape.cover;
    const float3 faces = shape.faces;
    const float3 turned = shape.turned;
    const float strength = wall ? u_strength.y : kind == 1 ? u_strength.x : kind == 3 ? u_strength.z : u_strength.w;
    // (Of what's rounded, how it does on average: less than its front does all over, or a thing lit from our side would be
    // darker for it and one lit from behind brighter.)
    const float3 more = turned - faces * (kind <= 2 ? kRounded : 1.0);
    // The light where it stands.
    const float2 world = u_view.xy + input.v_position.xy / u_ambient.w;
    const float high = kind == 1 || wall ? max(input.v_color.b, 0.0) : 0.0;
    float2 base = world + float2(0.0, high);
    if (wall) {
        // (A little out from it, on the side we see.)
        base += faces.xy * kOut;
    }
    const float2 where = (base - u_view.xy) / u_view.zw;
    float4 light = u_light.SampleLevel(u_lightSampler, where, 0.0);
    float3 lx = u_across.SampleLevel(u_acrossSampler, where, 0.0).rgb;
    float3 ly = u_down.SampleLevel(u_downSampler, where, 0.0).rgb;
    if (kind == 1 || kind == 2) {
        // (What's in something's shadow gets less than the light there is.)
        const float gets = saturate((float((what >> 4) & 255) / 255.0 - dot(u_ambient.rgb, kBright)) / max(dot(shown(light.rgb) - u_ambient.rgb, kBright), 0.03));
        light *= gets;
        lx *= gets;
        ly *= gets;
    }
    // (Up there it comes less from above, and past the flames' height from below.)
    const float steep = light.a / max(dot(light.rgb, kBright), 1e-4);
    const float3 lz = light.rgb * steep * max(1.0 - high / kFlame, -0.6);
    const float3 gain = lx * more.x + ly * more.y + lz * more.z + (kind == 1 ? kOurSide * max(ly, 0.0) : 0.0);
    // (The map's own light comes from all round, a little more of it from above.)
    const float3 own = u_ambient.rgb * more.z * 0.25;
    float3 factor = 1.0 + strength * (gain + own) / max(u_ambient.rgb + light.rgb, 0.03);
    [branch] if (wall) {
        // The piece has the light at its middle all over: along it, what's there; and up and down, a pool round the flames.
        const float middle = (float((what >> 4) & 255) + 0.5) * kCell;
        const float lean = kind == 4 ? -1.0 : kind == 5 ? 1.0 : 0.0;
        const float2 there = where + float2(middle - world.x, lean * (middle - world.x)) / u_view.zw;
        const float3 middles = shown(u_light.SampleLevel(u_lightSampler, there, 0.0).rgb);
        factor *= clamp(max(shown(light.rgb), 1e-3) / max(middles, 1e-3), 0.5, 1.6);
        const float off = (high - kFlame) / kFlame;
        const float3 share = light.rgb / max(u_ambient.rgb + light.rgb, 0.03);
        factor *= 1.0 + share * steep * (0.3 - 0.55 * min(off * off, 1.5));
        factor *= 1.0 + u_more.x * share * saturate(1.0 - steep * 2.5) * (1.1 * exp(-max(high, 0.0) / 26.0) - 0.45);
    }
    [branch] if (u_given.z > 0.0 && kind != 3) {
        // The floor has had its own. It comes from below: the most of it low down.
        const float3 given = u_bounce.SampleLevel(u_bounceSampler, (base - u_given.xy) / u_given.zw, 0.0).rgb;
        const float one = wall ? dot(shown(light.rgb), kBright) : float((what >> 4) & 255) / 255.0;
        factor += lerp(dot(given, kBright), given, kGivenColour) * kGiven * saturate(1.15 - high / 110.0) / max(one, 0.05);
    }
    // (Its colours stay near the picture's own, and it nears the brightest slowly, or wood by a fire is orange.)
    factor = lerp(dot(factor, kBright), factor, kColour);
    const float room = kMost - 1.0;
    factor = min(factor, 1.0) + room * (1.0 - exp(-max(factor - 1.0, 0.0) / room));
    return float4(clamp(factor, kLeast, kMost) * 0.5, cover);
}
