// The 3D view's lava (view3d_lava.frag, view3d_model.frag): the game's own lava floor, laid out as the
// maps lay its tiles (a picture that repeats), in two layers that drift past each other. Whichever is
// brighter at a point shows, so the bright cracks of both run over the darker crust; and each is pushed
// about a little by a slow third, so that it creeps rather than slides.

// The way things that shine by themselves are kept for the halo round them (as the 2D view's bloom takes
// its bright parts: bloom_bright.frag.hlsl).
float3 brightPart(float3 c)
{
    return c * saturate((max(c.r, max(c.g, c.b)) - 0.78) / 0.22);
}

// The light lava has: the map's, but never less than `least` of its own; in the map's light's colour, as the game's lava is.
float3 lavaLight(float3 light, float least)
{
    const float most = max(light.r, max(light.g, light.b));
    return max(light, (light + 0.03) / (most + 0.03) * least);
}

float brightness(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}

// Lava at `p` (units along its surface). `drift`: how far each layer has gone (in pictures); `more`: x pictures a
// unit, zw the third's drift. `shine`: how much of it is bright crack rather than crust.
float3 lavaAt(Texture2D picture, SamplerState repeated, float2 p, float4 drift, float4 more, out float shine)
{
    const float2 a = p * more.x;
    // (Turned by a 3-4-5 triangle's angle: no row of one ever lies along the other's.)
    const float2 b = float2(a.x * 0.6 - a.y * 0.8, a.x * 0.8 + a.y * 0.6);
    const float2 push = (picture.SampleBias(repeated, b * 0.5 + more.zw, 3.0).gr - float2(0.42, 0.9)) * float2(0.16, 0.24);
    const float3 one = picture.Sample(repeated, a + drift.xy + push).rgb;
    const float3 two = picture.Sample(repeated, b + drift.zw - push.yx).rgb;
    const float3 c = lerp(one, two, smoothstep(-0.12, 0.12, brightness(two) - brightness(one)));
    shine = smoothstep(0.42, 0.68, brightness(c));
    return c;
}
