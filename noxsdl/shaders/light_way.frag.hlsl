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

#include "light_row.hlsli"

float4 main(PSInput input) : SV_Target0
{
    const float2 q = input.v_uv * 2.0 - 1.0; // offset / floor(I)
    const int row = (int)floor(input.v_color.a);
    const float numerator = (input.v_color.a - (float)row) * 64.0;
    float amount = amountAt(numerator, q);
    float height = 0.9;
    [branch] if (row > 0 && amount > 0.0) {
        const float4 light = u_table.Load(int3((int)kRays, row, 0));
        height = u_table.Load(int3((int)kRays + 1, row, 0)).y;
        const float d = length(q);
        amount = lifted(amount, light.x) * wallLeft(row, rayAt(q, d), d);
    }
    const float3 way = normalize(float3(-q, max(height, 0.05)));
    const float3 lit = input.v_color.rgb * amount * u_texture.SampleLevel(u_sampler, float2(0.5, 0.5), 0.0).a;
    if (u_which.x < 0.5) {
        return float4(lit, dot(lit, float3(0.3, 0.59, 0.11)) * (u_which.y > 0.0 ? u_which.y : way.z));
    }
    return float4(lit * (u_which.x < 1.5 ? way.x : way.y), 0.0);
}
