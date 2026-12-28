// Dynamic shadows' coloured light, and lava's and molten rock's glow (relief.cpp draws them): light to be added over the scene, which is
// drawn by multiplying each picture with the light on it. That alone can't show some of what light does:
//
//   tint   brown wood hardly has any blue to give back: in blue light it only gets dark. Real things give back a little of
//          every colour. So where the light is coloured, a picture's colours it has little of are filled in, up to its grey.
//   glow   lava, and the molten rock in walls, have a light of their own: they show their colours in the dark too.
//
// The corners are relief.frag.hlsl's. Black where there's nothing to add, and solid: what's drawn later hides what's behind it.

Texture2D u_texture : register(t0, space2); // the picture
Texture2D u_light : register(t1, space2);   // light_way's: how much there is, that times its way across and its way down
Texture2D u_across : register(t2, space2);
Texture2D u_down : register(t3, space2);
Texture2D u_lava : register(t4, space2);    // where the floor is lava
Texture2D u_who : register(t5, space2);
Texture2D u_sum : register(t6, space2);     // the lights' sum over the floor (fx_light_shadow.frag.hlsl), with how bright it is in the things' shadows
Texture2D u_dyed : register(t7, space2);    // the pictures that are coloured as they're drawn: on their page they're grey
SamplerState u_sampler : register(s0, space2);
SamplerState u_lightSampler : register(s1, space2);
SamplerState u_acrossSampler : register(s2, space2);
SamplerState u_downSampler : register(s3, space2);
SamplerState u_lavaSampler : register(s4, space2);
SamplerState u_whoSampler : register(s5, space2);
SamplerState u_sumSampler : register(s6, space2);
SamplerState u_dyedSampler : register(s7, space2);

cbuffer Shine : register(b0, space3)
{
    float4 u_view;    // the world's place and size the light covers
    float4 u_ambient; // the map's own light; w, the zoom
    float4 u_how;     // x: how strong tint is; y: how much of their own light lava and the embers in walls have
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
    float4 v_position : SV_Position;
};

#include "relief_shape.hlsli"

float4 main(PSInput input) : SV_Target0
{
    const Shape shape = shapeOf(input);
    const bool hangs = shape.kind == 7;
    [branch] if (shape.cover < 0.004 || shape.kind == 0) {
        return float4(0.0, 0.0, 0.0, shape.cover);
    }
    const float2 world = u_view.xy + input.v_position.xy / u_ambient.w;
    const float high = shape.kind == 1 || shape.wall || hangs ? max(input.v_color.b, 0.0) : 0.0;
    float2 base = world + float2(0.0, high);
    if (shape.wall || hangs) {
        base += shape.faces.xy * kOut;
    }
    const float2 where = (base - u_view.xy) / u_view.zw;
    const float4 light = u_light.SampleLevel(u_lightSampler, where, 0.0);
    const float3 lx = u_across.SampleLevel(u_acrossSampler, where, 0.0).rgb;
    const float3 ly = u_down.SampleLevel(u_downSampler, where, 0.0).rgb;
    const float own = dot(u_ambient.rgb, kBright);
    // What the lights put here, as it's shown; a thing in something's shadow gets less.
    float3 falls = max(shown(light.rgb) - u_ambient.rgb, 0.0);
    if (shape.kind <= 2 || hangs) {
        falls *= saturate((float((shape.what >> 4) & 255) / 255.0 - own) / max(dot(falls, kBright), 0.03));
    }
    float lava = 0.0;
    float beside = 0.0; // whether there's lava within half a tile
    [branch] if (shape.kind == 3) {
        lava = u_lava.SampleLevel(u_lavaSampler, where, 0.0).r;
        [branch] if (u_how.y > 0.0) {
            const float2 half_ = 23.0 / u_view.zw;
            beside = max(max(u_lava.SampleLevel(u_lavaSampler, where + float2(half_.x, 0.0), 0.0).r, u_lava.SampleLevel(u_lavaSampler, where - float2(half_.x, 0.0), 0.0).r),
                         max(u_lava.SampleLevel(u_lavaSampler, where + float2(0.0, half_.y), 0.0).r, u_lava.SampleLevel(u_lavaSampler, where - float2(0.0, half_.y), 0.0).r));
        }
        // (A shadow stays dark, and has no colour of its own.)
        const float4 sum = u_sum.Load(int3((int2)input.v_position.xy, 0));
        falls *= saturate((sum.a - own) / max(dot(sum.rgb, kBright) - own, 0.02));
    }
    const float steep = light.a / max(dot(light.rgb, kBright), 1e-4);
    const float3 lz = light.rgb * steep * max(1.0 - high / kFlame, -0.6);
    float4 art = at(shape.place);
    [branch] if (shape.kind != 3 && !shape.wall && (shape.what & 4096) != 0) {
        const float4 dyed = u_dyed.Load(int3((int2)input.v_position.xy, 0));
        art = float4(dyed.rgb / max(dyed.a, 0.02), 1.0);
    }
    const float grey = dot(art.rgb, kBright);
    float3 more = 0.0;
    // (Molten rock, orange and bright: it has a light of its own, and any other's colour only takes from it.)
    // (Lava's edge lies on the tiles beside it too: there it's told by having next to no blue, for how red it is.)
    const float glowing = smoothstep(0.35, 0.55, art.r) * smoothstep(3.0, 4.5, art.r / (art.b + 0.02));
    const float molten = shape.kind == 3 ? max(lava, glowing * beside) : glowing * smoothstep(1.6, 2.4, art.r / (art.g + 0.02));
    [branch] if (u_how.y > 0.0 && shape.kind == 3) {
        // (Lava shows its own colours in any light: maps have red ones over it, which left it flat red.)
        more += art.rgb * molten * (1.0 - min(shown(light.rgb), 1.0)) * u_how.y * 0.8;
    }
    [branch] if (u_how.y > 0.0 && shape.wall && (shape.what & 8) != 0) {
        // (Molten rock: orange, much redder than it's green. It's drawn as dark as the wall it's in.)
        const float ember = smoothstep(0.22, 0.5, art.r) * smoothstep(1.7, 2.6, art.r / (art.g + 0.02));
        more += art.rgb * float3(1.0, 1.25, 1.0) * ember * (1.0 - min(shown(light.rgb), 1.0)) * u_how.y;
    }
    [branch] if (u_how.x > 0.0 && molten < 1.0) {
        // (Only what's coloured of the light: what's as much of all three is white, which shows a thing in its own colours. Nor do
        // lamps and fire count: by them all is warm already, and what's red would turn pink.)
        // (And exactly none where only such lights are, white ones among them: that's left out. LightMap::colouredIn has the same bound.)
        const float hi = max(max(falls.r, falls.g), max(falls.b, 1e-4));
        const float cold = max(light.b - light.g, light.g - light.r) / max(max(light.r, light.g), max(light.b, 1e-4));
        const float3 colour = (falls - min(min(falls.r, falls.g), falls.b)) * saturate(1.0 - 2.5 * (falls.r - falls.b) / hi) * saturate(5.0 * (cold - 0.04));
        const float3 turned = shape.turned - shape.faces;
        const float3 gain = (lx * turned.x + ly * turned.y + lz * turned.z) / max(light.rgb + u_ambient.rgb, 0.03);
        // (Never past that grey: more would turn green light's green to blue. A thing's is a little brighter than the floor's.)
        const float fills = shape.kind == 3 ? grey : lerp(grey, max(max(art.r, art.g), art.b), 0.5);
        more += max(fills - art.rgb, 0.0) * colour * clamp(1.0 + 1.3 * gain, 0.35, 1.7) * (1.0 - molten) * (shape.kind == 3 ? 1.0 : 1.3) * u_how.x;
    }
    return float4(more, shape.cover);
}
