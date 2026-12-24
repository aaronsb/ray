// Texture sets that scene materials name. Only what a camera path meets shows
// them. Light that bounces, and all diffuse light that is remembered, takes the
// mean color, which is the color of the material itself, and the flat wall.
#include "relief.glsl"

// The relief at the point that is lit now, set by the caller. All light is
// looked up by the normal of the flat wall and then made more or less.
bool raised = false;
Relief wallRelief = Relief(vec3(0.,0.,1.),vec3(0.),vec3(0.,0.,1.),vec3(0.),vec3(0.),vec3(0.),1.);
vec3 wallSeen = vec3(0.); // the way of the ray that met it

// The share of a light that a flat wall takes, for the relief on it. Without
// sets nothing of this stays in the shader, not even a factor of one.
float onRelief(float share, vec3 n, vec3 toLight) {
    if (textureSets) if (raised) share *= reliefGain(wallRelief,n,toLight);
    return share;
}

struct SetPlace {
    vec2 at;         // texture coordinates
    vec3 perU, perV; // how they change with a step in the scene
    vec3 u, v;       // their axes on the wall, of length 1
};

SetPlace placeInSet(PictureUse set, vec3 p, vec3 n, uint surface, uint face) {
    SetPlace s;
    bool mesh = (surface & 0x80000000u) != 0u;
    uint instance = surface & 0x7fffffffu;
    if (mesh && face != noFace) {
        // Texture coordinates are in meters.
        s.at = facePlace(instance,face,p,s.perU,s.perV)*set.perMeter;
        s.perU *= set.perMeter;
        s.perV *= set.perMeter;
        float a = dot(s.perU,s.perU), b = dot(s.perV,s.perV);
        s.u = s.perU/sqrt(max(a,1.e-20));
        s.v = s.perV/sqrt(max(b,1.e-20));
        if (min(a,b) > 1.e-12) return s;
        // There are none.
    }
    // Walls share the axes of the scene, so courses go on from one to the
    // next. What moves takes its picture along.
    vec3 from = vec3(0.);
    mat3 turn = mat3(1.);
    if (mesh) {
        MeshInstance inst = meshInstances[instance];
        if ((inst.flags & 2u) != 0u) {
            from = vec3(inst.l2w0.w,inst.l2w1.w,inst.l2w2.w);
            turn = transpose(mat3(inst.l2w0.xyz,inst.l2w1.xyz,inst.l2w2.xyz))/max(1.e-9,length(inst.l2w0.xyz));
        }
    } else if (surface > 1u) {
        // A solid with cuts counts by its first part, as for patterns.
        CSGNode node = csgNodes[surface-2u];
        while (node.type != CSG_NODE_PRIMITIVE) node = csgNodes[node.left];
        CSGPrimitive part = csgPrimitives[node.left];
        CSGTransform t = csgTransforms[node.left];
        vec3 center = vec3(part.x,part.y,part.z);
        mat3 own = buildRotationMatrix(t.rotX,t.rotY,t.rotZ);
        if (shapesMove) { from = center; turn = own; }
        if (part.type == CSG_PRIM_CYLINDER) {
            vec3 axis = own[1].y < 0. ? -own[1] : own[1];
            float around, perArc;
            if (roundWall(p-center,axis,n,set.perMeter,around,perArc)) {
                s.at = vec2(around,dot(p-from,axis)*set.perMeter);
                s.u = normalize(cross(axis,n));
                s.v = axis;
                s.perU = perArc*s.u;
                s.perV = set.perMeter*s.v;
                return s;
            }
        }
    }
    vec3 q = transpose(turn)*(p-from);
    wallAxes(transpose(turn)*n,s.u,s.v);
    s.at = set.perMeter*vec2(dot(q,s.u),dot(q,s.v));
    s.u = turn*s.u;
    s.v = turn*s.v;
    s.perU = set.perMeter*s.u;
    s.perV = set.perMeter*s.v;
    return s;
}

vec3 onWall(SetPlace s, vec3 n, vec3 local) { return local.x*s.u+local.y*s.v+local.z*n; }

// The color of the material, varied as in the set, and the relief there. A ray
// of this width along d sees them.
vec3 wearSet(Material m, vec3 p, vec3 n, vec3 d, float width, uint surface, uint face) {
    PictureUse set = pictureUse[firstSet+m.surface-1u];
    SetPlace s = placeInSet(set,p,n,surface,face);
    vec3 across, along;
    footprint(n,d,width,across,along);
    vec2 a = vec2(dot(s.perU,across),dot(s.perV,across)), b = vec2(dot(s.perU,along),dot(s.perV,along));
    vec3 texel = pictureAt(set.color,s.at,a,b).rgb;
    raised = set.normal != 0u;
    if (raised) {
        vec2 normal = pictureAt(set.normal,s.at,a,b).rg, squares = pictureAt(set.squares,s.at,a,b).rg;
        vec2 rest = pictureAt(set.rest,s.at,a,b).rg; // the square along the diagonal, and the roughness
        Relief all_ = readRelief(set.allNormal[0],set.allNormal[1],vec3(set.allSquares[0],set.allSquares[1],set.allSquares[2]));
        wallRelief = readRelief(normal.x,normal.y,vec3(squares,rest.x));
        wallRelief.normal = onWall(s,n,wallRelief.normal);
        wallRelief.allNormal = onWall(s,n,all_.normal);
        wallRelief.allSpread = all_.spread;
        wallRelief.u = s.u;
        wallRelief.v = s.v;
        wallRelief.roughness = rest.y;
        wallSeen = d;
    }
    return min(vec3(m.r,m.g,m.b)*vec3(set.tint[0],set.tint[1],set.tint[2])*texel,vec3(1.));
}
