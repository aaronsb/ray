#version 460
layout(location=0) flat in vec4 ends;
layout(location=1) flat in uvec4 style;
layout(location=0) out vec4 color;
bool ink(ivec2 p) {
    if (p.x < 0 || p.y < 0 || p.x >= 5 || p.y >= 9) return false;
    int bit = p.y * 5 + 4 - p.x;
    return ((style[1 + bit/32] >> (bit%32)) & 1u) != 0;
}
void main() {
    vec2 p = gl_FragCoord.xy - ends.xy;
    float body, shade;
    if (style.w != 0) {
        ivec2 at = ivec2(floor(p));
        body = ink(at / int(style.w)) && all(greaterThanEqual(at,ivec2(0))) ? 1 : 0;
        shade = 0;
        for (int y=-1; y<=1; ++y)
            for (int x=-1; x<=1; ++x)
                if (ink(ivec2(floor((p + vec2(x,y)) / float(style.w))))) shade = .8;
    } else {
        vec2 d = ends.zw - ends.xy;
        float r = length(p - d * clamp(dot(p,d)/max(.0001, dot(d,d)),0,1));
        body = clamp(1.15-r, 0, 1);
        shade = .64 * clamp(2.1-r, 0, 1);
    }
    vec3 tint = style.x == 2u ? vec3(1,.46,.23) : style.x == 3u ? vec3(.59,.76,.88) : vec3(.92,.95,.99);
    float opacity = style.x == 3u ? .44 : style.x == 0u ? .55 : 1;
    color = vec4(tint * body, body + shade*(1-body)) * opacity;
}
