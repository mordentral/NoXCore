// Dynamic shadows' relief (relief.cpp): how much brighter or darker than the one light it was drawn in each pixel of a
// picture is, by which way the thing's surface faces there and where the light comes from. Half of it, for a blend that
// doubles it.
//   v_color  rg: twice the picture's size (texels), and kOff, and where the pixel is in the picture, 0-1
//            b: how high it is over the line on the floor the thing stands on, world units
//            a: twice what it's of (Relief::Kind; 8 more: a piece of something; and 16 times the cell across a wall's is
//            in, or how bright the one light is), and kOff, and its alpha

Texture2D u_texture : register(t0, space2); // the picture
Texture2D u_light : register(t1, space2);   // light_way's three
Texture2D u_across : register(t2, space2);
Texture2D u_down : register(t3, space2);
Texture2D u_bounce : register(t4, space2);  // the light bounced off the floor (bounce.frag.hlsl's)
Texture2D u_who : register(t5, space2);     // which thing is where (relief_who's)
SamplerState u_sampler : register(s0, space2);
SamplerState u_lightSampler : register(s1, space2);
SamplerState u_acrossSampler : register(s2, space2);
SamplerState u_downSampler : register(s3, space2);
SamplerState u_bounceSampler : register(s4, space2);
SamplerState u_whoSampler : register(s5, space2);

cbuffer Relief : register(b0, space3)
{
    float4 u_view;     // the world's place and size the light covers
    float4 u_ambient;  // the map's own light; w, the zoom
    float4 u_strength; // of what stands, walls, the floor, what lies on it
    float4 u_given;    // the world's place and size the bounced light covers; size 0: there's none
};

struct PSInput {
    float4 v_color : TEXCOORD0; // as SDL's vertex shader names them
    float2 v_uv : TEXCOORD1;
    float4 v_position : SV_Position;
};

static const float3 kBright = float3(0.3, 0.59, 0.11);
static const float kOff = 0.5;
static const float kCell = 23.0;   // a wall's cell, world units
static const float kOut = 8.0;
static const float kFlame = 45.0;  // about how high lights are
static const int kTaps = 36;       // round a pixel, in a spiral, so that no two cross a straight edge at once
static const float kRound = 11.0;  // and how far out, world units
static const float kEased = 0.7;   // (as fx_light_shadow's)
static const float kLeast = 0.45;  // the darkest and the brightest a pixel gets, of what it was
static const float kMost = 1.7;
static const float kColour = 0.75; // how much of the light's own colour a slope shows
static const float kRounded = 0.72; // how much of what's rounded faces the way the whole does, on average
static const float kOurSide = 0.7; // how much brighter what stands is for a light on the side of it we see
                                   // (none darker for one behind it: it'd be hard to see)
static const float kGiven = 0.5;   // how much light things and walls get off the floor, and how much of its colour
static const float kGivenColour = 0.5;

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

float4 main(PSInput input) : SV_Target0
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
    [branch] if (cover < 0.004) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    [branch] if (kind == 0) {
        return float4(0.5, 0.5, 0.5, cover);
    }
    const float unit = max(max(abs(across.x), abs(across.y)) * u_ambient.w, 0.25);
    const bool wall = kind >= 4;
    // Which way the surface faces, on the screen: across, down and towards us.
    float2 slope = fall(p, max(0.7 * unit, 0.75)) * 0.45 + fall(p, max(2.0 * unit, 1.5)) * 0.6;
    if (kind <= 2) {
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
    // The same in the world (x across, y towards us, z up), less how the thing as a whole does.
    float3 faces;
    float3 turned;
    float strength;
    if (wall) {
        const float3 along = kind == 4 ? float3(0.707, -0.707, 0.0) : kind == 5 ? float3(0.707, 0.707, 0.0) : float3(1.0, 0.0, 0.0);
        faces = kind == 4 ? float3(0.707, 0.707, 0.0) : kind == 5 ? float3(-0.707, 0.707, 0.0) : float3(0.0, 1.0, 0.0);
        turned = along * n.x + float3(0.0, 0.0, -1.0) * n.y + faces * n.z;
        strength = u_strength.y;
    } else if (kind == 1) {
        faces = float3(0.0, 0.707, 0.707); // (seen from above at a slant)
        turned = float3(1.0, 0.0, 0.0) * n.x + float3(0.0, 0.707, -0.707) * n.y + faces * n.z;
        strength = u_strength.x;
    } else {
        faces = float3(0.0, 0.0, 1.0);
        turned = n;
        strength = kind == 3 ? u_strength.z : u_strength.w;
    }
    // (Of what's rounded, how it does on average: less than its front does all over, or a thing lit from our side would be
    // darker for it and one lit from behind brighter.)
    const float3 more = turned - faces * (kind <= 2 ? kRounded : 1.0);
    // The light where it stands.
    const float2 world = u_view.xy + input.v_position.xy / u_ambient.w;
    const float high = kind == 1 || wall ? max(input.v_color.b, 0.0) : 0.0;
    float2 base = world + float2(0.0, high);
    if (wall) {
        // (A little out from it, on the side we see.)
        base += faces.xy * kOut;
    }
    const float2 where = (base - u_view.xy) / u_view.zw;
    float4 light = u_light.SampleLevel(u_lightSampler, where, 0.0);
    float3 lx = u_across.SampleLevel(u_acrossSampler, where, 0.0).rgb;
    float3 ly = u_down.SampleLevel(u_downSampler, where, 0.0).rgb;
    if (kind == 1 || kind == 2) {
        // (What's in something's shadow gets less than the light there is.)
        const float gets = saturate((float(what >> 4) / 255.0 - dot(u_ambient.rgb, kBright)) / max(dot(shown(light.rgb) - u_ambient.rgb, kBright), 0.03));
        light *= gets;
        lx *= gets;
        ly *= gets;
    }
    // (Up there it comes less from above, and past the flames' height from below.)
    const float steep = light.a / max(dot(light.rgb, kBright), 1e-4);
    const float3 lz = light.rgb * steep * max(1.0 - high / kFlame, -0.6);
    const float3 gain = lx * more.x + ly * more.y + lz * more.z + (kind == 1 ? kOurSide * max(ly, 0.0) : 0.0);
    // (The map's own light comes from all round, a little more of it from above.)
    const float3 own = u_ambient.rgb * more.z * 0.25;
    float3 factor = 1.0 + strength * (gain + own) / max(u_ambient.rgb + light.rgb, 0.03);
    [branch] if (wall) {
        // The piece has the light at its middle all over: along it, what's there; and up and down, a pool round the flames.
        const float middle = (float(what >> 4) + 0.5) * kCell;
        const float lean = kind == 4 ? -1.0 : kind == 5 ? 1.0 : 0.0;
        const float2 there = where + float2(middle - world.x, lean * (middle - world.x)) / u_view.zw;
        const float3 middles = shown(u_light.SampleLevel(u_lightSampler, there, 0.0).rgb);
        factor *= clamp(max(shown(light.rgb), 1e-3) / max(middles, 1e-3), 0.5, 1.6);
        const float off = (high - kFlame) / kFlame;
        const float3 share = light.rgb / max(u_ambient.rgb + light.rgb, 0.03);
        factor *= 1.0 + share * steep * (0.3 - 0.55 * min(off * off, 1.5));
    }
    [branch] if (u_given.z > 0.0 && kind != 3) {
        // The floor has had its own. It comes from below: the most of it low down.
        const float3 given = u_bounce.SampleLevel(u_bounceSampler, (base - u_given.xy) / u_given.zw, 0.0).rgb;
        const float one = wall ? dot(shown(light.rgb), kBright) : float(what >> 4) / 255.0;
        factor += lerp(dot(given, kBright), given, kGivenColour) * kGiven * saturate(1.15 - high / 110.0) / max(one, 0.05);
    }
    // (Its colours stay near the picture's own, and it nears the brightest slowly, or wood by a fire is orange.)
    factor = lerp(dot(factor, kBright), factor, kColour);
    const float room = kMost - 1.0;
    factor = min(factor, 1.0) + room * (1.0 - exp(-max(factor - 1.0, 0.0) / room));
    return float4(clamp(factor, kLeast, kMost) * 0.5, cover);
}
