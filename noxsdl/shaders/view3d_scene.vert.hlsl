// The 3D view's depth-buffered world (view3d_gpu.cpp): positions arrive in clip space, worked out on the
// CPU (the view's shear and depth range are there); this passes them on with the colour and the
// texture coordinate (and the fog's share, beside it), which the hardware interpolates with perspective.
struct VSInput {
    float4 pos : TEXCOORD0;
    float3 uv : TEXCOORD1; // z: the fog colour's share
    float4 color : TEXCOORD2;
};

struct VSOutput {
    float4 color : TEXCOORD0;
    float4 uv : TEXCOORD1;
#ifdef SHADOWS
    float4 clip : TEXCOORD2;
#endif
    float4 pos : SV_Position;
};

VSOutput main(VSInput input)
{
    VSOutput o;
    o.pos = input.pos;
    o.uv = float4(input.uv, 0.0);
    o.color = input.color;
#ifdef SHADOWS
    o.clip = input.pos;
#endif
    return o;
}
