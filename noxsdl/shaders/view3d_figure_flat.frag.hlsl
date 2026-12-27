// The 3D view's characters without dynamic shadows (view3d_figures.cpp): the dark of one's shadow on the floor.
//
// Whatever lies over itself in it darkens the floor once: the depth is the floor's at this pixel, worked out from the
// pixel alone, so it's the very same for all that's drawn there, and only what's nearer than what's there is drawn.
cbuffer Params : register(b0, space3)
{
    float4 u_eye;  // x, y; the fog's end and length
    float4 u_clip; // the view's: depth and up to clip y; depth to clip z (times x, plus y)
    float4 u_flat; // the floor's height from the eye, the view's height in pixels, how dark
};

struct PSInput {
    float2 world : TEXCOORD0;
    float4 pos : SV_Position;
};

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
    float depth : SV_Depth;
};

PSOutput main(PSInput input)
{
    const float below = 1.0 - 2.0 * input.pos.y / u_flat.y - u_clip.x;
    if (below > -1e-5) {
        discard;
    }
    PSOutput o;
    o.depth = saturate(u_clip.z + u_clip.w * below / (u_flat.x * u_clip.y));
    const float left = saturate((u_eye.z - length(u_eye.xy - input.world)) / u_eye.w);
    o.colour = o.glow = float4(0.0, 0.0, 0.0, u_flat.z * left);
    return o;
}
