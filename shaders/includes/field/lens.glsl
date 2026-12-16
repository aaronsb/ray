// The lens projects this frame's field estimates before display conversion.
// No frame history: changing focus never invalidates a world-space collector.
struct LensPixel {
    uint rg, blueRadius; // linear HDR and signed circle of confusion, in pixels
    uint surface;        // same identity as the field, plus the two flags below
    uint work;           // packed edge mask followed by the physical pixel queue
};
layout(std430, binding=17) buffer LensProjection {
    uint lensGroups, lensY, lensZ, lensCount, largeEdge;
    LensPixel lens[];
};
uint edgeStride() { return (pc.width+31u)/32u; }
uint edgeWords() { return edgeStride()*pc.height; }
uint edgeIndex(ivec2 p) { return uint(p.y)*edgeStride() + uint(p.x)/32u; }

// Neighboring lanes sample the same pupil. Some lanes are unused for
// non-power-of-two sample counts. Split very large indirect grids across Y.
uint lensBatch() { return 256u/cam.lensSamples; }
void queueLens(ivec2 p) {
    uint job = atomicAdd(lensCount,1u);
    if (job % (lensBatch()*lensY) == 0u) atomicAdd(lensGroups,1u);
    lens[edgeWords()+job].work = uint(p.y)*pc.width + uint(p.x);
}
const uint keepSharp = 0x40000000u;
const uint tracePupil = 0x20000000u;
const uint lensOwner = ~(keepSharp | tracePupil);

uint lensIndex(ivec2 p) { return uint(p.y)*pc.width + uint(p.x); }
bool projecting() { return (pc.fieldFlags & 128u) != 0u && pc.updateGI == 0u; }

// Negative on the camera side of the focal plane. Axial distance keeps
// a frontoparallel plane in focus all the way to the corners.
float circleRadius(float depth) {
    return cam.projector.w * float(pc.height) / cam.prevCamPos.w *
           (1./cam.prevCamTarget.w - 1./max(depth,.0001));
}

uint firstSurface;
float firstRadius;
bool projectHit(vec3 point, uint surface, Material mat) {
    float z = dot(point-pc.camPos,normalize(pc.camTarget-pc.camPos));
    firstRadius = circleRadius(z);
    firstSurface = surface;
    // Even at perfect focus a different pupil position can reveal a
    // different path through glass or a narrow specular lobe.
    bool specular = mat.type == MAT_METAL &&
        (mat.roughness < .015 || cam.projector.w > z*(.007 + .55*mat.roughness*mat.roughness));
    if (mat.type == MAT_GLASS || mat.type == MAT_EMISSIVE || specular) {
        firstSurface |= tracePupil;
        return true;
    }
    return false;
}

void storeProjection(ivec2 p, vec3 color) {
    vec4 data = clamp(vec4(color,firstRadius),-65504.,65504.);
    uint id = lensIndex(p);
    if (id == 0u) {
        lensGroups = 0u;
        uint row = 65535u*lensBatch();
        lensY = (pc.width*pc.height+row-1u)/row;
        lensZ = 1u;
        lensCount = largeEdge = 0u;
    }
    lens[id] = LensPixel(packHalf2x16(data.rg),packHalf2x16(data.ba),firstSurface,0u);
}

// A blurred foreground can cover a sharp background pixel even if its
// own chief ray missed the foreground. Dilate silhouettes on both sides.
// Write whole horizontal runs, avoiding a separate atomic per covered pixel.
void markLensEdges(ivec2 p) {
    uint id = lensIndex(p);
    uint owner = lens[id].surface & lensOwner;
    float radius = unpackHalf2x16(lens[id].blueRadius).y;
    if (abs(radius) < .5 || owner == 0u) return;
    const ivec2 steps[4] = ivec2[](ivec2(-1,0),ivec2(1,0),ivec2(0,-1),ivec2(0,1));
    ivec2 size = ivec2(pc.width,pc.height);
    bool edge = false;
    for (int i=0;i<4;++i) {
        ivec2 q = clamp(p+steps[i],ivec2(0),size-1);
        uint other = lensIndex(q);
        float r = unpackHalf2x16(lens[other].blueRadius).y;
        if (radius <= r && ((lens[other].surface & lensOwner) != owner || r-radius > .75)) {
            edge = true;
            break;
        }
    }
    if (!edge) return;
    int reach = int(ceil(abs(radius)));
    // Unusually large silhouettes use the physical lens across the view.
    if (reach > 32) {
        atomicOr(largeEdge,1u);
        return;
    }
    int lo = max(0,p.x-reach), hi = min(size.x-1,p.x+reach);
    for (int y=max(0,p.y-reach);y<=min(size.y-1,p.y+reach);++y)
    for (int x=lo & ~31; x<=hi; x+=32) {
        uint bits = (~0u << max(lo-x,0)) & (~0u >> max(x+31-hi,0));
        atomicOr(lens[edgeIndex(ivec2(x,y))].work,bits);
    }
}

vec3 lensRGB(uint id) {
    return vec3(unpackHalf2x16(lens[id].rg),unpackHalf2x16(lens[id].blueRadius).x);
}

// Return false wherever a screen-space estimate cannot resolve pupil
// visibility. The normal lens loop will trace those samples instead.
bool resolveLens(ivec2 p, out vec3 color) {
    uint center = lensIndex(p);
    color = lensRGB(center);
    if ((lens[center].surface & keepSharp) != 0u) return true;
    uint bits = lens[edgeIndex(p)].work;
    if ((lens[center].surface & tracePupil) != 0u || (bits & (1u << (p.x & 31))) != 0u ||
        largeEdge != 0u) return false;
    float radius = abs(unpackHalf2x16(lens[center].blueRadius).y);
    if (radius < .5 || lens[center].surface == 0u) return true;
    // Convolve the reconstructed field with a Gaussian approximation of
    // the pupil. Taper the rim for continuous focus pulls. Bound the cost
    // of large footprints by increasing the spacing between taps.
    float spacing = max(1.,radius/7.);
    int reach = min(8,int(ceil((radius+.5)/spacing)));
    vec4 sum = vec4(0.);
    for (int y=-reach;y<=reach;++y)
    for (int x=-reach;x<=reach;++x) {
        ivec2 offset = ivec2(round(vec2(x,y)*spacing));
        float d2 = dot(vec2(offset),vec2(offset));
        if (d2 >= (radius+.5)*(radius+.5)) continue;
        ivec2 q = p+offset;
        if (any(lessThan(q,ivec2(0))) || any(greaterThanEqual(q,ivec2(pc.width,pc.height)))) continue;
        uint samplePoint = lensIndex(q);
        if ((lens[samplePoint].surface & ~keepSharp) != lens[center].surface) continue;
        float w = exp(-.85*d2/(radius*radius))*clamp(radius+.5-sqrt(d2),0.,1.);
        sum += vec4(lensRGB(samplePoint),1.)*w;
    }
    color = sum.rgb/sum.w;
    return true;
}

// With a pinhole the pupil buffer is idle. Use it to reconstruct dispersion
// on glass meshes, keeping the untinted first reflection out of the gather.
// Bits 16..31 of the display flags hold the selectable IOR offset in units of 0.0001.
float fringeSpread() { return float(pc.fieldFlags >> 16u)*.0001; }
uint glassOwner;
vec3 transmitted, angularShift;

void storeGlass(ivec2 p, vec3 radiance, vec3 right, vec3 up) {
    vec2 shift = vec2(dot(angularShift,right),-dot(angularShift,up));
    // Bound the approximation near the critical angle. Neighboring paths
    // need not follow the same sequence of facets as the central sample.
    shift *= .22 * float(pc.height) / cam.prevCamPos.w;
    shift /= max(1.,length(shift)/3.);
    vec3 front = max(vec3(0.),radiance-transmitted);
    uint tag = glassOwner | packSnorm4x8(vec4(0.,shift/3.,0.));
    // Two signed bytes for the shift, one byte for the instance (max 48).
    lens[lensIndex(p)] = LensPixel(packHalf2x16(transmitted.rg),
        packHalf2x16(vec2(transmitted.b,front.r)),tag,packHalf2x16(front.gb));
}

vec3 resolveGlass(ivec2 p, uint tag) {
    uint id = lensIndex(p);
    vec3 center = lensRGB(id);
    vec3 front = vec3(unpackHalf2x16(lens[id].blueRadius).y,unpackHalf2x16(lens[id].work));
    vec2 shift = 3.*unpackSnorm4x8(tag).yz;
    float span = length(shift);
    if (span < .15) return center+front;
    vec2 sum = vec2(0.), weight = vec2(0.);
    // Two opposing Gaussian footprints, one set of neighboring reads.
    // Leave green and most of the original detail at the center.
    for (int i=-2;i<=2;++i) {
        ivec2 d = ivec2(round(shift * (float(i)*.5)));
        ivec2 q = p+d;
        if (any(lessThan(q,ivec2(0))) || any(greaterThanEqual(q,ivec2(pc.width,pc.height)))) continue;
        uint k = lensIndex(q);
        if ((lens[k].surface & 255u) != (tag & 255u)) continue;
        vec2 dr = vec2(d)-shift, db = vec2(d)+shift;
        vec2 w = exp(-1.4*vec2(dot(dr,dr),dot(db,db)));
        sum += w*lensRGB(k).rb;
        weight += w;
    }
    center.rb = mix(center.rb,sum/max(weight,vec2(1e-7)),.52*smoothstep(.15,1.,span));
    return center + front;
}
