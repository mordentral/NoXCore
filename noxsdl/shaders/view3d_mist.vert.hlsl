// The mist in an exit (view3d_mist.cpp): the box it fills, only the sides of it that are furthest from the eye, so each
// way one looks through it is worked out once, also from inside.
cbuffer Params : register(b0, space1)
{
    float4 u_eye;   // x, y, height; w: the view's half width to clip x
    float4 u_view;  // the look's cosine and sine; depth and up to clip y
    float4 u_mouth; // the middle of the exit's mouth on the map; the way out
    float4 u_size;  // how far it goes across, one way and the other; how deep; how high
    float4 u_depth; // depth to clip z: times, plus
};

struct VSOutput {
    float3 at : TEXCOORD0; // the place in the exit: across, out, up
    float depth : TEXCOORD1;
    float4 pos : SV_Position;
};

VSOutput main(uint id : SV_VertexID)
{
    const uint side = id / 6, corner = id % 6; // (0-2: the low side across, out, up; 3-5 the high ones)
    const uint axis = side % 3;
    const bool far = side >= 3;
    const float3 low = float3(-u_size.x, 0.0, -1.0), high = float3(u_size.y, u_size.z, u_size.w);
    const float2 out_ = u_mouth.zw, across = float2(-out_.y, out_.x);
    const float2 to = u_eye.xy - u_mouth.xy;
    const float3 eye = float3(dot(to, across), dot(to, out_), u_eye.z);

    const float2 c = float2(corner == 1 || corner == 2 || corner == 4 ? 1.0 : 0.0, corner == 2 || corner == 4 || corner == 5 ? 1.0 : 0.0);
    float3 share;
    share[axis] = far ? 1.0 : 0.0;
    share[(axis + 1) % 3] = c.x;
    share[(axis + 2) % 3] = c.y;
    VSOutput o;
    o.at = lerp(low, high, share);
    const float2 d = u_mouth.xy + across * o.at.x + out_ * o.at.y - u_eye.xy;
    const float ahead = d.x * u_view.x + d.y * u_view.y, right = d.y * u_view.x - d.x * u_view.y, up = o.at.z - u_eye.z;
    o.depth = ahead;
    o.pos = float4(right * u_eye.w, ahead * u_view.z + up * u_view.w, ahead * u_depth.x + u_depth.y, ahead);
    // (A side that faces the eye: nothing.)
    if (far ? eye[axis] >= high[axis] : eye[axis] <= low[axis]) {
        o.pos = float4(0.0, 0.0, -1.0, 1.0);
    }
    return o;
}
