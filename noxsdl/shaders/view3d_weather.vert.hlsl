// The 3D view's rain and snow (view3d_weather.cpp). A drop or a flake is six vertices and nothing else: where it is, is
// worked out here from its number and how far all have fallen and been blown by now. They fill a box that goes with the
// eye, and one that leaves it on one side comes in on the other, so they stay where they are on the map as one walks.
#include "view3d_weather_common.hlsli"

cbuffer Params : register(b0, space1)
{
    float4 u_eye;   // the eye: x, y, height; w: across to clip x
    float4 u_view;  // its cosine and sine; depth and up to clip y
    float4 u_depth; // depth to clip z: times, plus; the fog's end and length
    float4 u_box;   // the box's side and height; how far the wind has carried them, within a side
    float4 u_fall;  // x: 0 rain, 1 splashes, 2 snow, 3 motes of dust, 4 gusts' streaks; y: how many times one's fallen through it, 0-16; z: how many there are; w: seconds
    float4 u_way;   // the way a drop goes while it's seen as one streak; w: half how wide it is
    float4 u_more;  // x: a pixel a unit ahead; y: how much of it all there is; z: none nearer than this; w: which box
    float4 u_floor; // the lights' sum: its corner on the map, 1 over its sides
    float4 u_haze;  // x: how much of what's far the fog hides, for each unit
};

static const float kTau = 6.2831853;

float4 hash4(float2 p)
{
    float4 q = frac(p.xyxy * float4(0.1031, 0.1030, 0.0973, 0.1099));
    q += dot(q, q.wzxy + 33.33);
    return frac((q.xxyz + q.yzzw) * q.zywx);
}

VSOutput main(uint id : SV_VertexID)
{
    VSOutput o;
    const float index = floor(id / 6);
    const uint corner = id % 6;
    const float2 at = float2(corner == 1 || corner == 2 || corner == 4 ? 1.0 : -1.0, corner == 0 || corner == 1 || corner == 3 ? 1.0 : -1.0);
    const float kind = u_fall.x;

    // Its own: how fast it falls (in sixteenths, so that nothing jumps when the count goes round), and where, each time anew.
    const float4 h = hash4(float2(index + 1.0, u_more.w * 57.0 + 3.0));
    const float speed = 13.0 + floor(h.x * 7.0);
    const float gone = u_fall.y * speed / 16.0 + h.y;
    const float k = frac(gone);
    const float4 r = hash4(float2(index * 1.31 + 7.0, fmod(floor(gone), speed) * 3.7 + u_more.w * 91.0));

    float3 place = float3(r.xy * u_box.x + u_box.zw, u_box.y * (1.0 - k));
    const bool blown = kind > 2.5, streaks = kind < 0.5 || kind > 3.5;
    if (blown) {
        // Low over the ground for all of its life.
        place.z = kind > 3.5 ? 8.0 + u_box.y * r.z : u_box.y * r.z;
    }
    if (kind > 2.5 && kind < 3.5) {
        // Its own part of the wind's speed, and eddies that swirl it about.
        place.xy += u_way.xy * (h.z * 2.0 - 1.0) * k;
        const float2 on = r.xy * u_box.x;
        place.x += 13.0 * sin(kTau * frac(u_fall.w * 23.0 / 64.0) + on.y * 0.031);
        place.y += 9.5 * cos(kTau * frac(u_fall.w * 19.0 / 64.0) + on.x * 0.027);
        place.z = clamp(place.z + 3.5 * sin(kTau * frac(u_fall.w * 41.0 / 64.0) + on.x * 0.05), 0.5, 40.0);
    } else if (kind > 1.5 && !blown) {
        // (Each flake sways in its own time: a whole number of times in the clock's round.)
        const float turns = floor(10.0 + 14.0 * h.z) / 64.0;
        place.x += 9.0 * sin(kTau * (frac(u_fall.w * turns) + h.w));
        place.y += 5.0 * cos(kTau * (frac(u_fall.w * turns) + h.z));
    }
    const float2 off = (frac((place.xy - u_eye.xy) / u_box.x + 0.5) - 0.5) * u_box.x;
    place.z = kind == 1.0 ? 0.4 : place.z;

    const float away = length(off);
    float shown = saturate(u_fall.z - index) * u_more.y;
    shown *= 1.0 - smoothstep(0.36, 0.5, away / u_box.x);
    shown *= u_more.z > 0.0 ? smoothstep(u_more.z * 0.7, u_more.z, away) : 1.0;
    shown *= saturate((u_depth.z - away) / u_depth.w);
    shown *= exp(-u_haze.x * away);

    // (Across, ahead and up from the eye.)
    const float3 to = float3(off.y * u_view.x - off.x * u_view.y, off.x * u_view.x + off.y * u_view.y, place.z - u_eye.z);
    float3 seen;
    if (kind == 1.0) {
        // A ring on the ground.
        const float wide = (1.8 + 2.4 * r.z) * (0.3 + 0.7 * k);
        const float2 on = at * wide;
        seen = float3(to.x + on.x, to.y + on.y, to.z);
        shown *= (r.w < 0.8 ? 1.0 : 0.0) * smoothstep(8.0, 20.0, to.y);
    } else {
        const float3 way = float3(u_way.y * u_view.x - u_way.x * u_view.y, u_way.x * u_view.x + u_way.y * u_view.y, u_way.z);
        const float3 tail = streaks ? to - way * (kind < 0.5 ? 0.8 + 0.4 * h.z : 0.55 + 0.9 * h.z) : to;
        const float nearest = max(min(to.y, tail.y), 1.0);
        const float own = kind < 0.5 ? 0.6 + 0.5 * h.w : 0.35 + 0.95 * h.w * h.w; // (more small flakes than big)
        // (What the wind carries has the 2D view's size, but right before the eye it'd be a ball.)
        const float half_ = kind > 3.5 ? min(u_way.w, 0.004 * away) : blown ? min(u_way.w * (1.2 + 1.4 * h.w), 0.005 * away) : u_way.w * own, ahead = at.y > 0.0 ? to.y : tail.y;
        // Never finer than a pixel: fainter instead.
        const float least = u_more.x * 0.75 * nearest;
        const float wide = max(half_, least);
        shown *= max(half_ / wide, 0.3);
        shown *= kind > 3.5 ? smoothstep(40.0, 150.0, nearest) : smoothstep(16.0, 64.0, nearest);
        shown *= blown ? sin(k * 0.5 * kTau) : saturate(k * 8.0); // (out of the sky, not out of nowhere)
        const float2 from = tail.xz / max(tail.y, 1.0), on = to.xz / max(to.y, 1.0);
        const float2 along = streaks && distance(on, from) > 1e-5 ? normalize(on - from) : float2(0.0, 1.0);
        const float2 side = float2(along.y, -along.x);
        const float d = max(ahead, 1.0);
        const float2 p = streaks ? (at.y > 0.0 ? on : from) * d + (side * at.x + along * at.y) * wide : to.xz + at * wide;
        seen = float3(p.x, d, p.y);
    }
    o.at = at;
    o.more = float3(kind, shown, k);
    o.light = (u_eye.xy + off - u_floor.xy) * u_floor.zw;
    o.depth = seen.y;
    o.pos = float4(seen.x * u_eye.w, seen.y * u_view.z + seen.z * u_view.w, seen.y * u_depth.x + u_depth.y, seen.y);
    if (shown <= 0.004 || seen.y < 2.0 || to.y < 2.0) {
        o.pos = float4(0.0, 0.0, -1.0, 1.0); // (none)
    }
    return o;
}
