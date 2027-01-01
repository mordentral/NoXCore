// Third person: what stands between the camera and ourselves isn't drawn where it would hide us (view3d_third.cpp's
// seeThrough). From the camera that's what is nearer than we are within our own outline, a line from head to foot with
// some room round it; its edge goes by a pattern, so there's nothing to sort.
//
// `body`: the line on the screen, in pixels (head, foot). `room`: how far round it at the head and at the foot; the depth
// from which on all is drawn; 1 when there's anything to see through. `close`: what's nearer the camera than that depth
// isn't drawn at all, nor all of it before this one (a statue it stands beside; 0: nothing so).
bool seenThrough(float4 pos, float4 body, float4 room, float2 close)
{
    if (room.w < 0.5 || pos.z >= room.z) {
        return false;
    }
    const float grain = frac(52.9829189 * frac(dot(pos.xy, float2(0.06711056, 0.00583715))));
    if (pos.z < close.y && smoothstep(close.x, close.y, pos.z) <= grain) {
        return true;
    }
    const float2 along = body.zw - body.xy, from = pos.xy - body.xy;
    const float t = saturate(dot(from, along) / max(dot(along, along), 1.0));
    const float off = length(from - along * t) / lerp(room.x, room.y, t);
    return smoothstep(1.0, 0.7, off) > grain;
}
