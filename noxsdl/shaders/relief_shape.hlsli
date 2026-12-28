// Which way each pixel of a picture faces, for the looks that light them one by one (relief.frag.hlsl, shine.frag.hlsl): as
// its brightness falls, what's brighter than round it being taken to stand out, and a thing rounded towards its outline.
// Before it: u_texture, u_sampler, u_who, u_ambient (the map's own light; w, the zoom) and PSInput.

static const float3 kBright = float3(0.3, 0.59, 0.11);
static const float kOff = 0.5;
static const float kCell = 23.0;   // a wall's cell, world units
static const float kOut = 8.0;
static const float kFlame = 45.0;  // about how high lights are
static const int kTaps = 36;       // round a pixel, in a spiral, so that no two cross a straight edge at once
static const float kRound = 11.0;  // and how far out, world units
static const float kEased = 0.7;   // (as fx_light_shadow's)

float3 eased(float3 x)
{
    const float3 most = 1.0 - (1.0 - kEased) * exp((kEased - max(x, kEased)) / (1.0 - kEased));
    return float3(x.r < kEased ? x.r : most.r, x.g < kEased ? x.g : most.g, x.b < kEased ? x.b : most.b);
}

// The light as a sprite shows it, of the lights' sum.
float3 shown(float3 light)
{
    const float3 room = max(1.0 - u_ambient.rgb, 1e-3);
    const float3 x = light / room;
    return min(u_ambient.rgb + room * eased(x), 1.0);
}

static float2 g_low, g_high, g_size; // the picture's place on its page, texels, and the page's size

float4 at(float2 p)
{
    return u_texture.SampleLevel(u_sampler, clamp(p, g_low + 0.5, g_high - 0.5) / g_size, 0.0);
}

float brightAt(float2 p)
{
    const float4 c = at(p);
    return dot(c.rgb, kBright) * c.a;
}

float coverAt(float2 p)
{
    return all(p > g_low) && all(p < g_high) ? at(p).a : 0.0;
}

// Which thing is there (relief_who's number); past the view's edge, as at it.
float whoAt(float2 pixel)
{
    float2 size;
    u_who.GetDimensions(size.x, size.y);
    return u_who.Load(int3((int2)clamp(pixel, 0.0, size - 1.0), 0)).r;
}

// The way the picture's brightness falls round `p`, `r` texels each way, for how bright it is there.
float2 fall(float2 p, float r)
{
    const float left = brightAt(p - float2(r, 0.0)), right = brightAt(p + float2(r, 0.0));
    const float up = brightAt(p - float2(0.0, r)), down = brightAt(p + float2(0.0, r));
    return float2(left - right, up - down) / (0.25 * (left + right + up + down) + 0.12);
}

struct Shape {
    int what, kind;    // what the corners say it's of (relief.frag.hlsl), and Relief::Kind
    bool wall;
    float cover;       // how much of the pixel it covers; less than 0.004: nothing else here is good
    float2 place;      // where it is on its page, texels
    float3 faces;      // the way the thing as a whole faces in the world: x across, y towards us, z up
    float3 turned;     // and the pixel
};

Shape shapeOf(PSInput input)
{
    const int what = (int)floor(input.v_color.a * 0.5);
    const float alpha = input.v_color.a - 2.0 * float(what) - kOff;
    const int kind = what & 7;
    const bool piece = (what & 8) != 0;
    float2 pageSize;
    u_texture.GetDimensions(pageSize.x, pageSize.y);
    g_size = pageSize;
    const float2 picture = floor(input.v_color.rg * 0.5);
    const float2 part = input.v_color.rg - 2.0 * picture - kOff;
    const float2 p = input.v_uv * pageSize;
    g_low = round(p - part * picture);
    g_high = g_low + picture;
    const float cover = at(p).a * alpha;
    // (Texels a world unit: how fast the picture goes by on the screen.)
    const float2 across = float2(ddx(p.x), ddy(p.y));
    const bool wall = kind >= 4 && kind <= 6;
    Shape shape;
    shape.what = what;
    shape.kind = kind;
    shape.wall = wall;
    shape.cover = cover;
    shape.place = p;
    shape.faces = float3(0.0, 0.0, 1.0);
    shape.turned = shape.faces;
    [branch] if (cover < 0.004 || kind == 0) {
        return shape;
    }
    const float unit = max(max(abs(across.x), abs(across.y)) * u_ambient.w, 0.25);
    // Which way the surface faces, on the screen: across, down and towards us.
    float2 slope = fall(p, max(0.7 * unit, 0.75)) * 0.45 + fall(p, max(2.0 * unit, 1.5)) * 0.6;
    if (kind <= 2 || kind == 7) {
        // Rounded towards its outline; not where the next piece of the same thing goes on. (0: no thing's number, as where
        // its outline is soft.)
        float2 out_ = 0.0;
        const float mine = piece ? whoAt(input.v_position.xy) : 0.0;
        for (int i = 0; i < kTaps; ++i) {
            float s, c;
            sincos(float(i) * 2.39996323, s, c);
            const float r = sqrt((float(i) + 0.5) / float(kTaps));
            float covered = coverAt(p + float2(c, s) * r * kRound * unit);
            [branch] if (mine > 0.0 && covered < 1.0) {
                const float2 there = input.v_position.xy + float2(c, s) * r * kRound * u_ambient.w;
                covered = abs(whoAt(there) - mine) < 0.002 ? 1.0 : covered;
            }
            out_ -= float2(c, s) * covered * (1.4 - r);
        }
        slope += out_ * (kind == 1 ? 9.0 : 4.0) / float(kTaps);
    }
    const float3 n = normalize(float3(slope, 1.0));
    // The same in the world (x across, y towards us, z up), and how the thing as a whole does.
    float3 faces;
    float3 turned;
    if (wall || kind == 7) {
        const float3 along = kind == 4 ? float3(0.707, -0.707, 0.0) : kind == 5 ? float3(0.707, 0.707, 0.0) : float3(1.0, 0.0, 0.0);
        faces = kind == 4 ? float3(0.707, 0.707, 0.0) : kind == 5 ? float3(-0.707, 0.707, 0.0) : float3(0.0, 1.0, 0.0);
        turned = along * n.x + float3(0.0, 0.0, -1.0) * n.y + faces * n.z;
    } else if (kind == 1) {
        faces = float3(0.0, 0.707, 0.707); // (seen from above at a slant)
        turned = float3(1.0, 0.0, 0.0) * n.x + float3(0.0, 0.707, -0.707) * n.y + faces * n.z;
    } else {
        faces = float3(0.0, 0.0, 1.0);
        turned = n;
    }
    shape.faces = faces;
    shape.turned = turned;
    return shape;
}
