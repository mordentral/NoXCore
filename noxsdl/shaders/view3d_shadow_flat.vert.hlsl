// The 3D view's shadow maps (view3d_shadows.cpp): a point in the world (a picture's card, a plain wall's
// box) as the light sees it.
cbuffer Light : register(b0, space1)
{
    float4 u_x, u_y, u_z, u_w; // the world to the light's clip space, a row each
};

struct VSInput {
    float3 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

struct VSOutput {
    float2 uv : TEXCOORD0;
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    const float4 at = float4(input.pos, 1.0);
    o.uv = input.uv;
    o.pos = float4(dot(u_x, at), dot(u_y, at), dot(u_z, at), dot(u_w, at));
    return o;
}
