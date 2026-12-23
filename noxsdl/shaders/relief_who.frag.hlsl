// Dynamic shadows' relief (relief.cpp): what thing is at each pixel, for the light on its edge (relief_edge). A thing's
// pictures (a body and its armour) are one. Drawn as relief's pictures are, but with the thing's number in the red
// colour, over 255, and nothing blended:
//   r  the thing's number        g  how bright the one light is it's drawn in
//   b  how high over the floor   a  how bright the picture itself is, a half to 1
// All 0: something that doesn't stand, which has no edge.

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
};

float4 main(PSInput input) : SV_Target0
{
    const float4 c = u_texture.SampleLevel(u_sampler, input.v_uv, 0.0);
    const int what = (int)floor(input.v_color.a * 0.5);
    const float alpha = input.v_color.a - 2.0 * float(what) - 0.5; // (relief's kOff)
    if (c.a * alpha < 0.45) {
        discard;
    }
    if ((what & 7) != 1) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    return float4(input.v_color.r, float(what >> 4) / 255.0, saturate(input.v_color.b / 255.0),
                  0.5 + 0.5 * saturate(dot(c.rgb, float3(0.3, 0.59, 0.11)) * 1.5));
}
