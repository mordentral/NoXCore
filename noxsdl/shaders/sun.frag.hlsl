// Dynamic shadows' sun and moon (sun.cpp), added to the lights' sum over the view: its light, less what's taken off the map's
// own light, where the sky is open; and in the alpha how bright that is less its shadows and the clouds' (fx_light_shadow).
// Or, for the relief, the light's ways.

Texture2D u_texture : register(t0, space2); // its shadows over the view: white where it shines
Texture2D u_open : register(t1, space2);    // the map's cells: white under the open sky
SamplerState u_sampler : register(s0, space2);
SamplerState u_openSampler : register(s1, space2);

cbuffer Sun : register(b0, space3)
{
    float4 u_view;  // the view in the world: left, top, width, height
    float4 u_light; // rgb: its light; a: how much of it a cloud keeps off
    float4 u_less;  // rgb: what's taken off the map's light; a: 0, or 1 more than which of relief's targets it's for
    float4 u_drift; // xy: how far the clouds have drifted; z: the map's size, world units
    float4 u_way;   // xyz: the way to it: across, down the screen, up
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

// (Sun::at's: change both.)
float cloud(float2 p)
{
    const float2 q = p + 90.0 * sin(float2(p.y / 310.0 + 1.3, p.x / 270.0 + 4.1));
    const float v = sin(q.x / 290.0 + q.y / 610.0) + 0.8 * sin(q.y / 230.0 - q.x / 530.0 + 2.0) + 0.5 * sin((q.x + q.y) / 140.0 + 5.0);
    return smoothstep(0.35, 1.35, v);
}

float4 main(PSInput input) : SV_Target0
{
    const float2 world = u_view.xy + input.v_uv * u_view.zw;
    const float open = u_open.Sample(u_openSampler, world / u_drift.z).r;
    const float lit = u_texture.Sample(u_sampler, input.v_uv).r * (1.0 - u_light.a * cloud(world - u_drift.xy));
    if (u_less.a < 0.5) {
        const float3 kBright = float3(0.3, 0.59, 0.11);
        return float4((u_light.rgb - u_less.rgb) * open, dot(u_light.rgb * lit - u_less.rgb, kBright) * open);
    }
    const float3 light = u_light.rgb * lit * open;
    if (u_less.a < 1.5) {
        return float4(light, dot(light, float3(0.3, 0.59, 0.11)) * u_way.z);
    }
    return float4(light * (u_less.a < 2.5 ? u_way.x : u_way.y), 0.0);
}
