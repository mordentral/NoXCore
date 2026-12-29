// The weather's haze in the 3D view (view3d_fog.cpp): fog, and what snow and rain show of the lights. haze.frag's over
// the 2D view, but in the room: along each way one looks, from the eye to what stands there by the world's own depth, so
// it's the thicker the further one sees, lies low, and meets walls, floor and figures softly. Its banks are those of the
// 2D view, on the same ground. And the dust the wind drives over the ground (weather.frag's sheets).
#define NOISE_OF_WORLD
#include "noise_common.hlsli"

cbuffer Params : register(b0, space3)
{
    float4 u_eye;     // the eye: x, y, height; w: how thick it is on the ground, for each unit of the way
    float4 u_view;    // its cosine and sine; across to clip x; depth to clip y
    float4 u_clip;    // up to clip y; depth to clip z: times, plus; w: 1 fog, which hides what's far; 0: it only shines
    float4 u_colour;  // its own; w: how patchy it is
    float4 u_shows;   // how much it shows of the ambient light, and of the lights; how far it has drifted
    float4 u_ambient; // w: 1 there's a texture of the lights
    float4 u_floor;   // that one's corner on the map, 1 over its sides
    float4 u_far;     // what the distance fades to; w: how high up it thins out to a third
    float4 u_dust;    // the dust's colour; w: how much of it
    float4 u_wind;    // the way it goes; seconds
};

Texture2D u_world : register(t0, space2);
Texture2D u_light : register(t1, space2); // the lights on the floor
SamplerState u_world_sampler : register(s0, space2);
SamplerState u_light_sampler : register(s1, space2);

struct PSInput {
    float2 at : TEXCOORD0;
    float4 pos : SV_Position;
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // (none: only what it hides of the others')
};

// haze.frag's, without its finest wisps.
float banks(float2 world)
{
    float sum = 0.0, share = 0.5;
    float2 p = world / 340.0, d = u_shows.zw / 340.0;
    [unroll] for (int i = 0; i < 3; ++i) {
        sum += share * noise(p - d + float(i) * 17.3);
        share *= 0.5;
        p = float2(0.8 * p.x - 0.6 * p.y, 0.6 * p.x + 0.8 * p.y) * 2.03;
        d = float2(0.8 * d.x - 0.6 * d.y, 0.6 * d.x + 0.8 * d.y) * 2.03 * 1.15;
    }
    return sum / 0.875;
}

// The lights round a place, softened as the haze scatters them.
float3 lightAt(float2 world)
{
    const float2 at = (world - u_floor.xy) * u_floor.zw;
    const float2 edge = smoothstep(0.0, 0.06, min(at, 1.0 - at));
    const float inside = edge.x * edge.y * u_ambient.w;
    [branch] if (inside <= 0.0) {
        return u_ambient.rgb;
    }
    const float2 off = 26.0 * u_floor.zw;
    float3 sum = 2.0 * u_light.SampleLevel(u_light_sampler, at, 0.0).rgb;
    sum += u_light.SampleLevel(u_light_sampler, at + off * float2(1.0, 0.4), 0.0).rgb;
    sum += u_light.SampleLevel(u_light_sampler, at + off * float2(-0.4, 1.0), 0.0).rgb;
    sum += u_light.SampleLevel(u_light_sampler, at + off * float2(-1.0, -0.4), 0.0).rgb;
    sum += u_light.SampleLevel(u_light_sampler, at + off * float2(0.4, -1.0), 0.0).rgb;
    // (Eased towards full light, as over the floor.)
    const float3 more = max(sum / 6.0 - u_ambient.rgb, 0.0), room = max(1.0 - u_ambient.rgb, 1e-3);
    return u_ambient.rgb + room * (1.0 - exp(-more / room)) * inside;
}

// weather.frag's: streaks of it along the wind, faint and coming in waves.
float sheets(float2 world, float2 fall, float t)
{
    const float2 side = float2(fall.y, -fall.x);
    float a = 0.0;
    [unroll] for (int k = 0; k < 2; ++k) {
        const float scale = k == 0 ? 1.0 : 1.7;
        const float speed = k == 0 ? 3.2 : 4.6;
        const float2 p = float2(dot(world, side) * 22.0 * scale, dot(world, fall) * 3.2 * scale - t * speed * 3.0);
        const float n = noise(p) * 0.65 + noise(p * float2(2.03, 1.97) + 17.0) * 0.35;
        a += smoothstep(0.66, 0.97, n) * (0.45 + 0.55 * noise(world * 1.3 + float2(t * 0.11, -t * 0.07) + k * 9.0)) * (k == 0 ? 0.65 : 0.35);
    }
    return a;
}

PSOutput main(PSInput input)
{
    // The way of this pixel, for each unit ahead.
    const float right = input.at.x / u_view.z, up = (input.at.y - u_view.w) / u_clip.x;
    const float3 way = float3(u_view.x - right * u_view.y, u_view.y + right * u_view.x, up);
    const float long_ = length(way);
    const float3 dir = way / long_;
    const float world = u_clip.z / (u_world.Load(int3(int2(input.pos.xy), 0)).r - u_clip.y) * long_;

    float3 shines = 0.0; // what comes to the eye of it,
    float left = 1.0;    // and what of the world does
    [branch] if (u_eye.w > 0.0) {
        // From where the way comes down into it (the eye may be far over it) to what's there.
        const float top = 4.5 * u_far.w;
        const float from = u_eye.z > top ? (dir.z < -1e-4 ? (top - u_eye.z) / dir.z : 1e6) : 0.0;
        const float to = min(world, from + 3000.0);
        // Pieces of the way, longer and longer: each always the same one, whatever ends the last of them, or the banks
        // would jump where one thing stands before another.
        static const float kEnds[11] = {0.0, 40.0, 90.0, 155.0, 240.0, 350.0, 500.0, 710.0, 1020.0, 1600.0, 3000.0};
        [loop] for (int i = 0; i < 10; ++i) {
            const float a = from + kEnds[i], b = min(from + kEnds[i + 1], to);
            [branch] if (b <= a || left < 0.01) {
                break;
            }
            const float3 mid = u_eye.xyz + dir * ((a + b) * 0.5);
            // (How much there is over the piece: it thins out evenly upwards.)
            const float low = exp(-max(u_eye.z + dir.z * a, 0.0) / u_far.w), high = exp(-max(u_eye.z + dir.z * b, 0.0) / u_far.w);
            const float middle = exp(-max(mid.z, 0.0) / u_far.w);
            const float bank = lerp(1.0, 0.35 + 1.3 * smoothstep(0.28, 0.72, banks(mid.xy)), u_colour.w);
            const float kept = exp(-u_eye.w * bank * (b - a) * (low + 4.0 * middle + high) / 6.0);
            // Lit as haze.frag has it. (The lamps' light is on the ground and as high as they hang.)
            const float3 light = lightAt(mid.xy);
            const float3 more = max(light - u_ambient.rgb, 0.0) * (1.0 - smoothstep(70.0, 190.0, mid.z));
            const float most = max(more.r, max(more.g, more.b));
            const float3 all_ = u_ambient.rgb + more;
            const float3 tint = lerp(all_ / max(max(all_.r, max(all_.g, all_.b)), 1e-4), more / max(most, 1e-4), 0.3);
            const float3 even = lerp(u_ambient.rgb, dot(u_ambient.rgb, float3(0.3, 0.59, 0.11)), 0.5);
            float3 c = u_colour.rgb * (even * u_shows.x + tint * most * u_shows.y);
            // (Fog goes over into the sky's own grey with the distance: no line where the ground ends.)
            c = lerp(c, u_far.rgb, u_clip.w * smoothstep(350.0, 1500.0, (a + b) * 0.5 - from));
            shines += min(c, 1.0) * left * (1.0 - kept);
            left *= kept;
        }
    }
    // Near by it's laid over the world as over the 2D view, which it only lightens; what's far goes out in it.
    const float thick = 1.0 - left;
    float hides = lerp(max(shines.r, max(shines.g, shines.b)), thick, u_clip.w * smoothstep(0.5, 0.95, thick));

    [branch] if (u_dust.w > 0.0) {
        const float3 there = u_eye.xyz + dir * world;
        const float low = (1.0 - smoothstep(3.0, 26.0, there.z)) * (1.0 - smoothstep(450.0, 900.0, world));
        [branch] if (low > 0.0) {
            const float a = sheets(there.xy / 256.0, u_wind.xy, u_wind.z) * u_dust.w * low * left;
            shines += u_dust.rgb * a;
            hides += (1.0 - hides) * a;
        }
    }
    if (hides <= 0.002) {
        discard;
    }
    shines += (hash(input.pos.xy) - 0.5) / 255.0 * saturate(hides * 8.0); // (or its slow slopes would show as bands)
    PSOutput o;
    o.colour = float4(max(shines, 0.0), hides);
    o.glow = float4(0.0, 0.0, 0.0, hides);
    return o;
}
