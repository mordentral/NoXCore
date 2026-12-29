// The bed under the 3D view's water, as it's seen through the surface, with the depth it's at: what swims stands before it.
#include "view3d_water_common.hlsli"

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
    float depth : SV_Depth;
};

PSOutput main(PSInput input)
{
    const float2 at = u_place.xy + input.v_uv.xy * u_place.z;
    if (u_floor.Sample(u_sampler, input.v_uv.xy).a >= kCut + 0.15) { // (a little under the floor's edge: no gap)
        discard;
    }
    const float3 p = meetsBed(at, normalize(float3(at, 0.0) - u_eye.xyz));
    PSOutput o;
    o.colour = float4(litFloor(bedColour(p), input.v_clip) * input.v_color.rgb + u_fog.rgb * input.v_uv.z, 1.0);
    o.glow = float4(0.0, 0.0, 0.0, 1.0);
    const float ahead = dot(p.xy - u_eye.xy, u_view.xy) + 0.2; // (behind the floor where the two meet)
    o.depth = saturate(u_view.z + u_view.w / max(ahead, 1.0));
    return o;
}
