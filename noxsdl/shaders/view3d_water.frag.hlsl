// The surface of the 3D view's water: the floor's own picture of it, over what's in it, the thicker the more water is
// between. From above bed and surface at once.
#include "view3d_water_common.hlsli"

struct PSOutput {
    float4 colour : SV_Target0;
    float4 glow : SV_Target1;
};

PSOutput main(PSInput input)
{
    const float4 there = u_floor.Sample(u_sampler, input.v_uv.xy);
    if (there.a >= 0.996) {
        discard; // (round the hole's edge the floor's half there: made whole here)
    }
    const float2 at = u_place.xy + input.v_uv.xy * u_place.z;
    const float3 way = float3(at, 0.0) - u_eye.xyz;
    const float distance_ = length(way);
    const float3 surface = litFloor(there.rgb, input.v_clip) * input.v_color.rgb + u_fog.rgb * input.v_uv.z;
    PSOutput o;
    if (u_place.w > 0.5) {
        const float3 p = meetsBed(at, way / distance_);
        const float3 bed = litFloor(bedColour(p), input.v_clip);
        // (Less of the bed: the 2D view's water is as light as its surface.)
        const float a = lerp(1.0, murk(length(p - float3(at, 0.0))), 0.45 * fromEdge(at, there.a));
        o.colour = float4(lerp(bed, surface, a), 1.0);
    } else {
        const float ahead = dot(way.xy, u_view.xy);
        const float world = u_view.w / (u_world.Load(int3(int2(input.pos.xy), 0)).r - u_view.z);
        if (world < ahead - 0.05 - 0.0005 * ahead) {
            discard; // (something stands before it)
        }
        const float a = lerp(1.0, murk((world - ahead) / max(ahead, 1.0) * distance_), fromEdge(at, there.a));
        o.colour = float4(surface * a, a);
    }
    o.glow = float4(0.0, 0.0, 0.0, o.colour.a);
    return o;
}
