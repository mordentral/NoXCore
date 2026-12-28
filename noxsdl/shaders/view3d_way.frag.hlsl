// Where the lights come from, for the 3D view's relief (view3d_light.cpp): each light's quad as light_way draws it, all in
// one target: the way to it times how bright it is, and in the alpha how bright.
Texture2D u_texture : register(t0, space2); // the white pixel
Texture2D u_table : register(t1, space2);   // the lights' rows (light_shadow.hpp)
SamplerState u_sampler : register(s0, space2);
SamplerState u_tableSampler : register(s1, space2);

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

#include "light_row.hlsli"

float4 main(PSInput input) : SV_Target0
{
    const float2 q = input.v_uv * 2.0 - 1.0; // offset / floor(I)
    const int row = (int)floor(input.v_color.a);
    float amount = amountAt((input.v_color.a - (float)row) * 64.0, q);
    float height = 0.9;
    [branch] if (row > 0 && amount > 0.0) {
        const float d = length(q);
        height = u_table.Load(int3((int)kRays + 1, row, 0)).y;
        amount = lifted(amount, u_table.Load(int3((int)kRays, row, 0)).x) * wallLeft(row, rayAt(q, d), d);
    }
    const float lit = dot(input.v_color.rgb, float3(0.3, 0.59, 0.11)) * amount * u_texture.SampleLevel(u_sampler, float2(0.5, 0.5), 0.0).a;
    return float4(normalize(float3(-q, max(height, 0.05))) * lit, lit);
}
