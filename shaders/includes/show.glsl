// Views of the insides of the renderer, chosen with RAY_SHOW. The names and
// what each color means are in src/apps/ray/show.h. The number is fixed when a
// pipeline is made, so the ordinary picture pays nothing for them.
layout(constant_id = 20) const uint show = 0u;
const uint showBlocks = 1u, showDetail = 2u, showTiles = 3u, showRays = 4u, showShadows = 5u, showDepth = 6u, showFocus = 7u;

// Green, yellow, orange, red, magenta, violet, blue.
const vec3 showRamp[7] = vec3[](vec3(.22,.78,.32),vec3(.96,.86,.20),vec3(1.,.55,.10),vec3(.92,.20,.15),vec3(.92,.32,.75),vec3(.54,.36,.96),vec3(.15,.52,1.));
vec3 rampHue(float x) {
    x = clamp(x,0.,5.999);
    int i = int(x);
    return mix(showRamp[i],showRamp[i+1],x-float(i));
}
// The color says what the view is about, the picture only how bright it is.
vec3 shown(vec3 hue, vec3 picture) { return hue*(.3+.7*dot(picture,vec3(.299,.587,.114))); }
