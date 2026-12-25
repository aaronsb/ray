// Inverse projection of surface-aligned Gaussian grids. The planar charts
// provide the spatial index: only the local kernel footprint is evaluated.
// No stochastic eye shader or screen history participates in display.
vec3 indirect(uint f,vec2 st,vec3 p,bool primary) {
    vec2 uv=st*float(side)-.5;
    ivec2 middleCell=ivec2(round(uv));
    vec3 sum=vec3(0.);
    float weight=0.;
    for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
        ivec2 cell=middleCell+ivec2(x,y);
        uint id=address(f,cell,side);
        uint status=gi.samples[id].status, batches=gi.samples[id].batches;
        if(primary && status==0u && x==0 && y==0)
            requestPatch(id,batches==0u?0u:2u,p,room/float(side));
        vec3 value=gi.samples[id].mean;
        if (debugField()) {
            value=batches==0u?vec3(.01,.14,.85):status==1u?vec3(.02,.7,.18):
                  status==2u?vec3(1.,.03,.33):vec3(1.,.39,.01);
        } else if(batches==0u) continue;
        vec2 d=vec2(cell)-uv;
        float w=exp(-1.4*dot(d,d))*(1.-smoothstep(1.,2.25,dot(d,d)));
        sum+=w*value;
        weight+=w;
    }
    return sum/max(weight,1.e-7);
}

vec3 readField(uint f,vec3 p,bool primary) {
    vec2 st=chart(f,p);
    vec3 bounce=indirect(f,st,p,primary);
    if(debugField()) return bounce;
    if(showBounce()) return 6.*bounce;
    vec2 uv=st*float(D)-.5;
    ivec2 cell=ivec2(round(uv));
    float weight=0., direct=0.;
    for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
        ivec2 c=cell+ivec2(x,y);
        vec2 d=vec2(c)-uv;
        float w=exp(-1.9*dot(d,d));
        direct+=w*gi.direct[address(f,c,D)];
        weight+=w;
    }
    direct/=weight;
    uv=st*float(F)-.5;
    cell=ivec2(round(uv));
    vec2 flux=vec2(0.);
    vec3 through=vec3(0.);
    weight=0.;
    for(int y=-1;y<=1;y++) for(int x=-1;x<=1;x++) {
        ivec2 c=cell+ivec2(x,y);
        vec2 d=vec2(c)-uv;
        float w=exp(-1.2*dot(d,d));
        uint idx=address(f,c,F);
        flux+=w*vec2(gi.flux[idx],gi.flux[idx+layer]);
        through+=w*vec3(gi.flux[idx+2u*layer],gi.flux[idx+3u*layer],gi.flux[idx+4u*layer]);
        weight+=w;
    }
    float ma=min(float(pc.fieldFrame+1u),1024.);
    float mb=min(float(pc.causticPasses+1u),1024.);
    flux/=weight*65536.*vec2(ma,mb);
    through/=weight*65536.*mb;
    vec3 glass=albedo(7u);
    vec3 focused=power()*(flux.x*albedo(6u)+flux.y+glass*glass*through);
    if(showFlux()) return vec3(1.)-exp(-focused*14.);
    return albedo(f)*(power()*direct+bounce+focused);
}

// Room-box parallax for directional field lookups. The panel is a
// deterministic emissive rectangle, including when seen through a sphere.
vec3 environment(vec3 p,vec3 d) {
    vec3 q;
    uint face=roomMap(p,d,q);
    if(face==5u) return vec3(0.);
    if(face==1u && d.y>0.) {
        vec2 diff=p.xz+(panel().y-p.y)*d.xz/d.y-panel().xz;
        if(all(lessThan(abs(diff),panelSize()))) return power();
    }
    return readField(face,q,false);
}
// Stratified area quadrature over the five room charts and the panel.
// Keep the light field common to both finishes for an immediate comparison.
void cacheGlossyInputs() {
    uint i=gl_WorkGroupID.x*256u+gl_LocalInvocationIndex;
    if(i>=336u) return;
    uint f=i/64u;
    uint dim=f==5u ? 4u : 8u;
    vec2 uv=(vec2(i%dim,(i%64u)/dim)+.5)/float(dim);
    vec3 p,rgb;
    float areaPerSample;
    if(f==5u) {
        vec2 off=panelSize()*(2.*uv-1.);
        p=panel()+vec3(off.x,0.,off.y);
        areaPerSample=4.*panelSize().x*panelSize().y/16.;
        rgb=power();
    } else {
        p=pointOn(f,uv);
        areaPerSample=room*room/64.;
        rgb=vec3(0.);
        // Average across each patch so bright caustics don't act as point lights.
        for(int a=0;a<4;a++) for(int b=0;b<4;b++) {
            vec2 st=uv+(vec2(a,b)-1.5)/32.;
            rgb+=readField(f,pointOn(f,st),false)/16.;
        }
        if(f==1u && all(lessThan(abs(p.xz-panel().xz),panelSize()))) rgb=vec3(0.);
    }
    gi.glossyPosition[i]=vec4(p,areaPerSample);
    gi.glossyLight[i]=vec4(rgb,0.);
}

// GGX distribution and Smith masking. There is no per-frame random input.
vec3 roughMetal(vec3 p,vec3 n,vec3 v,vec3 tint,float roughness) {
    float alpha=roughness*roughness;
    float a2=alpha*alpha;
    float nv=clamp(dot(n,v),.0001,1.);
    float gv=2./(nv+sqrt(a2+(1.-a2)*nv*nv));
    vec3 sum=vec3(0.);
    for(uint i=0u;i<336u;i++) {
        vec4 samplePos=gi.glossyPosition[i];
        vec3 l=samplePos.xyz-p;
        float d2=dot(l,l);
        l*=inversesqrt(max(d2,1.e-7));
        float nl=dot(n,l);
        if(nl<=0.) continue;
        vec3 faceNormal=normals[i<320u?i/64u:1u];
        float omega=max(0.,-dot(faceNormal,l))*samplePos.w/(d2+samplePos.w/PI);
        vec3 h=normalize(l+v);
        float nh=clamp(dot(n,h),0.,1.);
        // Include the angular footprint of nearby patches in the lobe.
        float spread=min(1.,a2+.14*samplePos.w/max(d2,.0001));
        float denom=1.+(spread-1.)*nh*nh;
        float dist=spread/(PI*denom*denom);
        float gl=2.*nl/(nl+sqrt(a2+(1.-a2)*nl*nl));
        vec3 fr=mix(tint,vec3(1.),pow(clamp(1.-dot(v,h),0.,1.),5.));
        sum+=gi.glossyLight[i].xyz*fr*(omega*.25*dist*gv*gl);
    }
    return sum;
}

vec3 sphereColor(uint id,vec3 p,vec3 d) {
    vec4 b=ball(id);
    vec3 n=normalize(p-b.xyz);
    vec3 tint=albedo(id);
    if(id==6u && (pc.fieldFlags&16u)==0u && !debugField() && !showFlux()) {
        float roughness=materials[csgNodes[id].materialId].roughness;
        if(roughness>0.) return roughMetal(p,n,-d,tint,roughness);
    }
    vec3 refl=environment(p,reflect(d,n));
    if(id==6u) return tint*refl;
    Material glass=materials[csgNodes[id].materialId];
    float f=fresnel(clamp(-dot(n,d),0.,1.),glass.ior);
    vec3 transmitted;
    for (int c=0; c<3; ++c) {
        vec3 end;
        vec3 outgoing=throughSphere(p,n,d,b.xyz,spectralIOR(glass,float(c)-1.),end);
        vec3 radiance=environment(end,outgoing);
        if (glass.dispersion == 0.) return mix(tint*tint*radiance,refl,f);
        transmitted[c]=radiance[c];
    }
    return mix(tint*tint*transmitted,refl,f);
}

// The analytic projector has no photon hash. Reuse binding 15 for
// the same packed primary samples as the general camera export pass.
#include "primary.glsl"
layout(std430, binding=15) buffer RoomHits { uint header[5]; uint hits[]; };
uint roomSurface;
vec3 projectScene(vec3 d, out vec4 sampleHit) {
    sampleHit=vec4(0.);
    roomSurface=0u;
    vec3 eye=pc.camPos;
    // Project analytic sphere silhouettes and recover their surface normals.
    float closest=1.e6;
    uint obj=0u;
    for(uint i=6u;i<=7u;i++) {
        vec4 b=ball(i);
        vec3 delta=b.xyz-eye;
        float z=dot(delta,d);
        vec3 off=delta-z*d;
        float r2=b.w*b.w-dot(off,off);
        if(r2<=0.) continue;
        float front=z-sqrt(r2);
        if(front>0. && front<closest) { closest=front; obj=i; }
    }
    if(obj!=0u) {
        sampleHit=vec4(closest,normalize(eye+d*closest-ball(obj).xyz));
        roomSurface=obj;
        return pc.updateGI==11u ? vec3(0.) : sphereColor(obj,eye+d*closest,d);
    }

    // Inverse planar homographies for the room. Render interior surfaces
    // as a cutaway so the field remains visible as the camera orbits.
    uint face=5u;
    vec3 q=vec3(0.);
    for(uint f=0u;f<5u;f++) {
        vec3 n=normals[f];
        float a=-dot(d,n);
        if (a<=.000001) continue;
        float depth=(dot(eye-middle,n)+2.5)/a;
        if(depth<=0. || depth>=closest) continue;
        vec3 pos=eye+d*depth;
        if (any(greaterThan(abs(chart(f,pos)-.5),vec2(.500001)))) continue;
        q=pos;
        face=f;
        closest=depth;
    }
    if(face>=5u) return vec3(0.);
    sampleHit=vec4(closest,normals[face]);
    roomSurface=face;
    if(face==1u) {
        vec2 offset=eye.xz+(panel().y-eye.y)*d.xz/d.y-panel().xz;
        if (all(lessThan(abs(offset),panelSize()))) { roomSurface=5u; return power(); }
    }
    return pc.updateGI==11u ? vec3(0.) : readField(face,q,true);
}
vec3 roomDisplay(vec3 rgb) {
    float peak=max(rgb.r,max(rgb.g,rgb.b));
    if(peak>.55 && !debugField() && !showFlux())
        rgb*=(.55+.45*(peak-.55)/(peak-.1))/peak;
    return pow(clamp(rgb,0.,1.),vec3(1./2.2));
}

void sampleRoom(uint i) {
    if (i>=pc.sliceIndex) return;
    uint k=12u*i, face=hits[k+3u];
    vec3 p=uintBitsToFloat(uvec3(hits[k],hits[k+1u],hits[k+2u]));
    vec3 d=uintBitsToFloat(uvec3(hits[k+8u],hits[k+9u],hits[k+10u]));
    float reach=uintBitsToFloat(hits[k+11u]);
    if (face>=6u && reach>0.) {
        // The cutaway walls allow exterior views. Only the other sphere
        // can obscure a point on the visible hemisphere.
        vec4 other=ball(13u-face);
        float t=clamp(dot(p-other.xyz,d),0.,reach);
        if (length(p-d*t-other.xyz)<other.w) { hits[k+11u]=0u; return; }
    }
    vec3 rgb=face>=6u ? sphereColor(face,p,d) : face==5u ? power() : readField(face,p,false);
    hits[k+11u]=packUnorm4x8(vec4(roomDisplay(rgb),1.));
}

void main() {
    if (pc.updateGI==13u) { sampleRoom(gl_WorkGroupID.x*256u+gl_LocalInvocationIndex); return; }
    // This lab deliberately assumes the supplied Cornell chart order.
    if(pc.numCSGNodes!=8u || pc.numCSGPrimitives!=8u) return;
    if(pc.updateGI==6u) { cacheGlossyInputs(); return; }
    if(pc.updateGI==1u || pc.updateGI==4u) { updateGI(pc.updateGI==4u); return; }
    if(pc.updateGI==2u || pc.updateGI==5u) { measureDirect(pc.updateGI==5u); return; }
    if(pc.updateGI==3u) { photons(); return; }
    uvec2 px=gl_GlobalInvocationID.xy;
    if(px.x>=pc.width || px.y>=pc.height) return;
    vec3 f=normalize(pc.camTarget-pc.camPos);
    vec3 r=normalize(cross(f,cam.camUp.xyz));
    vec3 up=cross(r,f);
    vec2 st=(vec2(px)+.5-.5*vec2(pc.width,pc.height))*(cam.prevCamPos.w/float(pc.height));
    vec4 sampleHit;
    if(pc.updateGI==11u) {
        vec3 ray=f+st.x*r-st.y*up;
        projectScene(normalize(ray), sampleHit);
        sampleHit.x/=length(ray);
        uint start=4u*(px.y*pc.width+px.x);
        hits[start]=floatBitsToUint(sampleHit.x);
        hits[start+1u]=packPrimaryNormal(sampleHit.yzw);
        hits[start+2u]=roomSurface;
        hits[start+3u]=uint(csgNodes[roomSurface].materialId);
        return;
    }
    // Fixed spatial samples keep silhouettes stable without camera history.
    vec3 rgb=vec3(0.);
    for(int i=0;i<4;i++) {
        vec2 offset=vec2((2*i+1)%8,(6*i+3)%8)/8.-.5;
        vec2 uv=st+offset*cam.prevCamPos.w/float(pc.height);
        rgb+=.25*projectScene(normalize(f+uv.x*r-uv.y*up),sampleHit);
    }
    imageStore(outputImage,ivec2(px),vec4(roomDisplay(rgb),1.));
}
