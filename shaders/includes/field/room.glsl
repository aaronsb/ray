const uint D = 256u, F = 512u, layer = 5u*F*F;
const float room = 5.;
const vec3 middle = vec3(0.,2.5,0.);
const vec3 normals[5] = vec3[](vec3(0,1,0),vec3(0,-1,0),vec3(0,0,1),vec3(1,0,0),vec3(-1,0,0));
bool shifted() { return (pc.fieldFlags&4u)!=0u; }
vec3 center(uint i) {
    CSGPrimitive p = csgPrimitives[csgNodes[i].left];
    return vec3(p.x,p.y,p.z);
}
vec4 ball(uint i) {
    return vec4(center(i)+(i==7u && shifted()?vec3(.65,0.,1.35):vec3(0.)), csgPrimitives[csgNodes[i].left].param0);
}
vec3 albedo(uint i) {
    Material m = materials[csgNodes[i].materialId];
    return vec3(m.r,m.g,m.b);
}
vec3 power() { return albedo(5u)*materials[csgNodes[5].materialId].emissive; }
vec2 panelSize() {
    CSGPrimitive p=csgPrimitives[csgNodes[5].left];
    return vec2(p.param0,p.param2);
}
vec3 panel() { return center(5u)-vec3(0,csgPrimitives[csgNodes[5].left].param1,0); }
vec3 pointOn(uint face,vec2 st) {
    vec2 q=(st-.5)*room;
    return middle - 2.5*normals[face] + (face<2u?vec3(q.x,0,q.y):face==2u?vec3(q,0):vec3(0,q.y,q.x));
}
vec2 chart(uint face,vec3 p) {
    vec3 q=(p-middle)/room;
    return .5+(face<2u?q.xz:face==2u?q.xy:q.zy);
}
uint address(uint face,ivec2 ij,uint size) {
    uvec2 xy=uvec2(clamp(ij,ivec2(0),ivec2(size-1u)));
    return (face*size+xy.y)*size+xy.x;
}
// Parallax correction for the open-front room map. Layer 5 is the opening.
uint roomMap(vec3 p, vec3 d, out vec3 dest) {
    vec3 edge = mix(vec3(-2.5),vec3(2.5),greaterThan(d,vec3(0.)));
    vec3 depth=(edge+middle-p)/mix(d,vec3(1e-12),lessThan(abs(d),vec3(1e-12)));
    float t=min(depth.x,min(depth.y,depth.z));
    dest=p+t*d;
    if (t<0.) return 5u;
    if (t==depth.y) return d.y>0.?1u:0u;
    if (t==depth.x) return d.x>0.?4u:3u;
    return d.z>0.?5u:2u;
}
bool blocks(vec3 p,vec3 d,vec4 b) {
    vec3 delta=b.xyz-p;
    float a=dot(delta,d);
    return a>0. && dot(delta,delta)-a*a < b.w*b.w;
}

// Spatial dependency mask for the changeable lower 1.6 units of the room.
// Rasterize the entire beam's conservative xz bounds, including empty cells.
uvec2 footprint(vec2 lo,vec2 hi) {
    ivec2 a=clamp(ivec2(floor((lo-.000001+2.5)*1.6)),ivec2(0),ivec2(7));
    ivec2 b=clamp(ivec2(floor((hi+2.5)*1.6)),ivec2(0),ivec2(7));
    uvec2 bits=uvec2(0);
    uint row=((1u<<uint(b.x-a.x+1))-1u)<<uint(a.x);
    for(int z=a.y;z<=b.y;z++) bits[z/4] |= row<<uint((z%4)*8);
    return bits;
}
uvec2 pathCells(vec3 p) {
    if (p.y>1.6001) return uvec2(0);
    float t=(1.6001-p.y)/(panel().y-p.y);
    vec2 q=mix(p.xz,panel().xz,t);
    return footprint(min(p.xz,q-t*panelSize()),max(p.xz,q+t*panelSize()));
}
void measureDirect(bool partial) {
    uint face=gl_GlobalInvocationID.z;
    uvec2 xy=gl_GlobalInvocationID.xy;
    uint id=address(face,ivec2(xy),D);
    vec3 p=pointOn(face,(vec2(xy)+.5)/float(D));
    if (partial) {
        vec2 c=center(7u).xz;
        vec2 other=c+vec2(.65,1.35);
        float r=ball(7u).w;
        uvec2 dirty=footprint(c-r,c+r)|footprint(other-r,other+r);
        if (all(equal(gi.cells[id]&dirty,uvec2(0)))) return;
    } else gi.cells[id]=pathCells(p);
    countWork(4u);
    vec3 n=normals[face];
    vec4 a=ball(6u),b=ball(7u);
    vec2 size=panelSize();
    vec3 light=panel();
    float sum=0.;
    // Integrate only the emitting underside. The ceiling cannot sample a
    // nearly coincident emitter, and no stochastic fallback enters display.
    if (p.y<light.y) {
        for(int i=0;i<128;i++) {
            vec2 st=vec2((float(i)+.5)/128.,float(bitfieldReverse(uint(i)))*2.3283064365e-10+.00390625);
            vec2 off=(st*2.-1.)*size;
            vec3 d=light+vec3(off.x,0.,off.y)-p;
            float inv=1./dot(d,d);
            d*=sqrt(inv);
            if (!blocks(p,d,a) && !blocks(p,d,b))
                sum+=max(0.,dot(n,d))*d.y*inv;
        }
    }
    gi.direct[id]=sum*(4.*size.x*size.y/(128.*PI));
}

// Each deposit belongs to a transport layer. Flux units are linear,
// normalized at display time, so moving one sphere preserves the other.
void deposit(vec3 p,vec3 d,uint channel,float flux) {
    vec3 q;
    uint f=roomMap(p,d,q);
    if (f>=5u || flux<=0.) return;
    uint id=address(f,ivec2(chart(f,q)*float(F)),F);
    atomicAdd(gi.flux[channel*layer+id],uint(round(flux*65536.)));
}
// A chord has the same interior incidence angle at each end.
vec3 throughSphere(vec3 p, vec3 n, vec3 d, vec3 centerPoint, float ior, out vec3 end) {
    vec3 inside=refract(d,n,1./ior);
    end=p-2.*dot(p-centerPoint,inside)*inside;
    return refract(inside,normalize(centerPoint-end),ior);
}
void photons() {
    uint obj=6u+gl_GlobalInvocationID.z;
    uint pass=obj==6u?pc.fieldFrame:pc.causticPasses;
    if (pass>=1024u) return;
    vec4 b=ball(obj);
    uvec2 xy=gl_GlobalInvocationID.xy;
    rngState=pcgHash((xy.y*256u+xy.x) ^ pcgHash(pass));
    vec2 size=panelSize();
    vec2 off=(2.*vec2(rand(),rand())-1.)*size;
    vec3 src=panel()+vec3(off.x,0,off.y);
    vec3 axis=b.xyz-src;
    float dist=length(axis);
    axis/=dist;
    float extent=1.-sqrt(1.-b.w*b.w/(dist*dist));
    vec2 uv=(vec2(xy)+vec2(rand(),rand()))/256.;
    float z=1.-extent*uv.x;
    float angle=2.*PI*uv.y;
    vec3 u=normalize(cross(axis,vec3(1,0,0)));
    vec3 d=axis*z+sqrt(max(0.,1.-z*z))*(cos(angle)*u+sin(angle)*cross(axis,u));
    float t=dist*z-sqrt(max(0.,b.w*b.w-dist*dist*(1.-z*z)));
    vec3 p=src+t*d;
    vec3 n=normalize(p-b.xyz);
    float weight=-d.y*(4.*size.x*size.y)*2.*extent*(512.*512./(65536.*25.));
    if (obj==6u) {
        deposit(p,reflect(d,n),0u,weight);
        return;
    }
    Material glass=materials[csgNodes[7].materialId];
    float f=fresnel(clamp(dot(-d,n),0.,1.),glass.ior);
    deposit(p,reflect(d,n),1u,weight*f);
    for (uint c=0u; c<3u; ++c) {
        float ior=spectralIOR(glass,float(c)-1.);
        vec3 end;
        vec3 outDir=throughSphere(p,n,d,b.xyz,ior,end);
        float exitF=fresnel(clamp(dot(outDir,normalize(end-b.xyz)),0.,1.),ior);
        deposit(end,outDir,2u+c,weight*(1.-f)*(1.-exitF));
    }
}

// The first-bounce estimator only reads finite, pre-integrated direct radiance.
void updateGI(bool background) {
    uint job=gl_WorkGroupID.x, id,tier=0u;
    if (background) {
        // Coprime permutation spreads each pass across every wall.
        id=((pc.fieldFrame%80u*64u+job)*1597u)%(5u*area);
    } else {
        id=nextPatch(job,tier);
        if (id>=patches) return;
    }
    uint face=id/area;
    uint batch=gi.samples[id].batches;
    if (gi.samples[id].status!=0u) return;
    vec3 p=pointOn(face,(vec2(id%side,(id/side)%side)+.5)/float(side));
    uint lane=gl_LocalInvocationIndex;
    rngState=pcgHash((id*256u+lane)^pcgHash(batch));
    vec3 d=cosineWeightedHemisphere(normals[face]);
    vec3 q;
    uint dst=roomMap(p,d,q);
    vec3 light=vec3(0.);
    if (dst<5u && !blocks(p,d,ball(6u)) && !blocks(p,d,ball(7u))) {
        uint index=address(dst,ivec2(chart(dst,q)*float(D)),D);
        light=albedo(dst)*power()*gi.direct[index];
    }
    integratePatch(id,light,256u,false);
    if (lane==0u) {
        countWork(batch==0u?0u:1u);
        if(background) countWork(2u);
        else if(tier>0u) countWork(tier+5u);
    }
}
