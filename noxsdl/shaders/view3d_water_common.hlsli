// The 3D view's water, that has a bed (view3d_water.cpp): the floor's own triangles, where its picture is cut out of it
// (its alpha: 0 in open water, its colour the water's surface as the floor has it).
cbuffer Params : register(b0, space3)
{
    float4 u_eye;   // the eye: x, y, height; w: how deep the water is
    float4 u_view;  // its cosine and sine; depth to clip z: times, plus
    float4 u_place; // the floor picture's corner on the map; its side in units; 1: seen from above, bed and surface in one
    float4 u_fog;   // the fog's colour
    float4 u_foot;  // how the shadows fall on it (view3d_scene.frag's)
};

Texture2D u_floor : register(t0, space2);
Texture2D u_world : register(t1, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_world_sampler : register(s1, space2);

#ifdef SHADOWS
#include "view3d_shadows.hlsli"
#endif

struct PSInput {
    float4 v_color : TEXCOORD0; // what the distance leaves of the colour
    float4 v_uv : TEXCOORD1;    // z: the fog colour's share
    float4 v_clip : TEXCOORD2;
    float4 pos : SV_Position;
};

static const float kCut = 0.5; // (view3d_gpu.cpp's kOpaqueCut: where the floor isn't drawn)

float4 floorAt(float2 world)
{
    return u_floor.SampleLevel(u_sampler, (world - u_place.xy) / u_place.z, 0.0);
}

float3 litFloor(float3 c, float4 clip)
{
#ifdef SHADOWS
    c = reshaded(c, clip, u_foot);
#endif
    return c;
}

// How far from the shore a place is, 0-1 (1: open water all round), and the way out from it.
float open_(float2 world, out float2 out_)
{
    static const float2 kRound[4] = {float2(1.0, 0.35), float2(-0.35, 1.0), float2(-1.0, -0.35), float2(0.35, -1.0)};
    float sum = 0.0;
    out_ = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        const float wet = 1.0 - floorAt(world + kRound[i] * 13.0).a;
        sum += wet;
        out_ += kRound[i] * wet;
    }
    return sum * 0.25;
}

// The bed's height there: down from the shore, no cliff.
float bedAt(float2 world, out float2 out_)
{
    return -u_eye.w * smoothstep(0.3, 1.0, open_(world, out_));
}

// Where a way down through the surface at `at` meets the bed.
float3 meetsBed(float2 at, float3 dir)
{
    static const int kSteps = 10;
    const float3 whole = dir * (u_eye.w / max(-dir.z, 0.02));
    float2 way;
    float low = 0.0, high = 1.0;
    [loop] for (int i = 1; i <= kSteps; ++i) {
        const float s = float(i) / float(kSteps);
        if (whole.z * s <= bedAt(at + whole.xy * s, way)) {
            high = s;
            break;
        }
        low = s;
    }
    [unroll] for (int k = 0; k < 3; ++k) {
        const float s = 0.5 * (low + high);
        if (whole.z * s <= bedAt(at + whole.xy * s, way)) {
            high = s;
        } else {
            low = s;
        }
    }
    return float3(at, 0.0) + whole * high;
}

float bedHash(float2 p)
{
    p = frac(p * float2(0.1031, 0.1030));
    p += dot(p, p.yx + 33.33);
    return frac((p.x + p.y) * p.x);
}
float bedNoise(float2 p)
{
    const float2 i = floor(p), f = p - i, u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(bedHash(i), bedHash(i + float2(1, 0)), u.x), lerp(bedHash(i + float2(0, 1)), bedHash(i + 1.0), u.x), u.y);
}

// The bed's colour: the shore's ground going down into silt, that's the water's own colour, darker the deeper.
float3 bedColour(float3 p)
{
    float2 out_;
    const float deep = saturate(-p.z / u_eye.w);
    open_(p.xy, out_);
    const float2 back = dot(out_, out_) > 1e-4 ? normalize(out_) : float2(0.0, 0.0);
    const float3 shore = floorAt(p.xy - back * (12.0 + 14.0 * deep)).rgb;
    const float mottled = 0.6 * bedNoise(p.xy * 0.11) + 0.4 * bedNoise(p.xy * 0.37);
    const float3 silt = floorAt(p.xy).rgb * float3(0.95, 0.85, 0.68) * (0.45 + 0.75 * mottled);
    return lerp(shore, silt, smoothstep(0.1, 0.75, deep)) * (1.0 - 0.35 * deep);
}

// At the hole's edge the surface is the floor's own picture: no line there.
float fromEdge(float2 world, float alpha)
{
    float2 way;
    return smoothstep(0.35, 0.9, open_(world, way)) * smoothstep(kCut, 0.1, alpha);
}

// How much of the surface is seen, over so much water.
float murk(float through)
{
    return 1.0 - 0.82 * exp(-max(through, 0.0) / 58.0);
}
