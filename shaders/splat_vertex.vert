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
layout(location=5) flat out float detailWeight; // ordered crown contrast or sheet octave
layout(location=6) out float volumeZ;
layout(location=7) flat out vec3 layerOffset;
layout(location=4) out vec4 pattern; // local coordinates and filtered band weights or sheet footprint
layout(location=1) flat out vec4 color;
layout(location=2) flat out vec3 surface;
layout(location=3) flat out vec3 lean; // how the depth changes over the splat, see splat_lean.glsl
#include "splat_lean.glsl"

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
    detailWeight = 0.;
    volumeZ = 0.;
    layerOffset = vec3(0.);
    pattern = vec4(0.);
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
    lean = vec3(0.);
    // A low sheet follows the slope across its entire footprint. Compare
    // each fragment at the corresponding depth as for broad cloud layers.
    float kind = levels ? unpackHalf2x16(levelDraw[id].rgb.y).y : 0.;
    bool profiled = kind >= 2. && kind < 512.;
    bool aggregate = profiled && kind >= 32.;
    bool crown = kind > 0. && kind < .25;
    if (profiled && size.y > .8) {
        // Reconstruct the conditional offset in scene space. The ellipse
        // basis can rotate or flip without dragging a screen pattern.
        vec3 cx = cov*f.dx, cy = cov*f.dy;
        float inv = inversesqrt(max(1.e-8,(a.x+a.w+b.y)/3.))/max(1.e-6,xx*yy-xy*xy);
        vec3 u = (yy*cx-xy*cy)*inv, v = (xx*cy-xy*cx)*inv;
        uint bits = levelDraw[id].rgb.y >> 16;
        vec3 phase = fract(float(bits & 63u)*vec3(.7548777,.5698403,.438579))*64.;
        // An aggregate stores a whole bundle at its finest level. Resolve
        // smaller variations inside it while filtering the same frequencies.
        if (aggregate) { u *= 2.5; v *= 2.5; }
        vec3 q = phase + u*offset.x + v*offset.y;
        float footprint = sqrt(dot(u,u)+dot(v,v));
        vec2 gain = vec2((bits>>6)&7u,(bits>>9)&7u)/7.;
        vec2 filterGain = 1.-smoothstep(vec2(.36,.16),vec2(.96,.45),vec2(footprint));
        float resolved = smoothstep(.8,2.4,size.y);
        vec2 energy = gain*gain;
        pattern = vec4(q.xy,energy*filterGain*resolved);
        // Replace only the filtered part of the shape spectrum. Keep
        // the ordered ranks common to every overlapping crown.
        vec2 missing = energy*(1.-filterGain);
        detailWeight = view.y.y*resolved*dot(missing,vec2(.35,.65));
        volumeZ = q.z;
    }
    // Suppress the pattern before the minor axis becomes subpixel.
    if (crown && view.y.y > 0.) detailWeight = view.y.y*smoothstep(.8,2.4,size.y);
    if (crown && view.y.x > 0. && size.y > 1.) {
        // Conditional mean in the volume, relative to its centre. Invert
        // the filtered projection, not the flipping axes of the quad.
        vec3 cx = cov*f.dx, cy = cov*f.dy;
        vec2 tilt = vec2(.61,-.79);
        mat2 basis = mat2(cx.xz+cx.y*tilt,cy.xz+cy.y*tilt);
        basis *= mat2(yy,-xy,-xy,xx)*(inversesqrt(max(1.e-8,(a.x+a.w+b.y)/3.))/max(1.e-6,xx*yy-xy*xy));
        float footprint = max(length(basis[0]),length(basis[1]));
        vec2 phase = fract((kind-.125)*vec2(5048.,3136.))*64.;
        vec2 bands = 1.-smoothstep(vec2(.33,.15),vec2(.96,.51),vec2(footprint));
        pattern = vec4(basis*offset+phase,view.y.x*smoothstep(1.,3.,size.y)*bands);
    }
    if (aggregate || (!crown && !profiled && kind != 0.)) {
        vec3 far = cov*view.forward;
        lean = splatLean(vec2(dot(f.dx,far),dot(f.dy,far)),xx-.3,xy,yy-.3,dot(view.forward,far));
        lean.xy = size*vec2(dot(lean.xy,axis),dot(lean.xy,vec2(-axis.y,axis.x))); // for uv
    }
    // Zero residual energy still uses the same body-fixed base octave.
    // Compact-level views without a body transform set y.z outside [-1,1].
    if (kind <= -.25 && view.y.z <= 1.) {
        // A survey sheet has two optical strata. Condition on screen XY
        // to get the mean and residual depth variance along the sightline.
        // Limit the separation at grazing angles and under pixel filtering.
        vec3 cx = cov*f.dx, cy = cov*f.dy;
        float det = max(1.e-6,xx*yy-xy*xy);
        vec3 u = (yy*cx-xy*cy)/det, v = (xx*cy-xy*cx)/det;
        vec3 ray = normalize(d);
        float variance = dot(ray,cov*ray-u*dot(cx,ray)-v*dot(cy,ray));
        // Use the local tangent of this sheet, rather than camera pitch.
        // Retain the volume silhouette where the bed is seen edge on.
        vec3 normal = cross(u,v);
        float incidence = abs(dot(ray,normal))*inversesqrt(max(1.e-18,dot(normal,normal)));
        vec3 shift = ray*sqrt(clamp(variance,0.,16.))*.65*smoothstep(.10,.62,incidence);
        vec3 at = p.xyz+u*offset.x+v*offset.y;
        // Compact levels use the inverse scene rotation and wrapped body
        // origin in place of the harmonic basis. Rotate before adding origin.
        vec3 q = view.z;
        at += 2.*cross(q,cross(q,at)+view.y.z*at);
        layerOffset = shift + 2.*cross(q,cross(q,shift)+view.y.z*shift);
        at += view.x;
        // Use the equal-area pixel width on a slope. Cap the ratio
        // so a narrow projected footprint cannot alias along its long axis.
        float width = max(sqrt(length(normal)),.55*max(length(u),length(v)));
        detailWeight = clamp(log2(max(1.,width*2.5)),0.,9.);
        pattern = vec4(at.xy,width,1.+(-kind-.25)*256.);
        volumeZ = at.z;
    } else if (kind < 0.) {
        // Project each point back to its conditional mean on the sheet.
        // Use scene axes rather than the rotating screen ellipse. The
        // pixel filter in xx,yy also regularizes an edge-on inverse.
        vec2 cx = (cov*f.dx).xz, cy = (cov*f.dy).xz;
        float det = max(1.e-6,xx*yy-xy*xy);
        vec2 u = (yy*cx-xy*cy)/det, v = (xx*cy-xy*cx)/det;
        vec2 at = p.xz+u*offset.x+v*offset.y;
        pattern = vec4(mat2(.8,.6,-.6,.8)*at,max(length(u),length(v)),0.);
    }
    // The buffer takes the nearest place of the splat, so it never drops too much.
    gl_Position=vec4(2.*(f.at*view.focal+offset)/vec2(view.width,view.height),levels ? splatDepth(floatBitsToUint(max(.01,z-min(lean.z,reach*(abs(lean.x)+abs(lean.y)))))) : 0.,1);
    if (live) {
        uvec2 rgb;
        if (levels) rgb = levelDraw[id].rgb;
        else rgb = uvec2(shape[id].sh[0],shape[id].sh[1]);
        vec2 last = unpackHalf2x16(rgb.y);
        color=vec4(unpackHalf2x16(rgb.x),last.x,p.w);
        // Below -1.5 compare depth. Sheets encode -1.75, clouds -3.
        if (last.y < -.25) last.y = -.25; // restore the sheet depth class
        surface=vec3(levels ? z : min(z,60000.),levels ? (profiled ? -2.125 : crown ? -2.25 : -2.-last.y) : 0.,view.width);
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
