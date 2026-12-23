// Dynamic shadows' bounced light (bounce_light.cpp), on its grid of squares: what each square gets from the lit floor
// round it, as far as no wall stands between. The grid's texture has what the lights put on the floor, alpha 0 a wall.
//
// The first pass sends kWays rays from each square, a square a step, turned by a sixteenth of the way to the next one from
// square to square in blocks of 4 by 4. The second takes the mean of such a block, but for squares behind a wall: of the 16
// round the corner a square begins at, so what it makes belongs half a square further up and left (BounceLight::world).

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

cbuffer Bounce : register(b0, space3)
{
    float4 u_view; // the first and last squares in the view, across and down
    float4 u_how;  // xy: the grid's place in the world, squares, over 4; z: 1, the second pass; w: how strong
    float4 u_size; // x: a square's size, world units
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
    float4 v_position : SV_Position;
};

static const int kWays = 12;
static const int kSteps = 24;
static const float kNear = 32.0; // units: from closer than about this, the floor lies too flat to give much
static const float kShade = 5.0; // how much less it gives where it's lit already
static const float kTurn = 6.28318530718;
static const float kOrder[16] = {0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0};

float4 square(int2 p)
{
    return u_texture.Load(int3(clamp(p, (int2)u_view.xy, (int2)u_view.zw), 0));
}

float4 main(PSInput input) : SV_Target0
{
    const int2 here = (int2)input.v_position.xy;
    [branch] if (u_how.z > 0.5) {
        // (A block's 16, wherever it starts. One a wall is right before counts for the other side: the halfway square, or
        // the two it's between.)
        float4 all_ = 0.0;
        for (int y = -2; y < 2; ++y) {
            for (int x = -2; x < 2; ++x) {
                const float4 c = square(here + int2(x, y));
                const float2 half_ = float2(x, y) * 0.5;
                const float between = min(square(here + (int2)floor(half_)).a, square(here + (int2)ceil(half_)).a);
                all_ += float4(c.rgb, 1.0) * (c.a * between > 0.5 ? 1.0 : 0.02);
            }
        }
        return float4(all_.rgb / all_.a, 1.0);
    }
    const float4 own = square(here);
    const float open = own.a;
    const int2 place = (here + (int2)u_how.xy) & 3;
    const float turn = kOrder[place.y * 4 + place.x] / 16.0;
    float3 light = 0.0;
    float most = 0.0;
    for (int w = 0; w < kWays; ++w) {
        float s, c;
        sincos((float(w) + turn) * kTurn / float(kWays), s, c);
        bool out_ = open > 0.5; // (from within a wall: till the ray is out of it)
        bool stopped = false;
        [loop] for (int i = 1; i <= kSteps; ++i) {
            const float r = float(i) * u_size.x;
            const float part = float(i) / float(kSteps);
            const float weight = r / (r * r + kNear * kNear) * (1.0 - part * part);
            most += weight;
            [branch] if (!stopped) {
                const float4 at = square((int2)floor(float2(here) + 0.5 + float2(c, s) * float(i)));
                if (at.a < 0.5) {
                    stopped = out_;
                } else {
                    out_ = true;
                    light += clamp(at.rgb, 0.0, 1.2) * weight;
                }
            }
        }
    }
    // A little more colourful than it'd be, and never more than a soft glow.
    light *= u_how.w / most;
    const float grey = dot(light, float3(0.3, 0.55, 0.15));
    light = max(lerp(grey.xxx, light, 1.25), 0.0);
    // It's for the shade: the brighter the floor is there already, the less.
    const float lit = dot(max(own.rgb, 0.0), float3(0.3, 0.55, 0.15));
    return float4(light / (1.0 + 0.9 * grey + kShade * lit), open);
}
