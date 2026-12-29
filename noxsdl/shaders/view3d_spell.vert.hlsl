#include "view3d_spell_common.hlsli"

cbuffer Params : register(b0, space1)
{
    float4 u_eye;  // the eye: x, y, height; w: the clock, seconds
    float4 u_view; // its cosine and sine; across to clip x; depth to clip y
    float4 u_clip; // up to clip y; depth to clip z: times, plus; how much the fog hides, for each unit of the way
    float4 u_fog;  // the distance's end and length
    float4 u_what; // how its quads go; how many; how far out; how high
    float4 u_size; // a quad's radius, young and old; how far it rises; how it turns, times a second
    float4 u_look; // how solid; how much it shines; at what age it begins to go; a life's length in seconds (0: the thing's own age)
    float4 u_more; // how it's drawn; how ragged; how far over the thing its middle is; its own (a burst: when it's gone; streaks: where they begin)
    float4 u_colours[4]; // from young to old
};

struct VSInput {
    float4 place : TEXCOORD0; // where; w: how large
    float4 more : TEXCOORD1;  // its age, 0-1; its own number, 0-1; how much there is of it
    float4 light : TEXCOORD2;
    float4 way : TEXCOORD3;   // which way it goes or faces
    uint id : SV_VertexID;
};

// (view3d_spells.hpp's Moves.)
static const float kBurst = 0.0, kSpikes = 1.0, kRing = 2.0, kTwist = 3.0, kCloud = 4.0, kComet = 5.0, kBall = 6.0, kDecal = 7.0, kBubble = 8.0, kDisc = 9.0;

float4 hash4(float2 p)
{
    float4 q = frac(p.xyxy * float4(0.1031, 0.1030, 0.0973, 0.1099));
    q += dot(q, q.wzxy + 33.33);
    return frac((q.xxyz + q.yzzw) * q.zywx);
}

// So many turns a second, made a whole number a round of the clock.
float turning(float times)
{
    return kTau * frac(u_eye.w * round(times * kRound) / kRound);
}

float4 colourAt(float t)
{
    t = saturate(t) * 3.0;
    return t < 1.0 ? lerp(u_colours[0], u_colours[1], t) : t < 2.0 ? lerp(u_colours[1], u_colours[2], t - 1.0) : lerp(u_colours[2], u_colours[3], t - 2.0);
}

// A way on the map as it's seen: across, ahead, up.
float3 seenWay(float3 v)
{
    return float3(v.y * u_view.x - v.x * u_view.y, v.x * u_view.x + v.y * u_view.y, v.z);
}

VSOutput main(VSInput input)
{
    VSOutput o;
    const float index = floor(input.id / 6);
    const uint corner = input.id % 6;
    const float2 at = float2(corner == 1 || corner == 2 || corner == 4 ? 1.0 : -1.0, corner == 0 || corner == 1 || corner == 3 ? 1.0 : -1.0);
    const float kind = u_what.x, many = u_what.y, wide = u_what.z, high = u_what.w, own = floor(input.more.y * 977.0);
    const bool one = kind == kDecal || kind == kBall || kind == kDisc || kind == kBubble;
    float4 h = hash4(float2(index + 1.0, own));
    float p = input.more.x;
    if (u_look.w > 0.0) {
        // (Its own lives, each another.)
        const float lives = max(round(kRound / u_look.w), 1.0);
        const float gone = u_eye.w * lives / kRound + (one ? input.more.y : h.y);
        p = frac(gone);
        if (kind == kComet || kind == kBurst || kind == kSpikes || (kind == kBubble && index > 0.5)) {
            h = hash4(float2(index * 1.7 + 11.0, own + fmod(floor(gone), lives) * 3.1));
        }
    }
    const float fast = 1.0 - (1.0 - p) * (1.0 - p) * (1.0 - p);
    // Ways out, evenly round a ball.
    const float up = 1.0 - 2.0 * (index + 0.5) / many, round_ = sqrt(max(1.0 - up * up, 0.0)), turn = index * 2.399963 + own;
    const float3 out_ = float3(cos(turn) * round_, sin(turn) * round_, up);

    float3 off = 0.0, tail = 0.0;
    float radius = lerp(u_size.x, u_size.y, fast), shown = 1.0, heat = p;
    if (kind == kBurst) {
        const float r = sqrt(h.z);
        off = out_ * wide * fast * (0.25 + 0.75 * r);
        off.z += u_size.z * p;
        radius *= 0.7 + 0.6 * h.w;
        heat = saturate(p + (h.x - 0.5) * 0.25 + (r - 0.6) * 0.2);
        shown = smoothstep(0.0, 0.05, p + 0.03) * (1.0 - smoothstep(u_look.z, u_more.w > 0.0 ? u_more.w : 1.0, p + (h.y - 0.5) * 0.25));
    } else if (kind == kSpikes) {
        off = out_ * wide * fast * (0.55 + 0.45 * h.z);
        tail = off * u_more.w;
        off.z += u_size.z * p * p;
        tail.z += u_size.z * p * p;
        shown = 1.0 - smoothstep(u_look.z, 1.0, p);
    } else if (kind == kRing) {
        const float a = kTau * (index + h.x) / many;
        off = float3(float2(cos(a), sin(a)) * wide * fast * (0.94 + 0.1 * h.y), high * h.z);
        shown = 1.0 - smoothstep(u_look.z, 1.0, p);
    } else if (kind == kTwist) {
        const float a = kTau * h.x + turning(u_size.w) + (1.0 - p) * 2.5;
        const float r = lerp(wide * u_more.w, wide, p) * (0.6 + 0.4 * sqrt(h.z));
        off = float3(cos(a) * r, sin(a) * r, p * high);
        radius = lerp(u_size.x, u_size.y, p) * (0.8 + 0.4 * h.w);
        shown = smoothstep(0.0, 0.12, p) * (1.0 - smoothstep(u_look.z, 1.0, p));
    } else if (kind == kCloud) {
        const float r = sqrt((index + 0.5) / many);
        const float a = turn + turning(u_size.w * (1.4 - r));
        off = float3(cos(a) * r * wide, sin(a) * r * wide, (h.w - 0.5) * high * (1.0 - 0.6 * r) + u_size.z * p);
        radius = lerp(u_size.x, u_size.y, h.z);
        heat = h.x;
    } else if (kind == kComet) {
        const float3 side = h.xzw * 2.0 - 1.0;
        off = side * wide * (0.35 + 0.65 * p) - input.way.xyz * high * p;
        off.z += u_size.z * p;
        radius = lerp(u_size.x, u_size.y, p) * (0.8 + 0.4 * h.y);
        shown = 1.0 - smoothstep(u_look.z, 1.0, p);
    } else if (kind == kBubble) {
        const float bursts = u_look.z;
        if (index < 0.5) {
            // It swells out of what it's on, and is gone.
            const float q = saturate(p / bursts);
            radius = lerp(u_size.x, u_size.y, q * q * (3.0 - 2.0 * q));
            off.z = radius * (0.75 * q - 0.6);
            shown = p < bursts ? 1.0 : 0.0;
        } else {
            const float q = (p - bursts) / (1.0 - bursts), a = kTau * h.x;
            off = float3(float2(cos(a), sin(a)) * wide * (0.4 + 0.6 * h.z) * q, 4.0 * high * (0.5 + 0.5 * h.w) * q * (1.0 - q));
            radius = u_size.y * (0.07 + 0.12 * h.y);
            shown = q > 0.0 && q < 1.0 ? 1.0 : 0.0;
        }
    }
    if ((u_more.x > 2.5 && u_more.x < 6.5) || u_more.x > 8.5) {
        heat = 0.0; // (its second colour is the third: view3d_spell.frag's `inner`)
    }
    off *= input.place.w;
    tail *= input.place.w;
    radius *= input.place.w;
    const float3 middle = float3(input.place.xy - u_eye.xy, input.place.z + u_more.z * input.place.w - u_eye.z);
    float3 seen = seenWay(middle + off);
    const float ahead = seen.y;
    if (kind == kDecal) {
        seen += seenWay(float3(at * radius, 0.0));
    } else if (kind == kDisc) {
        seen += seenWay(float3(float2(-input.way.y, input.way.x) * at.x * radius + input.way.xy * high * input.place.w, at.y * radius));
    } else if (kind == kSpikes && u_more.w < 1.0) {
        const float3 last = seenWay(middle + tail);
        const float2 front = seen.xz / max(seen.y, 1.0), back = last.xz / max(last.y, 1.0);
        const float2 along = distance(front, back) > 1e-5 ? normalize(front - back) : float2(0.0, 1.0);
        const float3 end = at.y > 0.0 ? seen : last;
        const float2 on = end.xz + (float2(along.y, -along.x) * at.x + along * at.y) * radius;
        seen = float3(on.x, end.y, on.y);
    } else {
        seen.xz += at * radius;
    }

    const float away = length(middle.xy + off.xy);
    const float foggy = 1.0 - exp(-u_clip.w * min(away, 900.0)); // (view3d_fog.frag's)
    shown *= saturate((u_fog.x - away) / u_fog.y) * (1.0 - foggy * smoothstep(0.5, 0.95, foggy));
    shown *= input.more.z * u_look.x;
    // (Right before the eye it goes, or one would fill the view.)
    shown *= kind == kDecal ? 1.0 : smoothstep(4.0, 4.0 + 1.5 * radius, ahead);
    const float4 colour = colourAt(heat);
    o.at = at;
    o.colour = float4(colour.rgb * input.light.rgb, colour.a * shown);
    o.inner = float4(u_colours[2].rgb * input.light.rgb, u_look.y);
    o.more = float4(u_more.x, h.x * 61.0 + frac(input.more.y * 31.0) * 40.0, kind == kDecal ? -1.0 : max(radius * 0.7, 0.6), p);
    o.ragged = u_more.y;
    o.depth = seen.y;
    o.pos = float4(seen.x * u_view.z, seen.y * u_view.w + seen.z * u_clip.x, seen.y * u_clip.y + u_clip.z, seen.y);
    if (o.colour.a <= 0.003 || (ahead < 3.0 && kind != kDecal)) {
        o.pos = float4(0.0, 0.0, -1.0, 1.0); // (none)
    }
    return o;
}
