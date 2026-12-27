// The 3D view's shadow maps (view3d_shadows.cpp): a character's vertex as the light sees it.
#include "view3d_figure_common.hlsli"

cbuffer Light : register(b0, space1)
{
    float4 u_x, u_y, u_z, u_w; // the world to the light's clip space, a row each
    float4 u_clock;
};

cbuffer Figure : register(b1, space1)
{
    float4 u_rowX, u_rowY, u_rowZ; // the model's space to the world's
    float4 u_figure;               // x: its joints' first row
};

struct VSOutput {
    float2 uv : TEXCOORD0;
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    const float4 p = float4(moved(input, (uint)u_figure.x).pos, 1.0);
    const float4 at = float4(dot(u_rowX, p), dot(u_rowY, p), dot(u_rowZ, p), 1.0);
    o.uv = input.uv;
    o.pos = float4(dot(u_x, at), dot(u_y, at), dot(u_z, at), dot(u_w, at));
    return o;
}
