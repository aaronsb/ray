// Lakes and the waves on them, written anew for each frame. See liquid.glsl.
struct Lake {
    vec4 place; // the middle of the surface in the scene, and how far from it the surface can be
    vec4 loss;  // of light per meter, and the index of refraction
    vec4 glow;  // the color of a depth without end, and the height of the surface above the ball
};
layout(std430, binding=35) readonly buffer Liquids {
    uint lakeCount, waveCount;
    vec2 windTo;      // where the wind goes, of length 1
    vec4 waveRest;    // slope squared along and across the wind, of waves shorter than those below
    Lake lakes[8];
    vec4 waves[];     // the wave vector, the greatest slope, and the phase of now
};
