#version 460
#extension GL_EXT_buffer_reference : require
// One short stroke or one glyph per instance. Work in window pixels.
struct Item { vec4 ends; uvec4 style; };
layout(buffer_reference, std430) readonly buffer Items { Item items[]; };
layout(push_constant) uniform Push { Items source; vec2 size; };
layout(location=0) flat out vec4 ends;
layout(location=1) flat out uvec4 style;
layout(location=2) flat out vec2 middle;
const vec2 corners[6] = vec2[](vec2(0), vec2(1,0), vec2(0,1), vec2(0,1), vec2(1,0), vec2(1));
void main() {
    Item item = source.items[gl_InstanceIndex];
    ends = item.ends;
    style = item.style;
    vec2 q = corners[gl_VertexIndex], p;
    middle = size*.5;
    if (style.x >= 4u) p = q*size;
    else if (style.w != 0) p = mix(ends.xy - 1, ends.zw + 1, q);
    else {
        vec2 delta = ends.zw - ends.xy;
        vec2 unit = delta / max(length(delta), .001);
        p = mix(ends.xy, ends.zw, q.x) + (mat2(unit, vec2(-unit.y, unit.x)) * (q - .5)) * 5;
    }
    gl_Position = vec4(p * 2 / size - 1, 0, 1);
}
