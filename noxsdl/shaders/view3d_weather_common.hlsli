// The 3D view's rain and snow (view3d_weather.cpp), shared by its two shaders.
struct VSOutput {
    float2 at : TEXCOORD0;                    // the place on the quad, -1 to 1 (a streak's y: 1 where it's going)
    nointerpolation float3 more : TEXCOORD1;  // x: 0 a drop, 1 its splash, 2 a flake, 3 a mote, 4 a gust; y: how much of it there is; z: how old, 0-1
    nointerpolation float2 light : TEXCOORD2; // its place on the lights' sum
    float depth : TEXCOORD3;
    float4 pos : SV_Position;
};
