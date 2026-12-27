// The 3D view's shadows (view3d_shadows.cpp): what the depth maps drawn from the sun (or moon) and from
// the nearest lamps leave of the light at a point. The map's light holds every lamp's already; what's
// taken off it is the share of those a map shows something in the way of.
//
// Included by view3d_model, view3d_scene and view3d_material with SHADOWS defined.
cbuffer Shadows : register(b1, space3)
{
    float4 s_eye;    // the eye: x, y, height; w: how dark the shadows are (what they leave, to this power)
    float4 s_view;   // its cosine and sine; across to clip x; depth to clip y
    float4 s_floor;  // the floor's light: its corner on the map, 1 over its side; w: up to clip y
    float4 s_sunX;   // the world to the sun's map (0-1 each way) and its depth
    float4 s_sunY;
    float4 s_sunZ;
    float4 s_sunWay; // the way to it; w: 1 it shines, 2 and something's moving in its light
    float4 s_sunLit; // what it puts where it falls; w: the map's side, world units
    float4 s_sunLess; // and what's off the map's own light under the sky
    float4 s_ambient; // the map's own light
    float4 s_lampAt[4];     // its place; w: its strength over the falloff
    float4 s_lampColour[4]; // its colour, for each unit over the threshold; w: the falloff with the distance squared
    float4 s_lampMap[4];    // x: how much its shadows count, y: 1 something's moving by it, z: its map's far end
};

Texture2DArray s_sun : register(t4, space2);   // [what stands still, what moves]
Texture2DArray s_lamps : register(t5, space2); // [lamp, lamp + 4]: six ways, three across
Texture2D s_open : register(t6, space2);       // the map's cells: 1 under the open sky
Texture2D s_floorLight : register(t7, space2); // the map's light on the floor
SamplerComparisonState s_sun_sampler : register(s4, space2);
SamplerComparisonState s_lamps_sampler : register(s5, space2);
SamplerState s_open_sampler : register(s6, space2);
SamplerState s_floor_sampler : register(s7, space2);

static const float kLampNear = 5.0;                // (view3d_shadows.cpp's: change both)
static const float kLampInside = 504.0 / 512.0;    // a way's quarter turn within its square
static const float kThings = 1.0;                  // how much of a lamp's light what's in its way takes

// (A surface turned a little off its light keeps some: the map says the rest, and small dents don't go black.)
// How much of nine places about `at` the map leaves lit.
float litShare(Texture2DArray map, SamplerComparisonState how, float2 at, float layer, float depth, float2 apart)
{
    float sum = 0.0;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            sum += map.SampleCmpLevelZero(how, float3(at + float2(x, y) * apart, layer), depth);
        }
    }
    return sum / 9.0;
}

float lampShare(int i, float3 p)
{
    const float3 v = p - s_lampAt[i].xyz;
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
    if (w <= kLampNear) {
        return 1.0;
    }
    t = t / w * kLampInside * float2(0.5, -0.5) + 0.5;
    const float2 at = (t + float2(fmod(face, 3.0), floor(face / 3.0))) / float2(3.0, 2.0);
    const float far = s_lampMap[i].z;
    const float depth = far / (far - kLampNear) * (1.0 - kLampNear / w);
    const float2 apart = 1.3 / float2(1536.0, 1024.0);
    float share = litShare(s_lamps, s_lamps_sampler, at, float(i), depth, apart);
    if (s_lampMap[i].y > 0.5) {
        share = min(share, litShare(s_lamps, s_lamps_sampler, at, float(i) + 4.0, depth, apart));
    }
    return share;
}

// The map's light `light` at a point with the sun on it and the shadows off it.
// `kind`: 1 a surface with its normal; 2 a picture standing at `p`, lit alike all over; 3 the floor (nothing's
// shadowed by it: exact at the foot of things); 4 leaves and cloth, lit from either side.
float3 shadowed(float3 light, float3 p, float3 n, float kind)
{
    const float3 kBright = float3(0.3, 0.59, 0.11);
    const bool faces = kind < 1.5;
    float3 lit = light;
    float3 lost = 0.0;
    float3 least = min(light, s_ambient.rgb);
    if (s_sunWay.w > 0.5) {
        const float open = s_open.SampleLevel(s_open_sampler, (p.xy + (faces ? n.xy * 8.13 : 0.0)) / 5888.0, 0.0).r;
        if (open > 0.004) {
            lit += (s_sunLit.rgb - s_sunLess.rgb) * open;
            least = max(least - s_sunLess.rgb * open, 0.0);
            const float turned = faces ? saturate(dot(n, s_sunWay.xyz) * 2.5 + 1.0) : 1.0;
            float share = 0.0;
            if (turned > 0.0) {
                const float3 q = p + (faces ? n * 2.4 : kind < 2.5 ? s_sunWay.xyz * 16.0 : kind > 3.5 ? s_sunWay.xyz * 2.0 : 0.0);
                const float4 w = float4(q, 1.0);
                const float3 at = float3(dot(s_sunX, w), dot(s_sunY, w), dot(s_sunZ, w));
                share = 1.0;
                if (all(at.xy > 0.002) && all(at.xy < 0.998)) {
                    share = litShare(s_sun, s_sun_sampler, at.xy, 0.0, at.z, 1.3 / 2048.0);
                    if (s_sunWay.w > 1.5) {
                        share = min(share, litShare(s_sun, s_sun_sampler, at.xy, 1.0, at.z, 1.3 / 2048.0));
                    }
                }
            }
            lost += s_sunLit.rgb * open * (1.0 - share * turned);
        }
    }
    [loop] for (int i = 0; i < 4; ++i) {
        const float3 to = s_lampAt[i].xyz - p;
        const float over = s_lampAt[i].w / (1.0 + s_lampColour[i].w * dot(to.xy, to.xy)) - 4.0;
        if (s_lampMap[i].x <= 0.0 || over <= 0.05) {
            continue;
        }
        const float distance = max(length(to), 1.0);
        const float3 way = to / distance;
        const float turned = faces ? saturate(dot(n, way) * 2.5 + 1.0) : 1.0;
        float share = 0.0;
        if (turned > 0.0) {
            const float3 q = p + (faces ? n * (2.0 + 0.012 * distance)
                                  : kind < 2.5 ? way * min(16.0, distance * 0.7) + float3(0.0, 0.0, 6.0)
                                  : kind > 3.5 ? way * 2.0 : 0.0);
            share = lampShare(i, q);
        }
        lost += s_lampColour[i].rgb * over * (s_lampMap[i].x * kThings * (1.0 - share * turned));
    }
    const float left = dot(max(lit - lost, min(lit, least)), kBright) / max(dot(lit, kBright), 1e-3);
    return lit * pow(clamp(left, 1e-4, 1.0), s_eye.w);
}

// Where a point of the view is in the world, from its place in clip space (View3D::drawDepth's).
float3 worldOf(float4 clip)
{
    const float across = clip.x / s_view.z;
    const float up = (clip.y - clip.w * s_view.w) / s_floor.w;
    return float3(s_eye.x + clip.w * s_view.x - across * s_view.y, s_eye.y + clip.w * s_view.y + across * s_view.x, s_eye.z + up);
}

// The colour of a picture, or of the floor, lit already (`colour`, faded by the fog's share `fogged`), with the shadows.
float3 reshaded(float3 c, float3 colour, float fogged, float4 clip, float4 foot)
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
    const float3 light = max(foot.w > 2.5 ? s_floorLight.SampleLevel(s_floor_sampler, (p.xy - s_floor.xy) * s_floor.z, 0.0).rgb
                                          : saturate(colour / max(1.0 - fogged, 0.02)),
                             1.0 / 255.0);
    return c * (shadowed(light, foot.w > 1.5 && foot.w < 2.5 ? foot.xyz : p, n, foot.w) / light);
}
