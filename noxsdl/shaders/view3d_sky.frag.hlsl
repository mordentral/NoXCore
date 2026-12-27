// The 3D view's sky (view3d_sky_pass.cpp; its colours: view3d_sky.cpp). From the horizon's colour, which is what far
// things fade to, up to the top's; over that the stars, the sun or the moon, and clouds drifting on the wind. Everything
// goes by the way one looks, so there is no seam anywhere and nothing moves with the eye.
#include "noise_common.hlsli"

cbuffer Params : register(b0, space3)
{
    float4 u_view;    // the look's cosine and sine; the view's half width a unit ahead; the horizon's place in it
    float4 u_more;    // the half height a unit ahead; a pixel, as an angle; seconds; how much of all this there is
    float4 u_top;     // the colour overhead; w: how clear the stars are
    float4 u_horizon; // w: how much of it clouds cover
    float4 u_light;   // the way to the sun or moon; w: 1 the sun, 0 the moon
    float4 u_shine;   // its colour; w: how much of it comes through
    float4 u_lit;     // the clouds' colour where it lights them; w: how much of them there is
    float4 u_dark;    // and underneath
    float4 u_dusk;    // the colour low over the horizon on the sun's side; w: how much
    float4 u_flash;   // lightning: the way to it on the map; how bright; w: -
    float4 u_drift;   // how far the clouds have come
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1; // what of it shines by itself, for the halo round it (view3d_gpu.hpp)
};

// (Turned as it gets finer: no lattice shows.)
float2 finer(float2 p)
{
    return float2(1.6 * p.x - 1.2 * p.y, 1.2 * p.x + 1.6 * p.y) + 7.3;
}

// The stars: a cube round the eye, each of its sides in squares, at most one star a square and never over its edge.
float3 stars(float3 d)
{
    const float3 a = abs(d);
    float2 at;
    float side;
    if (a.z >= a.x && a.z >= a.y) {
        at = d.xy / a.z;
        side = 1.0;
    } else if (a.x >= a.y) {
        at = d.yz / a.x;
        side = d.x > 0.0 ? 2.0 : 3.0;
    } else {
        at = d.xz / a.y;
        side = d.y > 0.0 ? 4.0 : 5.0;
    }
    static const float kSquares = 34.0;
    const float2 p = at * kSquares, cell = floor(p);
    const float2 seed = cell + side * 71.0;
    const float is = hash(seed);
    if (is < 0.45) {
        return 0.0;
    }
    const float2 place = 0.15 + 0.7 * float2(hash(seed + 13.7), hash(seed + 41.3));
    const float bright = pow(hash(seed + 5.1), 5.0);
    const float across = u_more.y * kSquares * (0.75 + 0.9 * bright) / dot(d, d); // (a pixel or so)
    const float off = length(p - cell - place) / across;
    const float twinkle = 0.85 + 0.15 * sin(u_more.z * (1.5 + 2.0 * is) + is * 90.0);
    const float3 tone = lerp(float3(1.0, 0.86, 0.72), float3(0.75, 0.86, 1.0), hash(seed + 23.9));
    return tone * (0.16 + 0.84 * bright) * exp(-off * off) * twinkle;
}

PSOutput main(float2 at : TEXCOORD0)
{
    const float across = at.x * u_view.z, up = (at.y - u_view.w) * u_more.x;
    const float3 d = normalize(float3(u_view.x - u_view.y * across, u_view.y + u_view.x * across, up));
    const float high = max(d.z, 0.0);
    const float t = saturate(asin(high) / 1.1868); // (68 degrees)
    float3 c = lerp(u_horizon.rgb, u_top.rgb, t * t * (3.0 - 2.0 * t));
    float3 glow = 0.0;
    if (high > 0.0 && u_more.w > 0.0) {
        const float clear = smoothstep(0.03, 0.22, high); // (the horizon itself stays the far things' colour)
        // Low over the horizon, where the sun goes down.
        const float2 flat = d.xy / max(length(d.xy), 0.001);
        const float beside = saturate(0.5 + 0.5 * dot(flat, normalize(u_light.xy)));
        c = lerp(c, u_dusk.rgb, u_dusk.w * beside * beside * smoothstep(0.0, 0.1, high) * exp(-high * 5.0));

        float cover = 0.0, bank = 0.0;
        if (u_lit.w > 0.0) {
            // The clouds lie flat overhead, and get smaller and closer away from there.
            const float2 p = d.xy * (1.9 / (high + 0.16)) + u_drift.xy;
            const float least = lerp(0.62, 0.12, u_horizon.w);
            // The great shapes first; the finer ones only where they can still make a cloud of it. (Here and there more.)
            const float2 p1 = finer(p);
            float n = 0.5 * noise(p) + 0.25 * noise(p1) + 0.05 * sin(p.x * 0.83 + 1.1) * sin(p.y * 0.71 + 2.3);
            if (n + 0.17 > least) {
                const float2 p2 = finer(p1);
                n += 0.125 * noise(p2);
                if (n + 0.08 > least) {
                    n += 0.08 * noise(finer(p2));
                    cover = smoothstep(least, least + lerp(0.26, 0.42, u_horizon.w), n) * u_lit.w * clear;
                    if (cover > 0.0) {
                        // Lit where they thin out towards the light.
                        bank = saturate(0.5 + 3.2 * (n - 0.5 * noise(p + u_light.xy * 0.3) - 0.212));
                    }
                }
            }
        }
        if (u_top.w > 0.0) {
            c += stars(d) * u_top.w * clear;
        }
        if (u_shine.w > 0.0) {
            const float off = acos(clamp(dot(d, u_light.xyz), -1.0, 1.0)); // (from its middle, an angle)
            // Its face is round on the screen wherever it stands there, though the view is stretched to its edges.
            const float ahead = dot(u_light.xy, u_view.xy);
            const float2 face = float2(across, up) - float2(u_light.y * u_view.x - u_light.x * u_view.y, u_light.z) / max(ahead, 0.01);
            const float from = ahead > 0.02 ? length(face) : 100.0;
            if (u_light.w > 0.5) {
                const float disc = 1.0 - smoothstep(0.036, 0.042, from);
                const float round = 0.55 * exp(-min(off, from) * 9.0) + 0.22 * exp(-off * 2.6);
                c += u_shine.rgb * u_shine.w * (disc + round);
                glow = u_shine.rgb * u_shine.w * disc * 0.8;
            } else {
                // The moon, its left side a little in the dark, with its grey plains.
                static const float kSize = 0.044;
                const float2 q = face / kSize;
                const float r = from / kSize, edge = u_more.y / kSize;
                const float disc = 1.0 - smoothstep(1.0 - edge, 1.0 + edge, r);
                float3 tone = 0.0;
                if (disc > 0.0) {
                    const float plains = smoothstep(0.42, 0.72, 0.65 * noise(q * 1.7 + 4.2) + 0.35 * noise(q * 4.1 + 9.0));
                    const float ball = sqrt(saturate(1.0 - r * r));
                    const float lit = saturate(0.35 + 0.9 * ball + 0.75 * q.x);
                    tone = u_shine.rgb * (0.96 - 0.34 * plains) * lit;
                }
                c = lerp(c, tone, disc * u_shine.w);
                c += u_shine.rgb * u_shine.w * (0.16 * exp(-min(off, from) * 16.0) + 0.07 * exp(-off * 4.0)) * (1.0 - disc);
                glow = tone * disc * u_shine.w * 0.35;
            }
        }
        const float near = u_shine.w * pow(saturate(dot(d, u_light.xyz)), 12.0); // (thin edges glow before it)
        float3 cloud = lerp(u_dark.rgb, u_lit.rgb, bank);
        cloud += u_shine.rgb * near * (1.0 - cover) * 0.35;
        const float strike = saturate(0.5 + 0.5 * dot(flat, u_flash.xy));
        cloud += float3(0.62, 0.70, 0.86) * u_flash.z * (0.15 + 0.85 * strike * strike * strike) * (0.45 + 0.75 * bank);
        c = lerp(c, cloud, cover);
        glow *= 1.0 - cover;
        // (The sky's steps are finer than the screen's: broken up, or they'd show as bands.)
        c += (hash(at * 731.0) - 0.5) / 255.0;
    }
    PSOutput o;
    o.colour = float4(saturate(c) * u_more.w, 1.0);
    o.glow = float4(glow * u_more.w, 1.0);
    return o;
}
