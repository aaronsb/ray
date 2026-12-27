#version 460
#extension GL_EXT_buffer_reference : require
layout(buffer_reference, std430) readonly buffer Regions { uint palette[256]; uint indices[]; };
layout(push_constant) uniform Map {
    layout(offset=16) Regions regions;
    mat3 world;
};
layout(location=0) flat in vec4 ends;
layout(location=1) flat in uvec4 style;
layout(location=2) flat in vec2 middle;
layout(location=0) out vec4 color;
bool ink(ivec2 p) {
    if (p.x < 0 || p.y < 0 || p.x >= 5 || p.y >= 9) return false;
    int bit = p.y * 5 + 4 - p.x;
    return ((style[1 + bit/32] >> (bit%32)) & 1u) != 0;
}
void main() {
    if (style.x >= 4u) {
        // One hairline per period. The CPU supplies the center in radii
        // and the star direction in camera axes (right, down, forward).
        int star = int(style.x % 16u)-4, gap = int(style.x / 16u);
        bool climate = star == 8;
        ivec2 at = ivec2(gl_FragCoord.xy);
        int slope = (star%2 == 0 ? 1 : -1)*(1+star/2);
        if (!climate && abs(at.x+slope*at.y+star) % gap != 0) discard;
        vec3 ray = normalize(vec3(gl_FragCoord.xy-middle,ends.w));
        vec3 off = cross(ends.xyz,ray);
        float disc = 1.-dot(off,off);
        if (disc < 0.) discard;
        float t = dot(ray,ends.xyz)-sqrt(disc);
        if (t <= 0.) discard;
        vec3 normal = t*ray-ends.xyz;
        if (climate) {
            vec3 n = world*normal;
            float lon = dot(n.xz,n.xz) < 1e-12 ? 0. : atan(n.x,n.z);
            ivec2 cell = clamp(ivec2(degrees(vec2(lon,asin(clamp(n.y,-1.,1.))))*2.+vec2(360,180)),
                               ivec2(0),ivec2(719,359));
            int k = cell.y*720+cell.x;
            uint index = (regions.indices[k/4] >> (8*(k%4))) & 255u;
            vec3 tint = unpackUnorm4x8(regions.palette[index]).rgb;
            // A translucent wash and a finer counter-hatch leave terrain visible.
            float alpha = (at.x-2*at.y) % (gap+3) == 0 ? .46 : .16;
            color = vec4(tint,1.)*alpha;
            return;
        }
        if (dot(normal,uintBitsToFloat(style.yzw)) >= 0.) discard;
        color = vec4(.66,.82,.93,1.)*.22;
        return;
    }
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
