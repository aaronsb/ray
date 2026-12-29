// Pass 36: what lies beyond the planet, in the pixels where the camera sees the
// sky. It runs after the camera pass and before the splats, which later cover it
// with clouds and leaves. The light of the air is in the picture already.
// src/apps/ray/distant.cpp fills the buffer, and starts the pass only when
// something is in view.
#include "distant_ball.glsl"
layout(std430, binding=35) readonly buffer DistantThings {
    uvec4 distantCount;   // of balls in view, near ones first, then how many cells of lights stand in a row, or 0, and the row in distantData where the lights begin
    vec4 distantAxes[3];  // x, y and z of the scene along the axes of the planet
    DistantBody distantBody[64];
    uvec4 distantData[];  // first where the lights of each cell begin, then two rows for each light: direction, and color times light for each angle. Then the sums of the rings
};
const int distantRows = 1024; // from the inner edge of the rings to the outer one

float distantHeight(uint index, vec2 uv, vec2 a, vec2 c, float edge) {
    uv.y = clamp(uv.y,edge,1.-edge);
    return textureGrad(nonuniformEXT(sampler2D(pictures[nonuniformEXT(index)],pictureSampler)),uv,a,c).r;
}

float distantSheetDepth(DistantBody b, vec3 n, float span) {
    float up = clamp(dot(n,b.pole),-1.,1.);
    vec2 uv = vec2(.5+sheetLongitude(b,n)/(2.*PI),.5-asin(up)/PI);
    vec2 stepUV = min(vec2(1.),vec2(span/(2.*PI*sqrt(max(1.e-6,1.-up*up))),span/PI));
    float edge = min(.5,.5*stepUV.y+.5/float(textureSize(nonuniformEXT(sampler2D(pictures[nonuniformEXT(b.sheet)],pictureSampler)),0).y));
    return b.depth*distantHeight(b.sheet,uv,vec2(stepUV.x,0.),vec2(0.,stepUV.y),edge);
}

float distantDetail(uint index, float u, float v, float dx, float dy, float pixel) {
    vec2 major = vec2(dx,dy);
    if (length(major) <= pixel) major = vec2(pixel,0.);
    vec2 minor = vec2(-major.y,major.x)*(pixel/max(1.e-12,length(major)));
    return textureGrad(nonuniformEXT(sampler2D(pictures[nonuniformEXT(index)],pictureSampler)),vec2(u,v),major,minor).r;
}

vec3 distantPaint(DistantBody b, vec3 n, vec3 across, vec3 along, float incidence) {
    float light = incidence < 0. ? 1. : incidence;
    if (b.picture == 0u) return vec3(light);
    vec3 east = cross(b.pole,b.zero);
    float x = dot(n,b.zero), y = dot(n,east), up = clamp(dot(n,b.pole),-1.,1.), wide = max(1.e-6,x*x+y*y);
    vec3 byLongitude = (x*east-y*b.zero)/wide/(2.*PI), byLatitude = (b.pole-up*n)/sqrt(wide)/PI;
    vec2 at = vec2(atan(y,x)/(2.*PI)+.5,.5-asin(up)/PI);
    vec2 a = clamp(vec2(dot(across,byLongitude),-dot(across,byLatitude)),-1.,1.), c = clamp(vec2(dot(along,byLongitude),-dot(along,byLatitude)),-1.,1.);
    // One pole must not take color from the other, which follows it in the image.
    float edge = min(.5,.5*max(abs(a.y),abs(c.y))+.5/float(textureSize(nonuniformEXT(sampler2D(pictures[nonuniformEXT(b.picture)],pictureSampler)),0).y));
    at.y = clamp(at.y,edge,1.-edge);
    // Keep the geometric normal for coverage, terminator and ring shadows.
    // Differentiate the filtered height in orthogonal local arc lengths.
    if (b.relief != 0u && incidence > 0. && wide > 1.e-5) {
        float span = max(.006, max(length(across),length(along)));
        float r = sqrt(wide);
        vec2 dx = vec2(span/(2.*PI*r),0.), dy = vec2(0.,span/PI);
        float du = distantHeight(b.relief,at+dx,a,c,edge)-distantHeight(b.relief,at-dx,a,c,edge);
        float dv = distantHeight(b.relief,at-dy,a,c,edge)-distantHeight(b.relief,at+dy,a,c,edge);
        vec3 slope = (du*(x*east-y*b.zero)+dv*(b.pole-up*n))*(b.heightRange/(2.*span*r));
        light = max(0.,dot(normalize(n-slope),b.sun))*smoothstep(0.,.08,incidence);
    }
    return light*textureGrad(nonuniformEXT(sampler2D(pictures[nonuniformEXT(b.picture)],pictureSampler)),at,a,c).rgb;
}

vec4 distantSum(uint strip, float x) {
    x = clamp(x,0.,float(distantRows));
    uint i = min(uint(x),uint(distantRows-1));
    return mix(uintBitsToFloat(distantData[strip+i]),uintBitsToFloat(distantData[strip+i+1u]),x-float(i));
}
float distantStrip(DistantBody b, float from, float to, out vec3 color) {
    float rows = float(distantRows)/(b.outer-b.inner), wide = max(1.e-3,(to-from)*rows), first = (from-b.inner)*rows;
    vec4 sum = distantSum(b.strip,first+wide)-distantSum(b.strip,first);
    color = sum.rgb/max(1.e-9,sum.a);
    return clamp(sum.a/wide,0.,1.);
}

// About how bright a ball or its rings are along dir, for leastLight(). Flag
// 8388608 says that the last picture had some.
float distantLit(vec3 dir) {
    if ((pc.fieldFlags & 8388608u) == 0u) return 0.;
    vec3 sun, color;
    getSunLight(sun,color);
    for (uint k=0u; k<distantCount.x; ++k) {
        DistantBody b = distantBody[k];
        vec3 off = dir-b.toward;
        if (dot(off,off) > b.reach) continue;
        float middle = b.far*dot(b.toward,dir), lit = -1.;
        vec3 nearest = middle*dir-b.far*b.toward;
        float past = dot(nearest,nearest);
        if (middle > 0. && past < 1.) lit = max(0.,dot(nearest-sqrt(1.-past)*dir,b.sun));
        else if (b.outer > 0.) {
            float t = b.far*dot(b.toward,b.pole)/dot(dir,b.pole), at = length(t*dir-b.far*b.toward);
            if (t > 0. && at > b.inner && at < b.outer) lit = .5;
        }
        if (lit >= 0.) return .85*lit*b.strength*dot(b.color*color,vec3(.25,.65,.10));
    }
    return 0.;
}

// The share of light from beyond the air that gets to the camera. From space it
// is the light that crosses the edge of the air and leaves it again.
vec3 airPassed(vec3 dir) {
    if (groundless != 0u) return vec3(1.);
    float h = airHeight(pc.camPos);
    vec3 p = pc.camPos;
    if (h > airTop) {
        float level = airRadius*dir.y+dot(p,dir), inside = level*level-(h-airTop)*(2.*airRadius+h+airTop);
        if (level >= 0. || inside <= 0.) return vec3(1.);
        p += (-level-sqrt(inside))*dir;
        h = airTop;
    }
    return airSun(h,(airRadius*dir.y+dot(p,dir))/(airRadius+h));
}

void distantSky() {
    ivec2 pixel = ivec2(gl_GlobalInvocationID.xy);
    if (pixel.x >= int(pc.width) || pixel.y >= int(pc.height)) return;
    uint id = lensIndex(pixel);
    if (lens[id].rg != 0u) return; // the camera met something
    vec2 size = vec2(pc.width,pc.height), at = vec2(pixel)+.5;
    vec3 dir = getCameraRay(vec2(at.x/size.x,1.-at.y/size.y)).direction;
    // Land beyond the last piece of ground is only painted, see airSeen().
    float h = airHeight(pc.camPos), fall = -airRadius*dir.y-dot(pc.camPos,dir);
    if (groundless == 0u && fall > 0. && h > 0. && fall*fall-h*(2.*airRadius+h) > 0.) return;

    vec3 forward = normalize(pc.camTarget-pc.camPos), right = normalize(cross(forward,cam.camUp.xyz)), down = cross(forward,right);
    float pix = cam.prevCamPos.w/size.y, ahead = dot(dir,forward), solid = pix*pix*ahead*ahead*ahead;
    vec3 sun, sunColor;
    getSunLight(sun,sunColor);
    vec3 light = vec3(0.);
    float left = 1.;
    for (uint k=0u; k<distantCount.x && left > .001; ++k) {
        DistantBody b = distantBody[k];
        vec3 off = dir-b.toward;
        if (dot(off,off) > b.reach) continue;
        float before = max(1.e-6,dot(b.toward,forward));
        vec2 middle = vec2(dot(b.toward,right),dot(b.toward,down))/(before*pix)+.5*size-at;
        distantSeen(b,dir,right*pix*ahead,down*pix*ahead,dot(middle,middle),solid,pc.sunAngularRadius,light,left);
    }
    // As the ground, which gets less of it below the air.
    light *= .85*sunColor/airGround(sun);
    if (distantCount.y > 0u && left > .001) {
        uint cell = distantCell(dir.x*distantAxes[0].xyz+dir.y*distantAxes[1].xyz+dir.z*distantAxes[2].xyz,distantCount.y);
        uint end = distantData[(cell+1u)/4u][(cell+1u)%4u];
        for (uint i=distantData[cell/4u][cell%4u]; i<end; ++i) {
            vec3 there = uintBitsToFloat(distantData[distantCount.z+2u*i].xyz), toward = vec3(dot(distantAxes[0].xyz,there),dot(distantAxes[1].xyz,there),dot(distantAxes[2].xyz,there));
            float before = dot(toward,forward);
            if (before <= 0.) continue;
            vec2 off = vec2(dot(toward,right),dot(toward,down))/(before*pix)+.5*size-at;
            light += left*distantShare(dot(off,off))/solid*uintBitsToFloat(distantData[distantCount.z+2u*i+1u].rgb);
        }
    }
    if (left == 1. && light == vec3(0.)) return;

    // Off with the curve of the display, on with the light, as in pass 7 of
    // splat_resolve.comp.
    vec4 under = imageLoad(outputImage,pixel);
    vec3 color = pow(under.rgb,vec3(2.2));
    float peak = max(color.r,max(color.g,color.b));
    if (lights[0].intensity > 0. && peak > .75) color *= freePeak(peak)/peak;
    // What stands before the sun hides it.
    if (left < 1.) {
        if ((pc.fieldFlags & 4194304u) != 0u) { if (lens[id].work != 0u) lens[id].work = packLight(left*unpackLight(lens[id].work)); }
        else if (distance(dir,sun) < pc.sunAngularRadius+pix) color *= left;
    }
    color += exposed(light*airPassed(dir));
    peak = max(color.r,max(color.g,color.b));
    if (lights[0].intensity > 0. && peak > .75) color *= pressPeak(peak)/peak;
    imageStore(outputImage,pixel,vec4(pow(clamp(color,0.,1.),vec3(1./2.2)),under.a));
}
