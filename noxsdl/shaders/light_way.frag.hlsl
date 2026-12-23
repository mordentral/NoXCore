// Where the light comes from, for dynamic shadows' relief (relief.cpp): each light's quad as fx_light_shadow draws it,
// with what the walls keep of it but no object's shadow, added up in three targets:
//     0  how much light there is; its alpha, how much of that comes from above
//     1  that times its way across, and 2, times its way down
// so that what a slope gets is worked out from the three, whatever number of lights there are.

Texture2D u_texture : register(t0, space2); // the white pixel
Texture2D u_table : register(t1, space2);   // the lights' rows (light_shadow.hpp)
SamplerState u_sampler : register(s0, space2);
SamplerState u_tableSampler : register(s1, space2);

cbuffer Way : register(b0, space3)
{
    float4 u_which; // x: which target; y: of a creature's glow, how much comes from above (0: it's a lamp)
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

static const float kFalloff = 961.0 * 66.0 / 65536.0; // (as fx_light_shadow's)
static const float kThreshold = 4.0;
static const float kRays = 512.0;
static const float kTurn = 6.28318530718;

float4 main(PSInput input) : SV_Target0
{
    const float2 q = input.v_uv * 2.0 - 1.0; // offset / floor(I)
    const int row = (int)floor(input.v_color.a);
    const float numerator = (input.v_color.a - (float)row) * 64.0;
    float amount = max(numerator / (1.0 + kFalloff * dot(q, q)) - kThreshold, 0.0) / 32.0;
    float height = 0.9;
    [branch] if (row > 0 && amount > 0.0) {
        const float4 light = u_table.Load(int3((int)kRays, row, 0));
        height = u_table.Load(int3((int)kRays + 1, row, 0)).y;
        const float d = length(q);
        const float ray = (d > 1e-5 ? atan2(q.y, q.x) : 0.0) / kTurn * kRays - 0.5;
        const float middle = floor(ray + 0.5);
        float wall = 0.0, walls = 0.0;
        for (int i = -1; i <= 1; ++i) {
            const float narrow = max(0.0, 1.5 - abs(middle + float(i) - ray));
            const float4 t = u_table.Load(int3((int)(middle + float(i) + kRays) & 511, row, 0));
            wall += narrow * (d < t.r ? lerp(1.0, t.a, saturate(d * 4.0 - 0.5)) : 0.0);
            walls += narrow;
        }
        const float weak = 1.0 - amount;
        amount *= (1.0 + light.x * weak * weak * weak) * wall / walls;
    }
    const float3 way = normalize(float3(-q, max(height, 0.05)));
    const float3 lit = input.v_color.rgb * amount * u_texture.SampleLevel(u_sampler, float2(0.5, 0.5), 0.0).a;
    if (u_which.x < 0.5) {
        return float4(lit, dot(lit, float3(0.3, 0.59, 0.11)) * (u_which.y > 0.0 ? u_which.y : way.z));
    }
    return float4(lit * (u_which.x < 1.5 ? way.x : way.y), 0.0);
}
