// The 3D view's shadow maps (view3d_shadows.cpp): something with holes, or a picture's outline. A picture's
// own painted shadow (its mask: view3d_scene.frag) isn't part of it.
cbuffer Params : register(b0, space3)
{
    float4 u_params; // x: the alpha cut-off
    float4 u_mask;   // the mask's place on the atlas (w 0: none)
    float4 u_place;  // the sprite's place in its texture, 0-1
};

Texture2D u_texture : register(t0, space2);
Texture2D u_masks : register(t1, space2);
SamplerState u_sampler : register(s0, space2);
SamplerState u_masks_sampler : register(s1, space2);

struct PSInput {
    float2 uv : TEXCOORD0;
};

void main(PSInput input)
{
    if (u_texture.Sample(u_sampler, input.uv).a < u_params.x) {
        discard;
    }
    if (u_mask.z > 0.0) {
        const float2 rel = (input.uv - u_place.xy) / u_place.zw;
        const int2 at = clamp(int2(floor(rel * u_mask.zw)), int2(0, 0), int2(u_mask.zw) - 1);
        if (u_masks.Load(int3(int2(u_mask.xy) + at, 0)).r > 0.5) {
            discard;
        }
    }
}
