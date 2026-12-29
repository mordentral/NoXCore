// The 3D view's ground past the near world (view3d_far.cpp): a ring round the eye, flat on the map.
cbuffer View : register(b0, space1)
{
    float4 u_eye;  // where it's seen from: x, y, height
    float4 u_turn; // the view's cosine and sine; z: across to clip space (w of these two: the ring's middle, which is the eye's place but on the way down)
    float4 u_clip; // depth and up to clip y; depth to clip z (times x, plus y)
    float4 u_ring; // from how far off to how far; z: its spokes
};

struct VSOutput {
    float2 at : TEXCOORD0; // on the map
    float4 pos : SV_Position;
};

VSOutput main(uint id : SV_VertexID)
{
    const float turn = float(id >> 1) / u_ring.z * 6.28318531;
    // (Its sides are straight: a little further in and out, for the pixels to end it.)
    const float far = (id & 1u) ? u_ring.y * 1.001 : u_ring.x * 0.999;
    const float2 at = float2(u_eye.w, u_turn.w) + float2(cos(turn), sin(turn)) * far;
    const float2 d = at - u_eye.xy;
    VSOutput o;
    o.at = at;
    // A hair nearer than it is, along the way it's seen: over the near ground where the two meet.
    static const float kNearer = 0.998;
    const float across = (d.y * u_turn.x - d.x * u_turn.y) * kNearer;
    const float depth = (d.x * u_turn.x + d.y * u_turn.y) * kNearer;
    const float up = -u_eye.z * kNearer;
    o.pos = float4(across * u_turn.z, depth * u_clip.x + up * u_clip.y, depth * u_clip.z + u_clip.w, depth);
    return o;
}
