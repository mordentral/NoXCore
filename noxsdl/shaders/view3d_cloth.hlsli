// Cloth in the wind (view3d_model.vert, and its shadow's): how a vertex of it is moved in its model's space, across to x and
// to z. `number`: the pack's for it (view3d_pack.hpp), 0-127, 0: it isn't cloth. Waves that run out from where it hangs,
// larger with the way, each thing in its own time by its place (`x`, `y`).
float2 waved(float number, float height, float x, float y, float clock)
{
    const float way = floor(number / 32.0), far = (number - way * 32.0) / 31.0;
    const float own = frac((x + y) * 0.0137);
    const float wave = sin(6.2831853 * (frac(clock) + own - far * 0.9)) + 0.45 * sin(6.2831853 * (frac(clock * 0.625) + own * 3.0 - far * 1.7 + height * 0.01));
    float2 across;
    sincos(way * 0.78539816, across.y, across.x);
    return across * wave * far * 2.6;
}
