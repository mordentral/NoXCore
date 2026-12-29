// The 3D view's spells and the like (view3d_spells.cpp): one quad of one, behind what the world's own depth has before
// it and softly into it.
#include "view3d_spell_common.hlsli"
#include "noise_common.hlsli"

cbuffer Params : register(b0, space3)
{
    float4 u_depth; // depth to clip z: times, plus; the clock, seconds
};

Texture2D u_world : register(t0, space2);
SamplerState u_world_sampler : register(s0, space2);

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself, for the halo round it (view3d_gpu.hpp)
};

float noise3(float3 p)
{
    const float low = floor(p.z), k = p.z - low;
    return lerp(noise(p.xy + low * 17.7), noise(p.xy + (low + 1.0) * 17.7), k * k * (3.0 - 2.0 * k));
}

// Lines of light over a ball's skin, at a place of it: 0-1.
float veins(float3 n, float seed)
{
    const float3 q = n * 2.3 + seed + float3(0.0, 0.0, u_depth.z * 1.1);
    const float a = 1.0 - abs(2.0 * noise3(q) - 1.0), b = 1.0 - abs(2.0 * noise3(q * 1.9 + 7.0) - 1.0);
    return saturate(pow(a, 5.0) + 0.6 * pow(b, 6.0));
}

float lineAt(float2 p, float2 a, float2 b, float wide)
{
    const float2 d = b - a;
    return 1.0 - smoothstep(wide * 0.4, wide, length(p - a - d * saturate(dot(p - a, d) / dot(d, d))));
}

PSOutput main(VSOutput input)
{
    const float2 at = input.at;
    const float kind = input.more.x, seed = input.more.y, r2 = dot(at, at), r = sqrt(r2), px = max(fwidth(r), 1e-3);
    float a = 1.0, shines = 1.0, bulge = 0.0;
    float3 c = input.colour.rgb;
    if (kind < 0.5) {
        // A puff.
        const float n = 0.65 * noise(at * 1.7 + seed + u_depth.z * 0.15) + 0.35 * noise(at * 4.1 - seed);
        a = smoothstep(0.0, 0.55, 1.0 - r2 - input.ragged * (0.95 - 1.25 * n) * (0.35 + r2));
        // (Fire's folds are redder, not greyer.)
        c = lerp(c * (0.72 + 0.5 * n + 0.1 * at.y), pow(max(c, 0.0), lerp(2.3, 0.75, saturate(n + 0.12 + 0.1 * at.y))), saturate(input.inner.w * 1.3));
    } else if (kind < 1.5) {
        // A point of light.
        a = saturate(1.0 - r) * saturate(1.0 - r) * 1.2;
        c = lerp(c, 1.0, 0.8 * smoothstep(0.55, 0.0, r) * input.ragged);
    } else if (kind < 2.5) {
        // A streak.
        a = saturate(1.0 - at.x * at.x) * smoothstep(-1.0, 0.6, at.y) * smoothstep(1.0, 0.85, at.y);
    } else if (kind < 3.5) {
        // A ball of light, both its sides seen; it turns.
        const float z = sqrt(saturate(1.0 - r2)), turn = u_depth.z * 1.7;
        const float2x2 spin = float2x2(cos(turn), sin(turn), -sin(turn), cos(turn));
        const float lit = veins(float3(mul(spin, float2(at.x, z)), at.y), seed) + 0.55 * veins(float3(mul(spin, float2(at.x, -z)), at.y), seed);
        const float rim = smoothstep(0.75, 0.97, r) * smoothstep(1.0, 0.97, r);
        const float much = saturate(lit + input.ragged * exp(-5.0 * r2));
        c = lerp(c, input.inner.rgb, smoothstep(0.25, 0.95, much));
        a = saturate(0.16 + 0.95 * much + 0.35 * rim) * smoothstep(1.0, 0.94, r);
    } else if (kind < 4.5) {
        // The circle that calls: its disc is swept in, then the star's lines run, dotted, from point to point.
        const float p = input.more.w;
        const float swept = smoothstep(0.0, 0.08, p * 1.7 - 0.1 - (at.x * 0.45 + 0.5 + 0.08 * (noise(at * 6.0 + seed) - 0.5))) * smoothstep(1.0, 1.0 - 2.0 * px, r);
        const float wide = 0.022 + px;
        float lines = (1.0 - smoothstep(wide * 0.4, wide, abs(r - 0.95))) * step(frac(atan2(at.y, at.x) / kTau * 90.0), 0.7);
        [unroll] for (int i = 0; i < 5; ++i) {
            const float w = kTau * (float(i) * 0.2 + 0.05), v = w + kTau * 0.4;
            const float2 from = 0.95 * float2(cos(w), sin(w)), to = 0.95 * float2(cos(v), sin(v));
            const float along = dot(at - from, to - from) / dot(to - from, to - from);
            lines = max(lines, lineAt(at, from, to, wide) * step(along, p * 2.2 - 0.6) * step(frac(along * 26.0), 0.72));
        }
        // (And a sign in each of the star's gaps, three strokes.)
        [unroll] for (int j = 0; j < 5; ++j) {
            const float w = kTau * (float(j) * 0.2 + 0.15), side = float(j % 3) - 1.0;
            const float2 up_ = float2(cos(w), sin(w)), off = float2(-up_.y, up_.x), foot = up_ * 0.58, top = up_ * 0.80;
            const float2 knee = up_ * 0.69 + off * (0.09 + 0.03 * side);
            lines = max(lines, max(lineAt(at, foot, top, wide * 0.8), max(lineAt(at, top, knee, wide * 0.8), lineAt(at, knee, foot + off * 0.08 * side, wide * 0.8))) * smoothstep(0.45, 0.6, p));
        }
        lines *= smoothstep(0.1, 0.4, p);
        a = max(0.86 * swept, lines) * (1.0 - smoothstep(0.93, 1.0, p));
        c = lerp(c, input.inner.rgb, lines);
        shines = lines;
    } else if (kind < 5.5) {
        // A bubble of mud or lava: thick, and round.
        const float z = sqrt(saturate(1.0 - r2));
        const float n = noise(at * 3.5 + seed + u_depth.z * 0.4) * 0.6 + noise(at * 8.0 - seed) * 0.4;
        c = lerp(c, input.inner.rgb, saturate((n - 0.5) * 2.0)) * (0.55 + 0.35 * z + 0.3 * saturate(at.y * 0.7 + z * 0.5 - at.x * 0.3));
        c += 0.35 * input.inner.rgb * pow(saturate(dot(normalize(float3(-0.4, 0.7, 0.6)), float3(at, z))), 18.0);
        a = smoothstep(1.0, 1.0 - 1.5 * max(px, 0.02), r);
        bulge = z;
    } else if (kind < 6.5) {
        // A mirror of light: waves going out over a round shield.
        const float wave = 0.5 + 0.5 * sin(r * 21.0 - u_depth.z * 11.0 + 1.6 * sin(atan2(at.y, at.x) * 2.0 + r * 5.0 + seed));
        const float sheen = saturate(pow(wave, 2.5) * (0.6 + 0.6 * noise(at * 2.5 + seed)) + exp(-14.0 * r2) * 0.5);
        c = lerp(c, input.inner.rgb, sheen);
        a = (0.62 + 0.38 * sheen) * smoothstep(1.0, 0.93, r);
    } else if (kind < 7.5) {
        // A ball's outline.
        a = smoothstep(0.84, 0.95, r) * smoothstep(1.0, 0.95, r);
    } else if (kind > 8.5) {
        // What fills an arch: two layers of it turning against each other, the slower the further out, brighter to the edge.
        const float2 on = float2(at.x / 0.8, (at.y - 0.12) / 0.89);
        const float edge = at.y > 0.12 ? length(on) : abs(on.x);
        clip(1.0 - edge);
        const float t = u_depth.z, from = length(float2(at.x * 1.15, at.y));
        const float one = 0.9 / (0.35 + from) + t * 0.45, other = -0.6 / (0.3 + from) - t * 0.31;
        const float2 p = float2(at.x * cos(one) - at.y * sin(one), at.x * sin(one) + at.y * cos(one));
        const float2 q = float2(at.x * cos(other) - at.y * sin(other), at.x * sin(other) + at.y * cos(other));
        const float2 bent = float2(noise(p * 2.6 + t * 0.7), noise(p * 2.6 + 31.0 - t * 0.6)) - 0.5;
        const float broad = noise(p * 3.1 + bent * 2.4 + seed), fine_ = noise(q * 6.5 - bent * 3.0 + t * 0.9);
        const float ridge = pow(1.0 - abs(2.0 * noise(q * 3.4 + bent * 3.0 + 9.0) - 1.0), 6.0);
        // (Its beat is the picture's round of 20 frames.)
        const float beat = 0.94 + 0.06 * sin(t * kTau * 1.5);
        const float much = saturate((0.75 * broad + 0.35 * fine_ + 0.4 * ridge + 0.55 * edge * edge * edge - 0.18) * 1.15 * beat);
        const float3 mid = 0.45 * c + 0.55 * input.inner.rgb;
        c = much < 0.55 ? lerp(c, mid, much / 0.55) : lerp(mid, input.inner.rgb, (much - 0.55) / 0.45);
        bulge = 1.0;
    } else {
        // Ripples going out over water.
        a = 0.0;
        [unroll] for (int i = 0; i < 3; ++i) {
            const float q = input.more.w * 1.35 - float(i) * 0.17, wide = 0.05 + px;
            a += q > 0.0 ? (1.0 - smoothstep(wide * 0.3, wide, abs(r - q))) * saturate(1.0 - q) : 0.0;
        }
        a = saturate(a);
    }
    const float world = u_depth.y / (u_world.Load(int3(int2(input.pos.xy), 0)).r - u_depth.x);
    if (input.more.z < 0.0) {
        a *= world > input.depth - 2.0 - 0.01 * input.depth ? 1.0 : 0.0; // (on the ground)
    } else if (bulge > 0.0) {
        a *= world > input.depth - (kind > 8.5 ? 1.5 : bulge * input.more.z) ? 1.0 : 0.0;
    } else {
        a *= saturate((world - input.depth) / input.more.z);
    }
    a = saturate(a * input.colour.a);
    if (a <= 0.003) {
        discard;
    }
    PSOutput o;
    o.colour = float4(c * a, a);
    o.glow = float4(c * a * input.inner.w * shines, a);
    return o;
}
