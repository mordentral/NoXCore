// The 3D view's flames (view3d_fire.cpp). A flame is one instance: its foot on the map, its size, its colours; every
// particle of it is worked out here from the clock alone, so there's nothing to keep or move elsewhere. The clock goes
// round every kRound seconds, and a particle is born a whole number of times in that: nothing jumps when it does.
// A particle is only where the flame is just now: its colour, and how it frays into tongues, are the whole flame's (by
// the place in that), so where many lie over each other they're one fire and no heap of discs.
static const float kRound = 64.0; // (view3d_fire.cpp's)

struct VSOutput {
    float4 at : TEXCOORD0;                       // the place on the quad, -1 to 1 (up: 1); zw: in the flame, from the middle of its foot: across in its widths, up in its heights
    nointerpolation float4 core : TEXCOORD1;     // the flame's colours, from its heart out; w: how much there is of the particle
    nointerpolation float4 body : TEXCOORD2;     // w: its age, 0-1
    nointerpolation float4 tip : TEXCOORD3;      // w: how wild the flame is: 0 a candle's, that stands still
    nointerpolation float4 more : TEXCOORD4;     // x: 0 flame, 1 spark, 2 smoke; y: its noise's place; z: over how far it sinks into things; w: how much of it the distance leaves
    nointerpolation float2 noise : TEXCOORD5;    // how many of the noise's cells the flame is wide and high
    nointerpolation float thin : TEXCOORD7;      // 1: a flame that can be seen through, redder and more torn
    float depth : TEXCOORD6;
    float4 pos : SV_Position;
};
