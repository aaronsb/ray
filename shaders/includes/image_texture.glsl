// Pictures for OBJ materials and dielectric finishes. A scene without
// them compiles this out.
#include "footprint.glsl"
layout(constant_id = 4) const bool imageTextures = false;

// Compressed in blocks, with mip levels. The first is white. Neighboring pixels
// may read different ones. The driver has to be told at each read, or a pixel
// gets the picture of another. tests/nonuniform.py checks that.
layout(set = 0, binding = 36) uniform texture2D pictures[];
layout(set = 0, binding = 37) uniform sampler pictureSampler;

// Keep the 32-byte stride in sync with image_textures.cpp. Slot 0 is absent.
struct PictureUse {
    uint color, mask, normalX, normalY, roughness, height, occlusion;
    float relief;
};
layout(std430, set = 0, binding = 18) readonly buffer ImageBuffer {
    PictureUse pictureUse[];
};

bool hasImage(Material m) {
    return imageTextures && m.type == MAT_DIFFUSE && m.baseMap != 0u;
}

// OBJ places v = 0 at the bottom of the image.
vec4 pictureAt(uint picture, vec2 uv, vec2 across, vec2 along) {
    const vec2 down = vec2(1.,-1.);
    return textureGrad(nonuniformEXT(sampler2D(pictures[nonuniformEXT(picture)],pictureSampler)),down*uv,down*across,down*along);
}

// Called by the ray traversal in mesh.glsl. True where a mask leaves a hole.
bool cutAway(uint face, vec2 at) {
    if (!imageTextures) return false;
    MeshTriangle tri = meshTris[face];
    Material m = materials[tri.materialId];
    if (!hasImage(m) || pictureUse[m.baseMap-1u].mask == 0u) return false;
    vec2 a = meshVerts[tri.v0].nyzUV.zw, b = meshVerts[tri.v1].nyzUV.zw, c = meshVerts[tri.v2].nyzUV.zw;
    vec2 uv = a + at.x*(b-a) + at.y*(c-a);
    // Always from the sharpest mip level, or thin leaves would vanish far away.
    return textureLod(nonuniformEXT(sampler2D(pictures[nonuniformEXT(pictureUse[m.baseMap-1u].mask)],pictureSampler)),vec2(uv.x,-uv.y),0.).r < .5;
}

const uint noFace = 0xffffffffu;

// Barycentric weights of the second and third corner at a world point.
vec2 cornerWeights(uint instance, uint face, vec3 p) {
    MeshInstance inst = meshInstances[instance];
    vec4 wp = vec4(p,1.);
    MeshTriangle tri = meshTris[face];
    vec3 a = meshVerts[tri.v0].posNx.xyz;
    vec3 ab = meshVerts[tri.v1].posNx.xyz-a, ac = meshVerts[tri.v2].posNx.xyz-a;
    vec3 ap = vec3(dot(inst.w2l0,wp),dot(inst.w2l1,wp),dot(inst.w2l2,wp)) - a;
    vec3 n = cross(ab,ac);
    float area2 = dot(n,n);
    return area2 > 0. ? vec2(dot(cross(ap,ac),n),dot(cross(ab,ap),n))/area2 : vec2(0.);
}

// Texture coordinates at a world point on a triangle, and how they change with
// a step in the scene. They come from the point itself, so camera hits and
// baked points agree.
vec2 facePlace(uint instance, uint face, vec3 p, out vec3 perU, out vec3 perV) {
    MeshInstance inst = meshInstances[instance];
    MeshTriangle tri = meshTris[face];
    vec3 a = meshVerts[tri.v0].posNx.xyz;
    vec3 ab = meshVerts[tri.v1].posNx.xyz-a, ac = meshVerts[tri.v2].posNx.xyz-a, n = cross(ab,ac);
    vec2 uv = meshVerts[tri.v0].nyzUV.zw, b = meshVerts[tri.v1].nyzUV.zw-uv, c = meshVerts[tri.v2].nyzUV.zw-uv;
    float area2 = max(dot(n,n),1.e-30);
    vec3 first = cross(ac,n)/area2, second = cross(n,ab)/area2;
    vec3 localU = b.x*first+c.x*second, localV = b.y*first+c.y*second;
    perU = localU.x*inst.w2l0.xyz+localU.y*inst.w2l1.xyz+localU.z*inst.w2l2.xyz;
    perV = localV.x*inst.w2l0.xyz+localV.y*inst.w2l1.xyz+localV.z*inst.w2l2.xyz;
    vec2 weight = cornerWeights(instance,face,p);
    return uv + weight.x*b + weight.y*c;
}

// Image color at a world point. A ray of this width along d sees it.
vec3 imageColor(uint image, uint instance, uint face, vec3 p, vec3 n, vec3 d, float width) {
    if (face == noFace) return vec3(1.);
    vec3 perU, perV, across, along;
    vec2 uv = facePlace(instance,face,p,perU,perV);
    footprint(n,d,width,across,along);
    return pictureAt(pictureUse[image-1u].color,uv,vec2(dot(perU,across),dot(perV,across)),
                     vec2(dot(perU,along),dot(perV,along))).rgb;
}

// Triangle under a known surface point. Look along the normal from just
// above it, and widen the search if rounding moved the point.
uint meshFaceAt(uint instance, vec3 p, vec3 n, uint material) {
    MeshInstance inst = meshInstances[instance];
    for (float reach = .0005; reach < .1; reach *= 8.) {
        vec4 start = vec4(p+reach*n,1.);
        vec3 ro = vec3(dot(inst.w2l0,start),dot(inst.w2l1,start),dot(inst.w2l2,start));
        vec3 rd = -vec3(dot(inst.w2l0.xyz,n),dot(inst.w2l1.xyz,n),dot(inst.w2l2.xyz,n));
        float t;
        vec3 unused;
        uint face;
        // Look past holes first. On the edge of one, take the card itself.
        for (int holes = inst.materialId == 0xffffffffu && imageTextures ? 1 : 0; holes >= 0; --holes)
            if (hitLocalMesh(inst.meshId,holes == 1,ro,rd,0.,2.*reach,t,unused,face) &&
                (inst.materialId != 0xffffffffu || meshTris[face].materialId == material)) return face;
    }
    return noFace;
}

// Translations keep the tangent orientation and feature sizes intact.
// The lattice and integer hash match Materia's patch_samples. Use the
// unshifted derivatives for mip selection throughout a shared patch.
vec2 tileShift(ivec2 cell, uint seed) {
    uint h = uint(cell.x)*1597334677u ^ uint(cell.y)*3812015801u ^ seed;
    h = (h^(h>>16u))*0x7feb352du;
    h = (h^(h>>15u))*0x846ca68bu;
    h ^= h>>16u;
    return vec2(h&65535u,h>>16u)/65536.;
}

float tileDrift(vec2 p, uint seed) {
    ivec2 cell = ivec2(floor(p));
    vec2 t = smoothstep(vec2(0.),vec2(1.),fract(p));
    return mix(mix(tileShift(cell,seed).y,tileShift(cell+ivec2(1,0),seed).y,t.x),
               mix(tileShift(cell+ivec2(0,1),seed).y,tileShift(cell+ivec2(1),seed).y,t.x),t.y)-.5;
}

vec3 tileWeights(vec2 p, uint seed, out vec2 shifts[3]) {
    vec2 g = vec2((p.x-p.y*.57735026919)*1.35,p.y*1.55884572681);
    ivec2 cell = ivec2(floor(g));
    vec2 q = fract(g);
    bool lower = q.x+q.y <= 1.;
    vec3 w = lower ? vec3(1.-q.x-q.y,q) : vec3(q.x+q.y-1.,1.-q.y,1.-q.x);
    w *= w;
    w *= w;
    const vec2 flip = vec2(1.,-1.);
    shifts[0] = flip*(.5+tileShift(cell+(lower ? ivec2(0) : ivec2(1)),seed));
    shifts[1] = flip*(.5+tileShift(cell+ivec2(1,0),seed));
    shifts[2] = flip*(.5+tileShift(cell+ivec2(0,1),seed));
    return w/dot(w,vec3(1.));
}

// One filtered footprint for every channel. Floor U points along +X and
// V along -Z. A mesh supplies the dual basis from its UV gradients.
vec2 projectedFinish(Material m, PictureUse maps, vec2 uv, vec3 u, vec3 v,
                     inout vec3 n, vec3 d, float width, inout vec3 color) {
    vec3 dx, dy;
    uv = m.frequency*uv + vec2(m.offsetX,m.offsetY);
    footprint(n,d,width,dx,dy);
    vec2 a = m.frequency*vec2(dot(u,dx),dot(v,dx));
    vec2 b = m.frequency*vec2(dot(u,dy),dot(v,dy));
    vec2 shifts[3];
    shifts[0] = vec2(0.);
    vec3 weights = vec3(1.,0.,0.);
    int count = 1;
    if (m.tileBlend != 0u) {
        vec2 p2 = uv*vec2(1.,-1.);
        weights = tileWeights(p2,m.seed,shifts);
        count = 3;
        // Two broad octaves vary the tint without scaling relief or litter.
        color *= 1.+.41*tileDrift(p2*.27,m.seed)+.18*tileDrift(p2*.54,m.seed);
    }
    // Invert the dual basis. Preserve the handedness of mirrored UVs.
    vec3 t = cross(v,n);
    float det = dot(t,u);
    bool oriented = abs(det) > 1.e-12;
    t = oriented ? sign(det)*normalize(t) : vec3(0.);
    vec3 bitangent = sign(det)*cross(n,t);
    vec2 offset = maps.relief*vec2(dot(t,d),dot(bitangent,d))/max(.35,-dot(n,d));
    vec3 pigment = vec3(0.);
    vec2 finish = vec2(0.), xy = vec2(0.);
    for (int i = 0; i < count; ++i) {
        vec2 at = uv+shifts[i];
        float w = weights[i];
        // Single offset parallax changes sampling, never shadow depth.
        if (maps.height != 0u && oriented) at += offset*(1.-pictureAt(maps.height,at,a,b).r);
        if (oriented && maps.normalX != 0u && maps.normalY != 0u)
            xy += w*(2.*vec2(pictureAt(maps.normalX,at,a,b).r,pictureAt(maps.normalY,at,a,b).r)-1.);
        pigment += w*(maps.color != 0u ? pictureAt(maps.color,at,a,b).rgb : vec3(1.));
        finish.x += w*(maps.roughness != 0u ? pictureAt(maps.roughness,at,a,b).r : 1.);
        finish.y += w*(maps.occlusion != 0u ? pictureAt(maps.occlusion,at,a,b).r : 1.);
    }
    n = normalize(t*xy.x+bitangent*xy.y+n*sqrt(max(0.,1.-dot(xy,xy))));
    color *= pigment;
    return finish*vec2(m.roughness,1.);
}

vec2 finishAt(Material m, bool floorHit, uint instance, uint face, vec3 p,
              inout vec3 n, vec3 d, float width, inout vec3 color) {
    const vec2 matte = vec2(-1.,1.);
    if (!hasImage(m)) return matte;
    PictureUse maps = pictureUse[m.baseMap-1u];
    if (maps.relief < 0.) {
        if (!floorHit) color *= imageColor(m.baseMap,instance,face,p,n,d,width);
        return matte;
    }
    if (!floorHit && face == noFace) return matte;
    vec3 u = vec3(1,0,0), v = vec3(0,0,-1);
    vec2 uv;
    if (floorHit) uv = vec2(p.x,-p.z);
    else uv = facePlace(instance,face,p,u,v);
    return projectedFinish(m,maps,uv,u,v,n,d,width,color);
}

// A procedural land finish has no image descriptor. Negative roughness
// still selects ordinary Lambert shading for all untextured meshes.
bool hasFinish(vec4 view) { return (imageTextures || hasLand) && view.w >= 0.; }

// Direct dielectric response in Ray's Lambert=1 lighting convention.
// GGX with correlated Smith visibility and Schlick Fresnel (F0 = .04).
// The caller supplies the cosine, attenuation and visibility exactly once.
vec3 directFinish(vec3 albedo, vec3 n, vec3 l, vec4 view) {
    if (!hasFinish(view)) return albedo;
    // Unit view for full coverage. Its length carries partial coverage
    // through the same deferred lighting record without changing its size.
    float share = hasLand ? length(view.xyz) : 1.;
    if (share <= .0001) return albedo;
    view.xyz /= share;
    float nv = dot(n,view.xyz), nl = dot(n,l);
    if (nv <= 0. || nl <= 0.) return albedo;
    vec3 h = view.xyz+l;
    h *= inversesqrt(max(dot(h,h),1.e-10));
    float nh = clamp(dot(n,h),0.,1.);
    float alpha = max(.04,view.w*view.w);
    float a2 = alpha*alpha;
    float f = .04+.96*pow(1.-clamp(dot(view.xyz,h),0.,1.),5.);
    float den = (a2-1.)*nh*nh+1.;
    float vis = .5/max(1.e-6,nl*sqrt(a2+(1.-a2)*nv*nv)+nv*sqrt(a2+(1.-a2)*nl*nl));
    return mix(albedo,(1.-f)*albedo + vec3(f*vis*a2/(den*den)),min(1.,share));
}
