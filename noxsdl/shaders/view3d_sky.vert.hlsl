// The 3D view's sky (view3d_sky_pass.cpp): one triangle over the whole view, as far away as anything can be, so only
// what nothing stands before is drawn.
struct VSOutput {
    float2 at : TEXCOORD0; // the place in the view, -1 to 1 (up: 1)
    float4 pos : SV_Position;
};

VSOutput main(uint id : SV_VertexID)
{
    VSOutput o;
    o.at = float2(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0);
    o.pos = float4(o.at, 1.0, 1.0);
    return o;
}
