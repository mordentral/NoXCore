// The 3D view's models (view3d_store.cpp): a vertex of a mesh stood in the world by its instance's
// matrix, then into the view (the look up and down a shear, as the rest of the 3D view has it:
// View3D::drawDepth).
#include "view3d_cloth.hlsli"

cbuffer View : register(b0, space1)
{
    float4 u_eye;  // x, y, height; w: the clock, seconds (it goes round after a whole number)
    float4 u_turn; // the view's cosine and sine; z: across to clip space
    float4 u_clip; // depth and up to clip y; depth to clip z (times x, plus y)
};

struct VSInput {
    float3 pos : TEXCOORD0;
    float4 normal : TEXCOORD1; // w: cloth in the wind (view3d_pack.hpp), 0: it isn't
    float2 uv : TEXCOORD2;
    // The instance: the model's space to the world's (x, y on the map, height), a row each.
    float4 rowX : TEXCOORD3;
    float4 rowY : TEXCOORD4;
    float4 rowZ : TEXCOORD5;
    float4 look : TEXCOORD6; // x: alpha, yzw: its light instead of the map's (under 0: the map's)
    float shine : TEXCOORD7; // how strongly what shines of it does
    float4 clothDye : TEXCOORD8;
    float4 dye : TEXCOORD9; // (all but the cloth's)
    float2 columns : TEXCOORD10; // the places on the map, west to east, it's drawn between
};

struct VSOutput {
    float2 uv : TEXCOORD0;
    float3 world : TEXCOORD1;
    float3 normal : TEXCOORD2;
    nointerpolation float4 look : TEXCOORD3;
    nointerpolation float shine : TEXCOORD4;
    nointerpolation float3 dye : TEXCOORD5;
    nointerpolation float2 columns : TEXCOORD6;
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    float4 p = float4(input.pos, 1.0);
    const float cloth = round(input.normal.w * 127.0);
    o.dye = cloth > 0.0 ? input.clothDye.rgb : input.dye.rgb;
    if (cloth > 0.0) {
        p.xz += waved(cloth, input.pos.y, input.rowX.w, input.rowY.w, u_eye.w);
    }
    o.world = float3(dot(input.rowX, p), dot(input.rowY, p), dot(input.rowZ, p));
    const float3 n = input.normal.xyz;
    o.normal = float3(dot(input.rowX.xyz, n), dot(input.rowY.xyz, n), dot(input.rowZ.xyz, n));
    o.uv = input.uv;
    o.look = input.look;
    o.shine = input.shine;
    o.columns = input.columns;
    const float2 d = o.world.xy - u_eye.xy;
    const float across = d.y * u_turn.x - d.x * u_turn.y;
    const float depth = d.x * u_turn.x + d.y * u_turn.y;
    const float up = o.world.z - u_eye.z;
    o.pos = float4(across * u_turn.z, depth * u_clip.x + up * u_clip.y, depth * u_clip.z + u_clip.w, depth);
    return o;
}
