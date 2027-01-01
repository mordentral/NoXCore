// The 3D view's characters (view3d_figures.cpp): moved by its joints, stood in the world, then into the view as the
// models are (view3d_model.vert).
//
// Worn layers lie a fraction of a unit apart: each one's depth counts so much nearer (`pull`), its place on the screen
// stays. Our own body is right before the eye: its arms and what they hold keep a slice of the depth before everything
// else, so they don't go into the wall we stand at, and none of it is cut off at the near plane.
#include "view3d_figure_common.hlsli"

cbuffer View : register(b0, space1)
{
    float4 u_eye;  // x, y, height
    float4 u_turn; // the view's cosine and sine; z: across to clip space; w: our own body's lens to
                   // the view's (it's seen as wide as ever, however wide the world is: View3D::ownFocal)
    float4 u_clip; // depth and up to clip y; depth to clip z (times x, plus y)
};

cbuffer Figure : register(b1, space1)
{
    float4 u_rowX, u_rowY, u_rowZ; // the model's space to the world's
    float4 u_figure;               // x: its joints' first row, y: pull, z: 1 our own, w: our own: 1 its arms alone (they're
                                   // brought up: view3d_people.cpp), else how much more its arms are pulled
};

struct VSOutput {
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float arm : TEXCOORD3; // under 0: not drawn
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    const Moved m = moved(input, (uint)u_figure.x);
    const float4 p = float4(m.pos, 1.0);
    o.world = float3(dot(u_rowX, p), dot(u_rowY, p), dot(u_rowZ, p));
    o.normal = float3(dot(u_rowX.xyz, m.normal), dot(u_rowY.xyz, m.normal), dot(u_rowZ.xyz, m.normal));
    o.uv = input.uv;
    o.arm = u_figure.z < 0.5 ? 1.0 : m.arm - 0.8 * u_figure.w;
    const float3 d = o.world - u_eye.xyz;
    const float across = d.y * u_turn.x - d.x * u_turn.y;
    const float depth = d.x * u_turn.x + d.y * u_turn.y;
    o.pos = float4(across * u_turn.z, depth * u_clip.x + d.z * u_clip.y, 0.0, depth);
    if (u_figure.z < 0.5) {
        const float pull = u_figure.y + u_figure.w * saturate(m.arm);
        const float nearer = max(depth * (1.0 - pull / max(length(d), 1.0)), 0.01);
        o.pos.z = (u_clip.z + u_clip.w / nearer) * depth;
    } else {
        const float body = max(u_clip.z + u_clip.w / max(depth - u_figure.y, 0.01), 0.01 + 0.0002 * depth);
        const float arm = 0.004 * saturate((depth - u_figure.y) / 80.0) + 0.001;
        o.pos.z = lerp(body, arm, saturate(m.arm)) * depth;
        o.pos.xy *= u_turn.w;
    }
    return o;
}
