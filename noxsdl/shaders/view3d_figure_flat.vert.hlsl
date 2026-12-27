// The 3D view's characters without dynamic shadows (view3d_figures.cpp): one laid on the floor along the light, as the
// pictures' own shadows lie.
#include "view3d_figure_common.hlsli"

cbuffer View : register(b0, space1)
{
    float4 u_eye;  // x, y, height
    float4 u_turn; // the view's cosine and sine; z: across to clip space
    float4 u_clip; // depth and up to clip y; depth to clip z (times x, plus y)
};

cbuffer Figure : register(b1, space1)
{
    float4 u_rowX, u_rowY, u_rowZ; // the model's space to the world's
    float4 u_figure;               // x: its joints' first row, y: the floor's height, zw: how far the shadow of what's a unit up falls
};

struct VSOutput {
    float2 world : TEXCOORD0;
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    const float4 p = float4(moved(input, (uint)u_figure.x).pos, 1.0);
    const float up = max(dot(u_rowZ, p) - u_figure.y, 0.0);
    o.world = float2(dot(u_rowX, p), dot(u_rowY, p)) + up * u_figure.zw;
    const float3 d = float3(o.world, u_figure.y) - u_eye.xyz;
    const float across = d.y * u_turn.x - d.x * u_turn.y;
    const float depth = d.x * u_turn.x + d.y * u_turn.y;
    o.pos = float4(across * u_turn.z, depth * u_clip.x + d.z * u_clip.y, depth * u_clip.z + u_clip.w, depth);
    return o;
}
