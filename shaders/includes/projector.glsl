// Perspective slide shared by direct illumination and photon emission.
// Projectors use light types 3 (solid), 4 (grid) and 5 (stripes).
const uint PROJECTOR = 3u;
// optics.xy are half-width and half-height at unit distance. Pitch is
// measured in degrees from the downward axis toward negative Z.
vec3 tiltBeam(vec3 ray, float pitch) {
    float a = radians(pitch);
    ray.yz = mat2(cos(a), sin(a), -sin(a), cos(a)) * ray.yz;
    return ray;
}
float projection(vec3 ray, uint type, vec3 optics) {
    ray = tiltBeam(ray, -optics.z);
    vec2 apertureScale = optics.xy;
    if (ray.y >= 0.) return 0.;
    vec2 uv = ray.xz / (-ray.y * apertureScale);
    float aperture = 1. - smoothstep(.975, 1., max(abs(uv.x), abs(uv.y)));
    if (type == PROJECTOR) return aperture;
    vec2 line = abs(fract(uv * vec2(5., 4.) + .5) - .5);
    float distanceToLine = type == PROJECTOR + 2u ? line.x : min(line.x, line.y);
    return aperture * mix(2.5, .42, smoothstep(.045, .085, distanceToLine));
}

// Projected side and one cap of a vertical cylinder, viewed along d.
vec2 filamentArea(vec3 d, float radius, float height) {
    return vec2(2.*radius*height*length(d.xz), 3.14159265*radius*radius*abs(d.y));
}
