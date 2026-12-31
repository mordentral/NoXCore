// A model pack's pictures kept in two (view3d_pack.hpp's Texture::kInTwo) put together again. The second's blue says
// there's one: the white pixel stands in for it where the picture is whole, and what has two channels reads blue as 0.

// `first`: how bright it is, `second`: red - blue and green - (red + blue) / 2, each halved about 128.
float3 togetherColour(float3 first, float3 second)
{
    if (second.b > 0.5) {
        return first;
    }
    const float2 way = (second.rg - 128.0 / 255.0) * 2.0;
    const float middle = first.r - way.y * 0.5; // (red + blue) / 2
    return saturate(float3(middle + way.x * 0.5, middle + way.y, middle - way.x * 0.5));
}

// A normal picture's soft shade, its third channel or a picture of its own.
float togetherShade(float3 first, float3 second)
{
    return second.g > 0.5 ? first.b : second.r;
}
