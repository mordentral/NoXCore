// The 3D view's shadow maps (view3d_shadows.cpp): a model's vertex, stood in the world by its instance's
// matrix (view3d_model.vert), as the light sees it.
#include "view3d_cloth.hlsli"

cbuffer Light : register(b0, space1)
{
    float4 u_x, u_y, u_z, u_w; // the world to the light's clip space, a row each
    float4 u_clock;            // x: the clock cloth waves by, seconds; under 0: it's still
};

struct VSInput {
    float3 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 rowX : TEXCOORD2;
    float4 rowY : TEXCOORD3;
    float4 rowZ : TEXCOORD4;
    float4 normal : TEXCOORD5; // w: cloth (view3d_pack.hpp)
};

struct VSOutput {
    float2 uv : TEXCOORD0;
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    float4 p = float4(input.pos, 1.0);
    const float cloth = round(input.normal.w * 127.0);
    if (cloth > 0.0 && u_clock.x >= 0.0) {
        p.xz += waved(cloth, input.pos.y, input.rowX.w, input.rowY.w, u_clock.x);
    }
    const float4 at = float4(dot(input.rowX, p), dot(input.rowY, p), dot(input.rowZ, p), 1.0);
    o.uv = input.uv;
    o.pos = float4(dot(u_x, at), dot(u_y, at), dot(u_z, at), dot(u_w, at));
    return o;
}
