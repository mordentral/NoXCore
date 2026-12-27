// The 3D view from above: how much of the floor the line of sight leaves black, for a blend that takes it off
// (view3d_gpu.cpp's dark pipeline), and off what shines of the floor with it.
Texture2D u_dark : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

struct PSInput {
    float4 v_color : TEXCOORD0; // a: how strongly
    float4 v_uv : TEXCOORD1;
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
};

PSOutput main(PSInput input)
{
    PSOutput o;
    o.colour = o.glow = float4(u_dark.Sample(u_sampler, input.v_uv.xy).rgb * input.v_color.a, 1.0);
    return o;
}
