// MODE 0 ribbon, 1 ordinary ellipsoid, 2 cubic tube, 3 rational tube
struct Source { vec4 p[4]; vec4 side; vec4 pigment; };
layout(std430,binding=0) readonly buffer Plants { Source plant[]; };
layout(std430,binding=1) buffer Count { uint tiles; uint boxes; };
uniform mat4 camera;
uniform vec2 viewport;
uniform vec3 sun;
uniform float gust,time;
uniform bool countBoxes;
out vec3 tint;
out vec3 world;
flat out vec4 q[4];
flat out float phase;
out vec2 kernel;
flat out vec2 axis;
flat out vec2 base;
flat out vec2 lengths;


vec4 value(vec4 a,vec4 b,vec4 c,vec4 d,float u) {
    float v=1.-u;
    return a*v*v*v+3.*b*v*v*u+3.*c*u*u*v+d*u*u*u;
}
vec4 slope(vec4 a,vec4 b,vec4 c,vec4 d,float u) {
    float v=1.-u;
    return 3.*((b-a)*v*v+2.*(c-b)*u*v+(d-c)*u*u);
}
vec2 project(vec4 h) {return (h.xy/h.w+.0)*(.5*viewport)+.5*viewport;}
vec2 perp(vec2 v){return vec2(-v.y,v.x);}
vec3 normalUnit(vec3 d){return d*inversesqrt(max(1.e-16,dot(d,d)));}
void main() {
    int span=gl_InstanceID%N;
    int id=gl_InstanceID/N;
    Source s=plant[id];
    phase=fract(float(id)*.61803399+float(span)*.31);
    vec3 root=s.p[0].xyz;
    float k=gust*(.52+.4*sin(time*3.2-root.x*1.4+root.z*.7)+.08*sin(time*6.+root.x*4.));
    vec3 tip=s.pigment.w*k*vec3(1,-.1,.29);
    vec4 a=s.p[0], b=s.p[1], c=s.p[2]+vec4(.38*tip,0.), d=s.p[3]+vec4(tip,0.);
    vec2 corner=vec2(gl_VertexID&1,gl_VertexID>>1);
    float stepT=1./float(N);
    float lo=float(span)*stepT;
    float hi=lo+stepT;
#if MODE==0 || MODE>=4
    float t=mix(lo,hi,corner.y);
#else
    float t=(lo+hi)*.5;
#endif
#if MODE==5
    // Same path, different parameter speed. Keep this nonuniform
    // spacing visible to measure the cost of sampling a rational span.
    const float ratio=1.65;
    t=ratio*t/(1.+(ratio-1.)*t);
#endif
    vec4 here=value(a,b,c,d,t);
    vec3 tangent=normalUnit(slope(a,b,c,d,t).xyz);
    vec3 normal=normalUnit(cross(s.side.xyz,tangent));
    vec3 side=cross(tangent,normal);
    float light=abs(dot(normal,sun));
    float top=clamp(here.y,0.,1.);
    tint=s.pigment.xyz*(.74+.25*t)*mix(.72,1.05,top)*(.74+.40*light);
    world=here.xyz;
#if MODE==0 || MODE>=4
    float signSide=2.*corner.x-1.;
#if MODE==0
    world+=side*here.w*signSide;
    gl_Position=camera*vec4(world,1);
#else
    // Clip a Gaussian to a strip. The tangent projects to the length
    // axis. Inflate subpixel widths and preserve transverse mass.
    vec4 centre=camera*vec4(world,1);
    vec4 dir=camera*vec4(tangent,0);
    vec4 lateral=camera*vec4(side,0);
    vec2 ndc=centre.xy/max(centre.w,.025);
    vec2 v=viewport*(dir.xy-ndc*dir.w);
    vec2 n=perp(v)*inversesqrt(max(1.e-9,dot(v,v)));
    vec2 width=.5*viewport*(lateral.xy-ndc*lateral.w)*here.w/max(centre.w,.025);
    float sigma=.8*abs(dot(n,width));
    float filtered=sqrt(sigma*sigma+.105);
    kernel=vec2(signSide*2.8,sigma/filtered);
    gl_Position=centre;
    gl_Position.xy+=signSide*2.8*filtered*n*2./viewport*centre.w;
#endif
    if(countBoxes && gl_VertexID==0) {
        bool front=true;
        vec2 low=viewport,high=vec2(0.);
        for(int i=0;i<2;i++){
            float u=lo+float(i)*stepT;
#if MODE==5
            u=ratio*u/(1.+(ratio-1.)*u);
#endif
            vec4 cp=value(a,b,c,d,u);
            vec3 v=normalUnit(slope(a,b,c,d,u).xyz);
            vec3 dx=cp.w*cross(v,normalUnit(cross(s.side.xyz,v)));
            vec4 centreDiag=camera*vec4(cp.xyz,1);
            front=front && centreDiag.w>.025;
#if MODE==0
            vec2 l=project(camera*vec4(cp.xyz-dx,1));
            vec2 r=project(camera*vec4(cp.xyz+dx,1));
#else
            vec4 dirDiag=camera*vec4(v,0);
            vec2 proj=centreDiag.xy/max(centreDiag.w,.025);
            vec2 d=viewport*(dirDiag.xy-proj*dirDiag.w);
            vec2 aSide=perp(d)*inversesqrt(max(1.e-9,dot(d,d)));
            vec4 lat=camera*vec4(dx,0);
            float radius=.4*dot(aSide,viewport*(lat.xy-proj*lat.w))/max(centreDiag.w,.025);
            vec2 delta=2.8*sqrt(radius*radius+.105)*aSide;
            vec2 l=project(centreDiag)-delta, r=project(centreDiag)+delta;
#endif
            low=min(low,min(l,r));high=max(high,max(l,r));
        }
        uvec2 refs=uvec2(max(min(floor(high/16.)+1.,ceil(viewport/16.))-max(floor(low/16.),vec2(0)),vec2(0)));
        if(!front)refs=uvec2(0);
        atomicAdd(tiles,refs.x*refs.y);
        atomicAdd(boxes,uint(refs.x*refs.y>0u));
    }
    return;
#else
    vec4 l=value(a,b,c,d,lo), r=value(a,b,c,d,hi);
    vec4 m=l+slope(a,b,c,d,lo)*(stepT/3.);
    vec4 n=r-slope(a,b,c,d,hi)*(stepT/3.);
    vec4 L=camera*vec4(l.xyz,1.), R=camera*vec4(r.xyz,1.);
    vec4 M=camera*vec4(m.xyz,1.), H=camera*vec4(n.xyz,1.);
    // Perspective close to the eye is not a well-conditioned screen curve.
    if(min(min(L.w,R.w),min(M.w,H.w))<.025){
        gl_Position=vec4(2,2,2,1); return;
    }
    vec2 A=project(L), B=project(R);
#if MODE==1
    // A depth-varying chord projected by its endpoints can shoot across
    // the viewport. Use the perspective Jacobian at the ellipsoid centre.
    vec4 centre=(L+R)*.5, delta=R-L;
    if(centre.w-1.24*abs(delta.w)<.025) {
        gl_Position=vec4(2,2,2,1); return;
    }
    vec2 halfAxis=.25*viewport*(delta.xy-centre.xy/centre.w*delta.w)/centre.w;
    A=project(centre)-halfAxis;
    B=project(centre)+halfAxis;
#endif
    vec2 dir=B-A;
    float lengthPx=max(length(dir),.0001);
    axis=dir/lengthPx;
    if(lengthPx<.001) axis=vec2(1,0);
    vec2 across=perp(axis);
    vec4 mid=camera*vec4(world,1.);
    vec4 lateral=camera*vec4(side,0.);
    vec2 shift=.5*viewport*(lateral.xy-mid.xy/mid.w*lateral.w);
    float px=abs(dot(shift,across));
    float scale=sqrt(px*px+.0025*dot(shift,shift));
    // Approximate the ribbon thickness with an oriented Gaussian. Keep
    // the integral in the transverse direction after pixel filtering.
    float radius=scale*here.w/mid.w;
    base=A;

    vec2 lower,upper;
#if MODE==1
    // One ellipsoid per chord. Standard deviations in pixels.
    lengths=vec2(lengthPx*.44,radius*.8);
    lower=vec2(.5*lengthPx,0.)-2.8*lengths-vec2(1.);
    upper=vec2(.5*lengthPx,0.)+2.8*lengths+vec2(1.);
    base=(A+B)*.5;
#else
    // Reparameterize the same span with positive rational weights.
    // Homogeneous xy already includes perspective. z stores width in pixels * w.
    q[0]=vec4(A*L.w,scale*l.w,L.w);
    q[1]=vec4(project(M)*M.w,scale*m.w,M.w);
    q[2]=vec4(project(H)*H.w,scale*n.w,H.w);
    q[3]=vec4(B*R.w,scale*r.w,R.w);
#if MODE==3
    const float weight=1.65;
    q[1]*=weight; q[2]*=weight*weight; q[3]*=weight*weight*weight;
#endif
    vec2 h1=project(M)-A,h2=project(H)-A;
    vec2 a1=vec2(dot(axis,h1),dot(across,h1));
    vec2 a2=vec2(dot(axis,h2),dot(across,h2));
    float maxRadius=max(max(l.w/L.w,r.w/R.w),max(m.w/M.w,n.w/H.w))*scale;
    float pad=2.8*maxRadius*.8+1.;
    lower=min(vec2(0.),min(a1,a2))-pad;
    upper=max(vec2(lengthPx,0.),max(a1,a2))+pad;
    lengths=vec2(lengthPx,0.);
#endif

    vec2 offset=mix(lower,upper,corner);
    vec2 p=A+axis*offset.x+across*offset.y;
    float depth=mix(L.z/L.w,R.z/R.w,clamp(offset.x/lengthPx,0.,1.));
    gl_Position=vec4(2.*p/viewport-1.,depth,1.);
    if(countBoxes && gl_VertexID==0) {
        // Conservative axis-aligned bin count for a 16x16 reference tiler.
        vec2 size=(upper-lower)*.5;
        vec2 extent=abs(axis)*size.x+abs(across)*size.y;
        vec2 center=A+axis*(lower.x+size.x)+across*(lower.y+size.y);
        vec2 low=max(floor((center-extent)/16.),vec2(0));
        vec2 high=min(floor((center+extent)/16.)+1.,ceil(viewport/16.));
        uvec2 refs=uvec2(max(high-low,vec2(0)));
        atomicAdd(tiles,refs.x*refs.y);
        atomicAdd(boxes,uint(refs.x*refs.y>0u));
    }
#endif
}
