// A light's row in u_table (light_shadow.hpp), and how much of the light is left at a place: what the shaders that draw
// lights share. (Texture2D u_table first.)

static const float kFalloff = 961.0 * 66.0 / 65536.0; // (as fx_light's)
static const float kThreshold = 4.0;
static const float kRays = 512.0;
static const float kTurn = 6.28318530718;

// A light's amount at `q` from it, in its own radii, before any wall.
float amountAt(float numerator, float2 q)
{
    return max(numerator / (1.0 + kFalloff * dot(q, q)) - kThreshold, 0.0) / 32.0;
}

// A ray's number for an offset from the light `d` long.
float rayAt(float2 q, float d)
{
    return (d > 1e-5 ? atan2(q.y, q.x) : 0.0) / kTurn * kRays - 0.5;
}

// So much of a light, brighter where it's weak (LightMap::amountAt).
float lifted(float amount, float lift)
{
    const float weak = 1.0 - amount;
    return amount * (1.0 + lift * weak * weak * weak);
}

// How much of the light the walls let by, `d` along a ray.
float wallLeft(int row, float ray, float d)
{
    const float middle = floor(ray + 0.5);
    float wall = 0.0, walls = 0.0;
    for (int i = -1; i <= 1; ++i) {
        const float narrow = max(0.0, 1.5 - abs(middle + float(i) - ray));
        const float4 t = u_table.Load(int3((int)(middle + float(i) + kRays) & 511, row, 0));
        wall += narrow * (d < t.r ? lerp(1.0, t.a, saturate(d * 4.0 - 0.5)) : 0.0);
        walls += narrow;
    }
    return wall / walls;
}
