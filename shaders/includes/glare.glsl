// PROTOTYPE. The end of the way to the display, for a landscape: a longer curve
// for very bright light, the veil of glare, and deeper shadows.
// Up to .75 light is shown as it is. Above, each doubling gets as many steps as
// the next, up to 50, so the glow around the sun keeps its shape.
const float longWide = 29., longAll = 7.264; // so that the curve has no corner and reaches 1 at 50
float pressLong(float peak) { return peak > .75 ? min(1.,.75+.25*log(1.+longWide*(peak-.75))/longAll) : peak; }
float freeLong(float shown) { return shown > .75 ? .75+(exp(4.*(min(shown,1.)-.75)*longAll)-1.)/longWide : shown; }
float pressShort(float peak) { return peak > .75 ? .75+.25*(peak-.75)/(peak-.5) : peak; }
float freeShort(float shown) { float over = min(4.*shown-3.,.97); return over > 0. ? (.75-.5*over)/(1.-over) : shown; }
// Very bright light loses some of its color, as on film and in the eye.
vec3 pressColor(vec3 c, bool wide) {
    float peak = max(c.r,max(c.g,c.b)), to = wide ? pressLong(peak) : pressShort(peak);
    if (peak <= .75) return c;
    c *= to/peak;
    return wide ? mix(c,vec3(to),.7*smoothstep(1.,50.,peak)) : c;
}
// Half a step of the display, by pixel and frame, so that eight bits show no rings.
float dither(vec2 p, float turn) { return (fract(52.9829189*fract(dot(p,vec2(.06711056,.00583715)))+.618034*turn)-.5)/255.; }
