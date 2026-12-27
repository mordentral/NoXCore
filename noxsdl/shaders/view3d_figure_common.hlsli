// A character's vertex moved by its joints (view3d_figures.cpp): four rows a joint, its matrix's three (the model's
// space at rest to where it is now) and how much of an arm it is.
StructuredBuffer<float4> u_joints : register(t0, space0);

struct VSInput {
    float3 pos : TEXCOORD0;
    float4 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    uint4 joints : TEXCOORD3;
    float4 weights : TEXCOORD4;
};

struct Moved {
    float3 pos, normal;
    float arm;
};

Moved moved(VSInput input, uint first)
{
    float4 x = 0, y = 0, z = 0;
    Moved o;
    o.arm = 0;
    for (uint i = 0; i < 4; ++i) {
        const uint at = first + input.joints[i] * 4;
        const float w = input.weights[i];
        x += u_joints[at] * w;
        y += u_joints[at + 1] * w;
        z += u_joints[at + 2] * w;
        o.arm += u_joints[at + 3].x * w;
    }
    const float4 p = float4(input.pos, 1.0);
    o.pos = float3(dot(x, p), dot(y, p), dot(z, p));
    o.normal = float3(dot(x.xyz, input.normal.xyz), dot(y.xyz, input.normal.xyz), dot(z.xyz, input.normal.xyz));
    return o;
}
