#include "view3d_fire_common.hlsli"

cbuffer Params : register(b0, space1)
{
    float4 u_eye;  // the eye: x, y, height; w: the clock, seconds
    float4 u_view; // its cosine and sine; across to clip x; depth to clip y
    float4 u_clip; // up to clip y; depth to clip z: times, plus; w: the fog's end
    float4 u_more; // x: the fog's length; y: the most particles a flame of this draw has; z: how much of it the fog hides, for each unit of the way
};

struct VSInput {
    float4 place : TEXCOORD0; // the foot: x, y, height; w: its width
    float4 size : TEXCOORD1;  // its height, its own number (0-1), how it stirs just now, its particles
    float4 core : TEXCOORD2;  // w: 1 it smokes
    float4 body : TEXCOORD3;  // w: 1 sparks fly off it
    float4 tip : TEXCOORD4;   // w: 1 a thin flame, that can be seen through
    uint id : SV_VertexID;
};

static const float kSparks = 4.0, kSmoke = 7.0;
static const float kTau = 6.2831853;

float4 hash4(float2 p)
{
    float4 q = frac(p.xyxy * float4(0.1031, 0.1030, 0.0973, 0.1099));
    q += dot(q, q.wzxy + 33.33);
    return frac((q.xxyz + q.yzzw) * q.zywx);
}

// Turning `times` a second (made a whole number a round), from `from`.
float turning(float times, float from)
{
    return sin(kTau * (frac(u_eye.w * round(times * kRound) / kRound) + from));
}

VSOutput main(VSInput input)
{
    VSOutput o;
    const float index = floor(input.id / 6);
    const uint corner = input.id % 6;
    const float2 at = float2(corner == 1 || corner == 2 || corner == 4 ? 1.0 : -1.0, corner == 0 || corner == 1 || corner == 3 ? 1.0 : -1.0);
    const float wide = input.place.w, high = input.size.x, own = input.size.y * 977.0, stir = input.size.z;
    // The flame's, then its sparks and its smoke (only of a draw with them all).
    const float flames = u_more.y - kSparks - kSmoke;
    const float kind = index < flames || flames < 1.0 ? 0.0 : index < flames + kSparks ? 1.0 : 2.0;
    const float count = input.size.w;
    float there = kind < 0.5 ? saturate(count - index) : kind < 1.5 ? input.body.w : input.core.w;

    // Its lives: how long one is, which it's in, and how far on.
    const float4 h = hash4(float2(index + 1.0, own));
    const float life = kind < 0.5 ? lerp(0.5, 1.05, saturate(high / 60.0)) * (0.8 + 0.4 * h.x) : kind < 1.5 ? 1.0 + 0.9 * h.x : 2.6 + h.x;
    const float lives = max(round(kRound / life), 1.0);
    const float gone = u_eye.w * lives / kRound + h.y * 7.0;
    const float p = frac(gone);
    const float4 r = hash4(float2(index * 1.7 + 11.0, own + fmod(floor(gone), lives) * 3.1));

    const float wild = saturate((high - 4.0) / 6.0);
    const float turn = r.x * kTau;
    const float2 from = float2(cos(turn), sin(turn)) * sqrt(r.y) * wide * lerp(0.1, 0.34, wild);
    float3 off;
    float2 radius;
    float shown;
    o.core.rgb = input.core.rgb;
    o.body.rgb = input.body.rgb;
    o.tip.rgb = input.tip.rgb;
    if (kind < 0.5) {
        const float reach = high * lerp(1.0, 1.3, wild) * (0.55 + 0.45 * r.z * r.z) * stir;
        const float full = wide * (0.29 + 0.1 * r.w) * lerp(1.0, 0.45, p) * smoothstep(-0.2, 0.1, p) * pow(max(24.0 / max(count, 1.0), 1.0), 0.28);
        radius = full * float2(1.0, 1.9);
        off.z = radius.y * 0.7 + max(reach - radius.y, 0.0) * pow(p, 0.85);
        off.xy = from * (1.0 - 0.7 * p);
        const float sway = wide * lerp(0.04, 0.22, wild) * p;
        off.x += sway * turning(1.1, h.z + off.z / high * 0.6 + own * 0.013);
        off.y += sway * turning(0.9, h.w + off.z / high * 0.6 + own * 0.021);
        shown = smoothstep(0.0, 0.12, p) * (1.0 - smoothstep(0.45, 1.0, p));
    } else if (kind < 1.5) {
        off.z = high * (0.5 + p * (0.5 + 0.5 * r.z));
        off.xy = from * 0.6 + wide * 0.35 * p * float2(turning(0.7, r.z), turning(0.8, r.w));
        radius = lerp(0.8, 0.35, p) * (0.6 + 0.6 * r.w) * saturate(high / 30.0);
        shown = smoothstep(0.0, 0.1, p) * (1.0 - p) * step(r.w, 0.75);
        o.core.rgb = lerp(input.body.rgb, input.tip.rgb, p);
        o.body.rgb = input.tip.rgb;
    } else {
        off.z = high * 0.7 + 40.0 * p;
        off.xy = from + wide * (0.2 + 0.5 * p) * float2(turning(0.13, r.z), turning(0.17, r.w));
        radius = wide * lerp(0.25, 0.75, p);
        shown = smoothstep(0.0, 0.2, p) * (1.0 - p) * 0.22;
        o.core.rgb = o.body.rgb = 0.42;
    }
    const float3 place = input.place.xyz + off;
    const float2 d = place.xy - u_eye.xy;
    const float depth = d.x * u_view.x + d.y * u_view.y;
    const float across = d.y * u_view.x - d.x * u_view.y + at.x * radius.x;
    const float foggy = 1.0 - exp(-u_more.z * min(length(d), 900.0)); // (from high above the way through it is short)
    const float left = saturate((u_clip.w - length(d)) / u_more.x) * (1.0 - foggy * smoothstep(0.5, 0.95, foggy)); // (view3d_fog.frag's)
    // (Right before the eye it goes, or one would fill the view.)
    o.thin = kind < 0.5 ? input.tip.w : 0.0;
    shown *= there * smoothstep(4.0, 4.0 + 1.5 * radius.x, depth);
    // (A cell of the noise: a part of the flame's width and height, but so many units at the most.)
    const float cell = max(min(min(wide * 0.24, high * 0.12), 2.0 + wide * 0.06), 0.8);
    o.at = float4(at, (off.y * u_view.x - off.x * u_view.y + at.x * radius.x) / wide, (off.z + at.y * radius.y) / high);
    o.noise = float2(wide / cell, high / cell);
    o.core.a = shown;
    o.body.a = p;
    o.tip.a = wild;
    o.more = float4(kind, kind < 0.5 ? frac(own) * 61.0 : h.w * 61.0 + r.x * 17.0, max(radius.x * 0.8, 0.6), left);
    o.depth = depth;
    o.pos = float4(across * u_view.z, depth * u_view.w + (place.z + at.y * radius.y - u_eye.z) * u_clip.x, depth * u_clip.y + u_clip.z, depth);
    if (shown <= 0.002 || depth < 3.0) {
        o.pos = float4(0.0, 0.0, -1.0, 1.0); // (none)
    }
    return o;
}
