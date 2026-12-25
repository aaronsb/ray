#version 460
#include "splat.glsl"
struct Splat { vec4 xx; vec2 yy; uint surfaceId; float confidence; uint sh[24]; };
layout(std430,binding=1) readonly buffer Shapes { Splat shape[]; };
#include "level_draw.glsl"
#include "traced_depth.glsl"
#include "flatten.glsl"
layout(std430,binding=1) readonly buffer LevelDraws { LevelDraw levelDraw[]; };
layout(std430,binding=7) readonly buffer Surface { vec4 faceCenter[]; };
layout(location=0) out vec2 uv;
layout(location=1) flat out vec4 color;
layout(location=2) flat out vec3 surface;
layout(location=3) flat out vec2 lit; // for cloud_color.frag

vec3 radiance(uint id, vec3 dir) {
    float x=dir.x, y=dir.y, z=dir.z;
    vec2 f[8] = vec2[](
        vec2(.282095,-.488603*y),
        vec2(.488603*z,-.488603*x),
        vec2(1.092548*x*y,-1.092548*y*z),
        vec2(.315392*(3*z*z-1),-1.092548*x*z),
        vec2(.546274*(x*x-y*y),-.590044*y*(3*x*x-y*y)),
        vec2(2.890611*x*y*z,-.457046*y*(5*z*z-1)),
        vec2(.373176*z*(5*z*z-3),-.457046*x*(5*z*z-1)),
        vec2(1.445306*z*(x*x-y*y),-.590044*x*(x*x-3*y*y)));
    vec3 rgb = vec3(.5);
    for (int c=0; c<3; ++c)
        for (int j=0; j<8; ++j)
            rgb[c] += dot(f[j],unpackHalf2x16(shape[id].sh[c*8+j]));
    return max(rgb,0.);
}

void main() {
    lit = vec2(0.);
    uint id = indices[view.count+gl_InstanceIndex];
    vec4 p = center[id];
    vec3 d = p.xyz-view.eye;
    float z = dot(view.forward,d);
    // A PLY scene can have seven meshes. Use a dedicated sentinel for
    // the compact buffer, never a mesh count that a scene can produce.
    bool levels = view.meshes == 0xffffffffu;
    vec4 a;
    vec2 b;
    bool live;
    if (levels) {
        a = levelDraw[id].xx;
        b = levelDraw[id].yy;
        live = true;
    } else {
        a = shape[id].xx;
        b = shape[id].yy;
        live = shape[id].surfaceId == 0xffffffffu;
    }
    mat3 cov = mat3(a.xyz,vec3(a.y,a.w,b.x),vec3(a.z,b.xy));
    // A Gaussian placed on this scene carries one color, lit this frame.
    if (live) cov *= view.gain*view.gain;
    Flat f;
    if (!flatten(cov,d,view.right,view.down,view.forward,view.focal,vec2(view.width,view.height),f)) {
        gl_Position = vec4(2.,2.,0.,1.); // all corners at one point outside
        return;
    }
    float xx=max(0.,dot(f.dx,cov*f.dx))+.3;
    float yy=max(0.,dot(f.dy,cov*f.dy))+.3;
    float xy=dot(f.dx,cov*f.dy);
    // Orient the quad along the principal axes to bound overdraw on long splats.
    float mid=.5*(xx+yy), diff=.5*(xx-yy), radius=length(vec2(diff,xy));
    vec2 axis=radius < 1.e-5 ? vec2(1,0) :
        normalize(diff>=0. ? vec2(diff+radius,xy) : vec2(xy,radius-diff));
    vec2 size=sqrt(max(vec2(.3),mid+vec2(radius,-radius)));
    // As far as splat_color.frag keeps a pixel, and thin ones end sooner.
    float peak = !live ? 1. : p.w > 1. ? p.w-1. : p.w;
    float reach = min(p.w > 1. && live ? 4.2 : 3.34,sqrt(2.*log(max(1.,255.*peak)))+.01);
    uv = reach*(vec2(gl_VertexIndex&1,gl_VertexIndex>>1)*2.-1.);
    vec2 offset = mat2(axis,vec2(-axis.y,axis.x))*(size*uv);
    gl_Position=vec4(2.*(f.at*view.focal+offset)/vec2(view.width,view.height),levels ? splatDepth(floatBitsToUint(z)) : 0.,1);
    if (live) {
        uvec2 rgb;
        if (levels) rgb = levelDraw[id].rgb;
        else rgb = uvec2(shape[id].sh[0],shape[id].sh[1]);
        vec2 last = unpackHalf2x16(rgb.y);
        color=vec4(unpackHalf2x16(rgb.x),last.x,p.w);
        // Below -1.5 pixels compare depths, below -2.5 it is a cloud.
        surface=vec3(levels ? z : min(z,60000.),levels ? -2.-last.y : 0.,view.width);
        if (levels && last.y > .5 && view.plane.y > 0.) {
            // Before its middle, the same for the whole puff. A flat piece that lies
            // aslant is less deep to the eye.
            float far = length(d);
            vec3 toward = -d/far, high = normalize(p.xyz+vec3(0.,6371000.,0.));
            float out_ = sqrt(max(0.,dot(toward,cov*toward)));
            if (last.x < 15.5) out_ = min(out_,sqrt(max(0.,dot(high,cov*high)))/max(.02,abs(dot(toward,high))));
            lit = vec2(max(.1,z+view.plane.y*out_*dot(toward,view.forward)),far);
        }
        return;
    }
    color=vec4(radiance(id,normalize(mat3(view.x,view.y,view.z)*d)),p.w);
    float confidence=shape[id].confidence;
    uint face=shape[id].surfaceId;
    bool matched=face>0u && face<=uint(faceCenter.length());
    if(confidence<0.) { surface=vec3(-1.,0.,0.); return; }
    if(!matched) confidence=0.;
    float support=matched ? dot(faceCenter[face-1u].xyz-view.eye,view.forward) : 0.;
    // Blend continuous depths. Averaging unrelated triangle IDs has no meaning.
    surface=vec3(min(z,60000.),confidence,confidence*support);
}
