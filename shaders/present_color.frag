#version 460
layout(rgba8, set = 0, binding = 0) readonly uniform image2D rendered;
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
void main() {
    ivec2 size = imageSize(rendered);
    vec2 p = uv * vec2(size);
    // One load at native size. Magnify the resolved image only, keeping
    // filtering out of the ray, splat and capture paths.
    if (all(greaterThan(fwidth(p), vec2(.9999)))) {
        color = imageLoad(rendered, min(ivec2(gl_FragCoord.xy), size - 1));
        return;
    }
    p = clamp(p - .5, vec2(0.), vec2(size - 1));
    ivec2 a = ivec2(p), b = min(a + 1, size - 1);
    vec2 w = fract(p);
    color = mix(mix(imageLoad(rendered, a), imageLoad(rendered, ivec2(b.x, a.y)), w.x),
                mix(imageLoad(rendered, ivec2(a.x, b.y)), imageLoad(rendered, b), w.x), w.y);
}
