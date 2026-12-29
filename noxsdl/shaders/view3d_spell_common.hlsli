// The 3D view's spells and the like (view3d_spells.cpp), shared by its two shaders: a layer of one is a number of
// quads, each worked out from its number and the thing's age or the clock.
static const float kRound = 64.0; // the clock goes round so often, seconds (view3d_spells.cpp's)
static const float kTau = 6.2831853;

struct VSOutput {
    float2 at : TEXCOORD0;                    // the place on the quad, -1 to 1 (up: 1)
    nointerpolation float4 colour : TEXCOORD1;
    nointerpolation float4 more : TEXCOORD2;  // x: how it's drawn; y: its noise's place; z: over how far it sinks into things; w: how old, 0-1
    nointerpolation float4 inner : TEXCOORD3; // its colour deep inside; w: how much of it shines by itself
    nointerpolation float ragged : TEXCOORD5;
    float depth : TEXCOORD4;
    float4 pos : SV_Position;
};
