// Dynamic shadows' contact shade (contact_shade.cpp, GPU renderer): how much darker the floor is round a box with
// rounded corners, by how far it is from it. Everything's measured in how far the shade goes.
//   v_color   half the box's sides, how round its corners are, and how dark it is at its edge
//   v_uv      the place, from the box's middle along its sides

Texture2D u_texture : register(t0, space2); // the white pixel
SamplerState u_sampler : register(s0, space2);

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

float4 main(PSInput input) : SV_Target0
{
    const float2 past = abs(input.v_uv) - input.v_color.xy;
    const float out_ = length(max(past, 0.0)) + min(max(past.x, past.y), 0.0) - input.v_color.z;
    const float near_ = saturate(1.0 - max(out_, 0.0));
    const float dark = input.v_color.w * near_ * near_ * u_texture.SampleLevel(u_sampler, float2(0.5, 0.5), 0.0).a;
    // (What light does get in is the sky's, a little blue.)
    return float4(dark, dark * 0.96, dark * 0.88, dark);
}
