// Receiver-guided reconstruction for projectors and sunlight through
// dielectric meshes. The forward sheet supplies one known connection.
// A two-dimensional angular solve proposes nearby connections. Only
// actual visibility queries can admit them to the receiver footprint.
const uint SOLVED = 1u << 16;
const uint MULTIPLE = 1u << 17;
const float OFFSET_RANGE = 5.;

mat2x3 tangentFrame(vec3 n) {
    vec3 x = normalize(cross(n, abs(n.y) < .95 ? vec3(0,1,0) : vec3(1,0,0)));
    return mat2x3(x, cross(n,x));
}

// Columns describe two perturbations of the launch angle or wall point.
// At a plane, changing travel distance cancels displacement along its normal.
mat2x3 onPlane(mat2x3 shift, vec3 direction, vec3 normal) {
    return shift - outerProduct(direction / dot(normal,direction), transpose(shift)*normal);
}

struct Differential {
    mat2x3 position; // change in hit position per unit of initial angle
    mat2x3 direction;
    mat2x3 wall;     // change in hit position per unit of receiver displacement
    mat2x3 wallDirection;
};

// The geometric plane controls hit distance. The normalized interpolation
// of the three shading normals controls bending. Its derivative is the
// barycentric gradient projected onto the normal's tangent plane.
bool surfaceGradient(uint owner, uint face, vec3 point, vec3 n, out vec3 plane, out mat3 gradient) {
    MeshInstance inst = meshInstances[owner];
    MeshTriangle tri = meshTris[face];
    MeshVertex a = meshVerts[tri.v0], b = meshVerts[tri.v1], c = meshVerts[tri.v2];
    mat3 world = transpose(mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz));
    vec3 e = world*(b.posNx.xyz-a.posNx.xyz), f = world*(c.posNx.xyz-a.posNx.xyz);
    vec3 area = cross(e,f);
    float area2 = dot(area,area);
    if (!(area2 > 1.e-24)) return false;
    plane = area*inversesqrt(area2);
    vec3 na = vec3(a.posNx.w,a.nyzUV.xy), nb = vec3(b.posNx.w,b.nyzUV.xy), nc = vec3(c.posNx.w,c.nyzUV.xy);
    gradient = mat3(0.);
    if (na == nb && na == nc) return true;
    vec3 gu = cross(f,area)/area2, gv = cross(area,e)/area2;
    mat3 slope = world*(outerProduct(nb-na,gu) + outerProduct(nc-na,gv));
    vec3 offset = point - (world*a.posNx.xyz + vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w));
    // Signed length accounts for flipping the normal toward the ray.
    float scale = dot(n,world*na+slope*offset);
    if (abs(scale) < 1.e-8) return false;
    gradient = (mat3(1.)-outerProduct(n,n))*slope/scale;
    return true;
}

// Both reflection and refraction have the form next = eta*d + k*n.
// Project along n to enforce next dot dNext = 0 and eliminate dk.
void propagate(inout mat2x3 x, inout mat2x3 v, float t, vec3 d, vec3 plane,
               vec3 n, vec3 next, float eta, mat3 gradient) {
    x = onPlane(x+t*v,d,plane);
    v = onPlane(eta*v + dot(next-eta*d,n)*(gradient*x),n,next);
}

// All rays, including rejected ones, contribute dependency cells. Analytic
// occluders are tested on every external segment. Inside a stone we follow
// its own closed mesh, just as in the forward traversal.
bool connectSource(vec3 p, vec3 d, bool derive, inout Differential delta,
                 inout uvec2 cells, out uint signature, out uint stones,
                 out vec3 end, out vec3 outgoing) {
    float band = 2. * wavelengthFraction(spectralBand()) - 1.;
    uint owner = NO_GUIDE;
    float index = 1.;
    signature = 0u;
    stones = 0u;
    for (int step = 0; step <= 12; ++step) {
        float t;
        vec3 n;
        uint face;
        bool entering = owner == NO_GUIDE;
        if (entering) {
            int prim;
            vec3 normal;
            float limit = nearestCSG(p,d,prim,normal);
            if (limit < 0.) limit = T_FAR;
            if (pc.floorY > -1000. && d.y < -.0001) {
                float floorT = (pc.floorY-p.y)/d.y;
                if (floorT > .001 && floorT < limit) { limit = floorT; prim = -1; }
            }
            uint material;
            if (!photonHit(p,d,.0001,limit,pc.numMeshes,t,n,material,owner,face)) {
                if (solarPass) {
                    // No finite lamp plane. The last glass exit and the
                    // outgoing direction define the parallel solar bundle.
                    end = p;
                    outgoing = d;
                    vec3 sun = vec3(pc.lightPosX,pc.lightPosY,pc.lightPosZ);
                    return limit == T_FAR && stones > 0u && dot(sun,d) >= pc.lightRadius;
                }
                end = p + limit*d;
                cells |= pathCells(p,end);
                if (prim != int(pc.meshTriCount) || stones == 0u ||
                    projection(-d,pc.lightType,vec3(pc.lightDirX,pc.lightDirY,pc.lightDirZ)) <= 0.) return false;
                outgoing = d;
                if (derive) {
                    delta.position += limit*delta.direction;
                    delta.wall += limit*delta.wallDirection;
                }
                return true;
            }
            if (!solarPass) cells |= pathCells(p,p+t*d);
            Material mat = materials[material];
            if (mat.type != MAT_GLASS || mat.ior <= 1.001) return false;
            index = spectralIOR(mat,band);
            ++stones;
        } else {
            MeshInstance inst = meshInstances[owner];
            mat3 local = transpose(mat3(inst.w2l0.xyz,inst.w2l1.xyz,inst.w2l2.xyz));
            vec3 translation = vec3(inst.w2l0.w,inst.w2l1.w,inst.w2l2.w);
            vec3 localNormal;
            if (!hitLocalMesh(inst.meshId,local*p+translation,local*d,.0001,T_FAR,t,localNormal,face))
                return false;
            n = normalize(transpose(local)*localNormal);
        }
        signature = pathKey(pathKey(signature,owner),face);
        if (dot(n,d) > 0.) n = -n;
        float eta = entering ? 1./index : index;
        vec3 next = refract(d,n,eta);
        bool tir = dot(next,next) < .5;
        if (tir) next = reflect(d,n);
        if (derive) {
            vec3 plane;
            mat3 gradient;
            if (!surfaceGradient(owner,face,p+t*d,n,plane,gradient) ||
                abs(dot(plane,d)) < .005 || abs(dot(n,next)) < .005) return false;
            propagate(delta.position,delta.direction,t,d,plane,n,next,tir ? 1. : eta,gradient);
            propagate(delta.wall,delta.wallDirection,t,d,plane,n,next,tir ? 1. : eta,gradient);
        }
        if (!tir && !entering) owner = NO_GUIDE;
        p += t*d;
        d = next;
    }
    return false;
}

vec2 guideOffset(vec4 offsets, int j) {
    return (j < 2 ? offsets.xy : offsets.zw) * ((j%2 == 0 ? 1. : -1.) * OFFSET_RANGE * CAUSTIC_CELL_SIZE);
}

// Two launch-cell diagonals, quantized before testing so the exact same
// world points are used for visibility and deposition.
uint receiverOffsets(mat2 footprint) {
    vec2 x = footprint[0], y = footprint[1];
    if (dot(y,y) > dot(x,x)) { vec2 temp = x; x = y; y = temp; }
    if (length(x) < 2.*CAUSTIC_CELL_SIZE) return 0u;
    vec2 a = .25*(x+y), b = .25*(x-y);
    if (length(y) < .4*length(x)) { a = .125*x; b = .375*x; }
    float range = max(OFFSET_RANGE*CAUSTIC_CELL_SIZE,max(length(a),length(b)));
    return packSnorm4x8(vec4(a,b)/range);
}

bool insideReceiver(uint receiver, vec3 p) {
    if (receiver == FLOOR_RECEIVER) return true;
    if (receiver == NO_GUIDE) return false;
    CSGPrimitive box = primitives[receiver];
    CSGTransform t = transforms[receiver];
    vec3 halfSize = vec3(box.param0,box.param1,box.param2)*t.scale;
    vec3 local = transpose(buildRotationMatrix(t.rotX,t.rotY,t.rotZ))*(p-vec3(box.x,box.y,box.z));
    return all(lessThanEqual(abs(local),halfSize+.0002));
}

// Sunlight fixes direction instead of emitter position. Find the receiver
// displacement corresponding to a second point on the same lit triangle.
// One proposal per seed suffices because the next pass samples a new pair.
bool solarNeighbor(vec3 p, vec3 normal, uint receiver, vec3 d, vec3 source, vec3 target, out vec3 neighbor) {
    if (dot(d,normal) <= .005) return false;
    mat2x3 angles = tangentFrame(d), wall = tangentFrame(normal);
    Differential delta = Differential(mat2x3(0.),angles,wall,mat2x3(0.));
    uint signature, stones;
    vec3 end, outDir;
    uvec2 unused = uvec2(0);
    if (!connectSource(p,d,true,delta,unused,signature,stones,end,outDir) ||
        distance(end,source) > .001) return false;
    mat3x2 plane = transpose(tangentFrame(outDir));
    mat2 C = plane*delta.direction;
    if (!(abs(determinant(C)) > 1.e-6)) return false;
    mat2 turn = -inverse(C)*(plane*delta.wallDirection);
    mat2 shift = plane*(delta.wall+delta.position*turn);
    if (!(abs(determinant(shift)) > 1.e-8)) return false;
    vec2 dx = inverse(shift)*(plane*(target-end));
    if (!(length(dx) > .5*CAUSTIC_CELL_SIZE && length(dx) < OFFSET_RANGE*CAUSTIC_CELL_SIZE)) return false;
    neighbor = p+wall*dx;
    vec2 theta = turn*dx;
    if (!insideReceiver(receiver,neighbor) || !(dot(theta,theta) < .04)) return false;
    vec3 ray = normalize(d+angles*theta);
    uint check, count;
    return dot(ray,normal) > 0. && connectSource(neighbor,ray,false,delta,unused,check,count,end,outDir)
           && signature == check && stones == count;
}

// Cosine-weighted solid angle of the linearized apparent lamp. Work in
// (tangent x, tangent y, 1) to avoid subtracting nearly parallel world
// directions for tiny emitters. A horizon crossing needs a clipped polygon,
// so decline that approximation and keep the original visibility rule.
float lampIntegral(vec2 center, mat2 halfAxes, vec3 normal) {
    vec2 u = halfAxes[0], v = halfAxes[1];
    vec2 corners[4] = vec2[4](center-u-v, center+u-v, center+u+v, center-u+v);
    vec3 sum = vec3(0.);
    for (int i=0; i<4; ++i) {
        vec2 a = corners[i], b = corners[(i+1)&3];
        if (normal.z + dot(normal.xy,a) <= 0. || dot(a,a) > .04) return 0.;
        vec3 edge = vec3(a.y-b.y, b.x-a.x, a.x*b.y-a.y*b.x);
        float s = length(edge);
        if (s > 0.) sum += edge * (atan(s, 1.+dot(a,b))/s);
    }
    return .5 * abs(dot(normal,sum));
}

uint guideSamples(ivec2 idx, SheetVertex sv, inout ReceiverGuide guide) {
    vec3 d = guide.back;
    if (dot(d,sv.normal) <= .005) return 0u;
    mat2x3 angles = tangentFrame(d), wall = tangentFrame(sv.normal);
    Differential delta = Differential(mat2x3(0.),angles,wall,mat2x3(0.));
    uint signature, stones;
    vec3 end, outDir;
    if (!connectSource(sv.pos,d,true,delta,guide.support,signature,stones,end,outDir)) return 0u;
    mat3x2 plane = transpose(tangentFrame(outDir));
    mat2 A = plane*delta.position, B = plane*delta.wall, C = plane*delta.direction;
    if (!(abs(determinant(A)) > 1.e-5)) return 0u;
    // Hold source position fixed while varying launch angle. Curvature
    // couples a wall translation to a change in outgoing direction.
    mat2 invA = inverse(A);
    mat2 angular = C*invA*B - plane*delta.wallDirection;
    if (!(abs(determinant(angular)) > 1.e-8)) return 0u;
    vec3 source, forward;
    float spacing;
    lightRay(vec2(idx)+.5,source,forward,spacing);
    if (dot(-forward,outDir) < .99999) return 0u;
    vec3 du = tiltBeam(vec3(2.*pc.lightDirX/float(pc.gridWidth),0.,0.),pc.lightDirZ);
    vec3 dv = tiltBeam(vec3(0.,0.,2.*pc.lightDirY/float(pc.gridHeight)),pc.lightDirZ);
    float cosine = -tiltBeam(forward,-pc.lightDirZ).y;
    mat2 footprint = inverse(angular)*(plane*mat2x3(du,dv))*cosine;
    if (!(length(footprint[0])+length(footprint[1]) < 1.e4)) return 0u;
    guide.offsets = receiverOffsets(footprint);
    if (guide.offsets == 0u) return 0u;

    // Project the emitter silhouette onto the plane perpendicular to the
    // reverse ray. The four quadrant centers span the angular quadrilateral
    // after applying inverse(A). Test the true sphere or filament at the end.
    vec3 lamp = vec3(pc.lightPosX,pc.lightPosY,pc.lightPosZ);
    vec2 center = plane*(lamp-end);
    mat2 extent = mat2(pc.lightRadius);
    CSGPrimitive emitter = primitives[pc.meshTriCount];
    if (emitter.type == PRIM_CYLINDER) {
        vec2 axis = plane[1];
        float h = emitter.param1 * transforms[pc.meshTriCount].scale;
        vec2 along = length(axis) > 1.e-5 ? normalize(axis) : vec2(0,1);
        extent = mat2(vec2(along.y,-along.x)*pc.lightRadius,
                      along*(.5*h*length(axis)+pc.lightRadius*abs(outDir.y)));
    }
    // Split the apparent lamp along its longer angular axis. Each half
    // gets its own visibility check and projected solid angle. Only the
    // relative weights shape the footprint, since the forward sheet
    // already includes Fresnel transmission and spectral energy.
    vec3 normal = vec3(transpose(angles)*sv.normal, dot(d,sv.normal));
    mat2 halfAxes = invA*extent;
    float base = pc.guideEnabled == 2u ? lampIntegral(invA*center,halfAxes,normal) : 0.;
    int axis = int(dot(halfAxes[1],halfAxes[1]) > dot(halfAxes[0],halfAxes[0]));
    mat2 part = halfAxes;
    part[axis] *= .5;
    uint votes = 0u;
    for (int j=0; j<4; ++j) {
        vec2 dx = guideOffset(unpackSnorm4x8(guide.offsets),j);
        vec3 p = sv.pos+wall*dx;
        if (!insideReceiver(guide.receiver,p)) continue;
        bool split = base > 1.e-10;
        vec2 irradiance = vec2(0.);
        if (split) {
            vec2 middle = invA*(center-B*dx);
            irradiance.x = lampIntegral(middle-part[axis],part,normal);
            irradiance.y = lampIntegral(middle+part[axis],part,normal);
            split = all(greaterThan(irradiance,vec2(0.)));
        }
        int samples = split ? 2 : (pc.guideEnabled == 3u ? 16 : 4);
        float fraction = 0.;
        for (int k=0; k<samples; ++k) {
            vec2 uv = vec2(0.);
            if (split) uv[axis] = k == 0 ? -.5 : .5;
            else if (samples == 4) uv = vec2((k&1)==0 ? -.5 : .5, (k&2)==0 ? -.5 : .5);
            else uv = (vec2(k&3,k>>2)+.5)*.5-1.;
            vec2 e = center + extent*uv;
            vec2 theta = invA*(e-B*dx);
            vec3 ray = normalize(d + angles*theta);
            if (dot(ray,sv.normal) <= 0. || dot(theta,theta) > .04) continue;
            uint check, count;
            vec3 hit, dir;
            Differential unused;
            if (connectSource(p,ray,false,unused,guide.support,check,count,hit,dir) &&
                check == signature && count == stones)
                fraction += split ? irradiance[k&1]/base : 1./float(samples);
        }
        // Four-bit weights. Reserve some headroom for brighter offsets.
        float scale = pc.guideEnabled == 1u ? 4. : 12.;
        uint weight = uint(round(min(scale*fraction,15.)));
        votes |= weight << (4*j);
    }
    return votes | (stones > 1u ? MULTIPLE : 0u);
}

bool canReuse(ReceiverGuide guide) {
    return (guide.votes & SOLVED) != 0u &&
           all(equal(guide.support & uvec2(pc.meshVertBase,pc.meshVertCount),uvec2(0)));
}

void queueReceiver(ivec2 idx) {
    if (idx.x > int(pc.gridWidth) || idx.y > int(pc.gridHeight)) return;
    float spacing = 2.*sqrt(pc.lightDirX*pc.lightDirY/float(pc.gridWidth*pc.gridHeight));
    if (spacing*2. > CAUSTIC_CELL_SIZE) return;
    uint i = sheetIndex(idx.x,idx.y);
    SheetVertex sv = sheet[i];
    if (sv.key == 0u || guides[i].receiver == NO_GUIDE) return;
    ReceiverGuide guide = guides[i];
    // Two linked neighbors are enough to estimate a local sheet. Reserve
    // reverse traversal for isolated hits and the ends of broken strips.
    uint row = pc.gridWidth+1u;
    int links = int(idx.x > 0 && samePatch(sv,sheet[i-1u]))
              + int(idx.x < int(pc.gridWidth) && samePatch(sv,sheet[i+1u]))
              + int(idx.y > 0 && samePatch(sv,sheet[i-row]))
              + int(idx.y < int(pc.gridHeight) && samePatch(sv,sheet[i+row]));
    if (links >= 2) {
        guides[i].votes = 0u;
        return;
    }
    if (pc.verifySheets == 0u && canReuse(guide)) return;
    uint slot = atomicAdd(work.count,1u);
    if (slot % 256u == 0u) atomicAdd(work.groupsX,1u);
    work.indices[slot] = i;
}

void solveReceiver(uint slot) {
    if (slot >= work.count) return;
    uint i = work.indices[slot];
    reverseLayer = i / pc.meshTriBase;
    uint local = i % pc.meshTriBase;
    ivec2 idx = ivec2(local % (pc.gridWidth+1u),local / (pc.gridWidth+1u));
    SheetVertex sv = sheet[i];
    ReceiverGuide guide = guides[i];
    bool reuse = canReuse(guide);
    guide.support = uvec2(0);
    guide.offsets = 0u;
    uint result = guideSamples(idx,sv,guide);
    guide.votes = SOLVED | result;
    if (pc.verifySheets != 0u) {
        uint stats = uint(sheet.length())-3u;
        atomicAdd(sheet[stats].key,1u);
        if ((result & 0xffffu) != 0u) {
            atomicAdd(sheet[stats+1u].key,1u);
            if ((result & MULTIPLE) != 0u) atomicAdd(sheet[stats+2u].key,1u);
        }
        if (reuse) {
            atomicAdd(sheet[stats+1u].pathLo,1u);
            if (guide.votes != guides[i].votes || guide.offsets != guides[i].offsets ||
                any(notEqual(guide.support,guides[i].support)))
                atomicAdd(sheet[stats+1u].pathHi,1u);
        }
    }
    guides[i] = guide;
}

uint guideVotes(uint i) {
    return pc.guideEnabled != 0u ? guides[i].votes & 0xffffu : 0u;
}

void depositGuided(uint i, uint votes, SheetVertex a, vec3 p, vec3 dx, vec3 dy, vec3 flux) {
    if (votes == 0u) { depositFootprint(p,dx,dy,flux); return; }
    vec4 offsets = unpackSnorm4x8(guides[i].offsets);
    mat2x3 wall = tangentFrame(a.normal);
    vec4 weights = vec4(uvec4(votes) >> uvec4(0,4,8,12) & 15u);
    float central = pc.guideEnabled >= 2u ? 12. : 4.;
    vec3 unit = flux/(central+dot(weights,vec4(1.)));
    depositFlux(p,central*unit);
    for (int j=0; j<4; ++j)
        if (weights[j] > 0.) depositFlux(p+wall*guideOffset(offsets,j),weights[j]*unit);
}
