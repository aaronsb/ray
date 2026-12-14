import R from './vendor/rapier.mjs';
const $ = selector => document.querySelector(selector);
const canvas = $('canvas');
const gl = canvas.getContext('webgl2', {antialias:false});
function fail(message) {
  $('pre').textContent = message;
  throw Error(message);
}
if (!gl || !gl.getExtension('EXT_color_buffer_float'))
  fail('Requires WebGL 2 and EXT_color_buffer_float.');

// Clip a ray against each solid's supporting planes. The face normals
// and plane distances are shared by both passes.
const common = `#version 300 es
precision highp float;
precision highp int;
uniform highp sampler2D facets;
uniform vec4 bodies[48]; // xyz position, then facet count or negative primitive ID
uniform int count;
uniform vec3 light;
uniform float baseIOR, spread;
float ior=1.;
vec3 absorption(int id){
  if(id%4==0) return vec3(.09,2.8,1.45);
  if(id%4==1) return vec3(1.85,1.35,.06);
  if(id%4==2) return vec3(.04,.72,2.9);
  return vec3(.22,.12,.09);
}
uniform int pattern;
// Perspective slide coordinates, evaluated before any refraction.
float projection(vec3 ray){
  if(ray.y>=0.) return 0.;
  vec2 uv=ray.xz/(-ray.y*vec2(.49,.395));
  float aperture=1.-smoothstep(.975,1.,max(abs(uv.x),abs(uv.y)));
  if(pattern==1) return aperture;
  vec2 line=abs(fract(uv*vec2(5.,4.)+.5)-.5);
  float distanceToLine=pattern==2?line.x:min(line.x,line.y);
  return aperture*mix(2.5,.42,smoothstep(.045,.085,distanceToLine));
}
const vec3 box = vec3(2.,2.,2.);
const float eps = .0003;
vec3 center(int id) {
  return bodies[id].xyz;
}
struct Hit {float t; vec3 n; int id;};
// The first texel stores the rotated local Y axis and radius.
// The second stores half-height. Intersect in axial/radial coordinates.
Hit curved(vec3 q,vec3 d,int id,bool inside,int kind){
  vec4 info=texelFetch(facets,ivec2(0,id),0);
  vec3 axis=info.xyz;
  float r=info.w;
  Hit miss=Hit(100.,vec3(0),-1);
  if(kind==1){
    float b=dot(q,d), det=b*b-dot(q,q)+r*r;
    if(det<0.) return miss;
    float t=-b+(inside?1.:-1.)*sqrt(det);
    if(t<=0.) return miss;
    return Hit(t,(inside?-1.:1.)*normalize(q+t*d),id);
  }
  float h=texelFetch(facets,ivec2(1,id),0).x;
  float y=dot(axis,q), dy=dot(axis,d);
  vec3 u=q-y*axis, v=d-dy*axis;
  // For a cone the radius decreases linearly to zero at +h.
  float slope=kind==3?r/(2.*h):0.;
  float radius=r-slope*(y+h);
  float a=dot(v,v)-slope*slope*dy*dy;
  float b=dot(u,v)+radius*slope*dy;
  float c=dot(u,u)-radius*radius;
  float det=b*b-a*c;
  Hit best=miss;
  for(int i=0;i<2;i++){
    float side=i==0?-1.:1.;
    if(abs(dy)>.000001 && (kind==2 || i==0)){
      float t=(side*h-y)/dy;
      vec3 offset=u+t*v;
      if(t>0. && t<best.t && dot(offset,offset)<=r*r)
        best=Hit(t,side*axis,id);
    }
    if(det<0.) continue;
    // Use the conjugate root to avoid cancellation near the surface.
    float k=-b-sign(b==0.?1.:b)*sqrt(det);
    if((i==0 && abs(a)<1.e-7) || (i==1 && abs(k)<1.e-10)) continue;
    float t=i==0?k/a:c/k;
    float height=y+t*dy;
    if(t<=0. || t>=best.t || abs(height)>h) continue;
    vec3 n=u+t*v+axis*slope*(radius-slope*t*dy);
    best=Hit(t,dot(n,n)>1.e-12?normalize(n):axis,id);
  }
  if(inside) best.n=-best.n;
  if(dot(best.n,d)>=0.) return miss;
  return best;
}
uniform highp sampler2D meshes;
vec4 recordAt(int i){
  return texelFetch(meshes,ivec2(i%1024,i/1024),0);
}
vec3 rotateBy(vec4 r,vec3 v){
  return v+2.*cross(r.xyz,cross(r.xyz,v)+r.w*v);
}
// Nodes in preorder skip entire subtrees when their box is missed.
Hit meshHit(vec3 q,vec3 d,int id,int root){
  vec4 rot=texelFetch(facets,ivec2(0,id),0);
  vec4 inv=vec4(-rot.xyz,rot.w);
  q=rotateBy(inv,q);
  d=rotateBy(inv,d);
  vec3 invD=1./mix(d,vec3(1.e-10),lessThan(abs(d),vec3(1.e-10)));
  int node=root, endNode=int(recordAt(root).w);
  Hit best=Hit(100.,vec3(0),-1);
  while(node<endNode){
    vec4 lo=recordAt(node),hi=recordAt(node+1);
    vec3 a=(lo.xyz-q)*invD,b=(hi.xyz-q)*invD;
    vec3 nearT=min(a,b),farT=max(a,b);
    if(max(max(nearT.x,nearT.y),max(nearT.z,0.))>
       min(min(farT.x,farT.y),min(farT.z,best.t))){
      node=int(lo.w);
      continue;
    }
    node+=2;
    for(int i=0;i<int(hi.w);i++){
      ivec3 tri=ivec3(recordAt(node++).xyz);
      vec3 v=recordAt(tri.x).xyz;
      vec3 e=recordAt(tri.y).xyz-v,f=recordAt(tri.z).xyz-v;
      vec3 h=cross(d,f),s=q-v,k=cross(s,e);
      float det=dot(e,h);
      if(abs(det)<1.e-12) continue;
      float u=dot(s,h)/det,w=dot(d,k)/det,t=dot(f,k)/det;
      if(u<0. || w<0. || u+w>1. || t<.00001 || t>=best.t) continue;
      vec3 n=(1.-u-w)*recordAt(tri.x+1).xyz+
        u*recordAt(tri.y+1).xyz+w*recordAt(tri.z+1).xyz;
      vec3 flatN=normalize(cross(e,f))*sign(det);
      if(dot(n,flatN)<0.) n=-n;
      if(dot(n,d)>-.0001) n=flatN;
      best=Hit(t,rotateBy(rot,normalize(n)),id);
    }
  }
  return best;
}
int material(int id){
  return int(texelFetch(facets,ivec2(63,id),0).x);
}
void metal(inout vec3 p,inout vec3 d,Hit h,inout vec3 power){
  int m=material(h.id);
  vec3 base=m==1?vec3(.62,.66,.71):m==2?vec3(1.,.71,.25):vec3(.96,.54,.38);
  power*=mix(base,vec3(1),pow(clamp(1.+dot(d,h.n),0.,1.),5.));
  d=reflect(d,h.n);
  p+=eps*d;
}
Hit solid(vec3 p, vec3 d, int id, bool inside) {
  vec3 q=p-center(id);
  // Reject rays outside the enclosing sphere before fetching facets.
  float along=dot(q,d);
  if(dot(q,q)-min(along,0.)*min(along,0.)>.161)
    return Hit(100.,vec3(0),-1);
  if(bodies[id].w<-3.) return meshHit(q,d,id,int(-bodies[id].w));
  if(bodies[id].w<0.) return curved(q,d,id,inside,int(-bodies[id].w));
  float lo=-100., hi=100.;
  vec3 a=vec3(0), b=a;
  for(int i=0;i<int(bodies[id].w);i++){
    vec4 face=texelFetch(facets,ivec2(i,id),0);
    vec3 n=face.xyz;
    float v=dot(n,d), s=face.w-dot(n,q);
    if(abs(v)<.000001){
      if(s<0.) return Hit(100.,a,-1);
      continue;
    }
    float t=s/v;
    if(v<0. && t>lo){lo=t;a=n;}
    if(v>0. && t<hi){hi=t;b=n;}
    if(lo>hi) return Hit(100.,a,-1);
  }
  float t=inside?hi:lo;
  if(lo>hi || t<=0.) return Hit(100.,a,-1);
  return Hit(t,inside?-b:a,id);
}
Hit nearest(vec3 p, vec3 d){
  Hit best=Hit(100.,vec3(0),-1);
  for(int i=0;i<count;i++){
    Hit candidate=solid(p,d,i,false);
    if(candidate.t<best.t) best=candidate;
  }
  return best;
}
// Open front (+Z). Interior normals point into the room.
Hit wall(vec3 p, vec3 d){
  vec3 t=(box*sign(d)-p)/mix(d,vec3(.0000001),equal(d,vec3(0)));
  t=mix(t,vec3(100.),equal(d,vec3(0)));
  if(t.x<t.y && t.x<t.z) return Hit(t.x,vec3(-sign(d.x),0,0),d.x<0.?0:1);
  if(t.y<t.z) return Hit(t.y,vec3(0,-sign(d.y),0),d.y<0.?2:3);
  return Hit(t.z,vec3(0,0,1),d.z<0.?4:-1);
}
vec2 atlas(vec3 p,int face){
  vec2 uv=face<2?p.zy:(face<4?p.xz:p.xy);
  return (vec2(face%3,face/3)+clamp(.5+.25*uv,.009,.991))/vec2(3,2);
}
float fresnel(float c){
  float r=(ior-1.)/(ior+1.);
  return r*r+(1.-r*r)*pow(clamp(1.-c,0.,1.),5.);
}
// Travel to the exit, reflecting internally whenever Snell's law
// gives no transmitted direction. Weight the transmitted branch.
bool glass(inout vec3 p,inout vec3 d,Hit hit,inout vec3 power){
  power*=1.-fresnel(-dot(d,hit.n));
  d=refract(d,hit.n,1./ior);
  for(int i=0;i<8;i++){
    p+=eps*d;
    Hit h=solid(p,d,hit.id,true);
    if(h.id<0) return false;
    p+=h.t*d;
    power*=exp(-h.t*absorption(hit.id));
    vec3 outDir=refract(d,h.n,ior);
    if(dot(outDir,outDir)>.5){
      power*=1.-fresnel(-dot(outDir,h.n));
      d=outDir;
      p+=eps*d;
      return true;
    }
    d=reflect(d,h.n);
  }
  return false;
}
`;

const photons = common + `
out vec3 flux;
uniform int grid, bands;
// Overlapping color responses across a red-to-violet sweep.
// Normalize each channel so changing quality preserves white light.
vec3 response(float t){
  return max(vec3(0),1.-abs(t-vec3(0.,.5,1.))*2.4);
}
void main(){
  gl_Position=vec4(2,2,2,1);
  gl_PointSize=5.;
  flux=vec3(0);
  // Sample the entire projector once, independent of the pile size.
  int band=gl_VertexID/(grid*grid);
  float t=float(band)/float(max(1,bands-1));
  ior=max(1.001,baseIOR+spread*(2.*t-1.));
  vec2 xy=(vec2(gl_VertexID%grid,(gl_VertexID/grid)%grid)+.5)/float(grid)*2.-1.;
  vec3 p=light, ray=vec3(.49*xy.x,-1.,.395*xy.y);
  vec3 d=normalize(ray);
  float intensity=projection(d);
  if(intensity==0.) return;
  Hit h=nearest(p,d);
  if(h.id<0) return;
  vec3 power=vec3(1);
  if(bands==3){power=vec3(0);power[band]=1.;}
  if(bands==13){
    vec3 total=vec3(0);
    for(int i=0;i<13;i++) total+=response(float(i)/12.);
    power=response(t)/total;
  }
  for(int bounce=0;bounce<4;bounce++){
    p+=h.t*d;
    if(material(h.id)>0) metal(p,d,h,power);
    else if(!glass(p,d,h,power)) return;
    h=nearest(p,d);
    if(h.id<0) break;
  }
  if(h.id>=0) return;
  Hit w=wall(p,d);
  if(w.id<0) return;
  float pixel=64./float(grid);
  flux=intensity*power*.98*.79*pixel*pixel*inversesqrt(dot(ray,ray))/dot(ray,ray);
  gl_Position=vec4(atlas(p+w.t*d,w.id)*2.-1.,0,1);
}`;

const splat = `#version 300 es
precision highp float;
in vec3 flux;
out vec4 color;
void main(){
  vec2 q=(gl_PointCoord-.5)*5.;
  color=vec4(flux*exp(-.65*dot(q,q))*.207,0);
}`;

const fullscreenVertex = `#version 300 es
out vec2 uv;
void main(){
  uv=vec2(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.);
  gl_Position=vec4(uv,0,1);
}`;
const camera = common + `
in vec2 uv;
uniform sampler2D photonMap;
uniform vec3 eye;
uniform float closeup;
uniform float gain;
out vec4 color;
vec3 room(vec3 p,vec3 d){
  Hit w=wall(p,d);
  if(w.id<0) return vec3(.018);
  p+=w.t*d;
  if(w.id==3 && all(lessThan(abs(p.xz-light.xz),vec2(.22,.16)))) return vec3(12.);
  vec3 paint=w.id==0?vec3(.8,.095,.055):w.id==1?vec3(.065,.54,.24):vec3(.78);
  vec3 l=light-p;
  float direct=projection(-l)*max(dot(w.n,normalize(l)),0.)/dot(l,l);
  if(nearest(p,normalize(l)).t<length(l)) direct=0.;
  vec3 caustic=textureLod(photonMap,atlas(p,w.id),0.).rgb;
  float ao=1.;
  for(int i=0;i<count;i++) ao*=smoothstep(.15,.58,distance(p,center(i)));
  vec3 bounce=mix(vec3(.16,.08,.065),vec3(.07,.14,.09),.5+.25*p.x);
  // Warm indirect fill from the red side of the box.
  bounce+=vec3(.21,.035,.045)*max(0.,.8-p.x*.3);
  return paint*(bounce*ao+vec3(1.,.96,.89)*9.*(direct+gain*caustic));
}
vec3 traceObject(vec3 p,vec3 d,Hit h){
  vec3 c=vec3(0), power=vec3(1);
  for(int i=0;i<4;i++){
    if(h.id<0) break;
    p+=h.t*d;
    if(material(h.id)>0){
      metal(p,d,h,power);
      h=nearest(p,d);
      continue;
    }
    c+=power*fresnel(-dot(d,h.n))*room(p,reflect(d,h.n));
    if(!glass(p,d,h,power)){ power=vec3(0);break; }
    h=nearest(p,d);
  }
  if(h.id<0) c+=power*room(p,d);
  return c;
}
void main(){
  vec3 origin=mix(eye,vec3(eye.x,-1.25+.38*eye.y,2.05+.28*(eye.z-2.3)),closeup);
  vec3 f=normalize(vec3(0,mix(-.24,-1.58,closeup),0)-origin);
  vec3 r=normalize(cross(f,vec3(0,1,0)));
  vec3 d=normalize(f+mix(.405,.245,closeup)*(uv.x*1.33333*r+uv.y*cross(r,f)));
  vec3 p=origin+d*((2.-origin.z)/d.z);
  if(max(abs(p.x),abs(p.y))>2.){
    color=vec4(.063,.071,.078,1);return;
  }
  Hit h=nearest(p,d);
  vec3 c;
  if(h.id<0) c=room(p,d);
  else if(spread==0.){
    ior=baseIOR;
    c=traceObject(p,d,h);
  }else{
    for(int band=0;band<3;band++){
      ior=max(1.001,baseIOR+spread*float(band-1));
      c[band]=traceObject(p,d,h)[band];
    }
  }
  color=vec4(pow(1.-exp(-c),vec3(1./2.2)),1);
}`;

function program(vertex, fragment) {
  const prog = gl.createProgram();
  for (const [type, source] of [[gl.VERTEX_SHADER,vertex],[gl.FRAGMENT_SHADER,fragment]]) {
    const shader = gl.createShader(type);
    gl.shaderSource(shader,source);
    gl.compileShader(shader);
    if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS)) fail(gl.getShaderInfoLog(shader));
    gl.attachShader(prog,shader);
  }
  gl.linkProgram(prog);
  if (!gl.getProgramParameter(prog,gl.LINK_STATUS)) fail(gl.getProgramInfoLog(prog));
  return prog;
}
const emit = program(photons,splat), view = program(fullscreenVertex,camera);
const map = gl.createTexture();
gl.bindTexture(gl.TEXTURE_2D,map);
gl.texStorage2D(gl.TEXTURE_2D,1,gl.RGBA16F,768,512);
for (const param of [gl.TEXTURE_MIN_FILTER,gl.TEXTURE_MAG_FILTER])
  gl.texParameteri(gl.TEXTURE_2D,param,gl.LINEAR);
const target = gl.createFramebuffer();
gl.bindFramebuffer(gl.FRAMEBUFFER,target);
gl.framebufferTexture2D(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,gl.TEXTURE_2D,map,0);
if(gl.checkFramebufferStatus(gl.FRAMEBUFFER)!==gl.FRAMEBUFFER_COMPLETE) fail('Photon map unavailable');

// Each face stores a unit outward normal and its distance from the origin.
const signs = [-1,1], phi = (1+Math.sqrt(5))/2;
const octa = [];
for(const x of signs) for(const y of signs) for(const z of signs)
  octa.push([x,y,z].map(n=>n/Math.sqrt(3)).concat(.45));
const ico = octa.map(([x,y,z])=>[x,y,z,.64]);
for(const a of signs) for(const b of signs){
  const x=a/phi/Math.sqrt(3), y=b*phi/Math.sqrt(3);
  ico.push([0,x,y,.64],[x,y,0,.64],[y,0,x,.64]);
}

// Build the convex hull once per cut. Supporting planes through three
// vertices capture both triangular facets and coplanar step faces.
function gem(outline, levels){
  const points=levels.flatMap(([y,r,phase=0])=>{
    if(!r) return [[0,y,0]];
    return outline.map(([x,z])=>[
      r*(x*Math.cos(phase)-z*Math.sin(phase)),y,
      r*(z*Math.cos(phase)+x*Math.sin(phase))]);
  });
  const scale=.79/Math.max(...points.map(p=>Math.hypot(...p)));
  const faces=[];
  const dot=([x,y,z],p)=>x*p[0]+y*p[1]+z*p[2];
  const sub=(p,q)=>p.map((v,i)=>v-q[i]);
  for(let i=0;i<points.length;i++) for(let j=0;j<i;j++) for(let k=0;k<j;k++){
    const p=points[i], [a,b,c]=sub(points[j],p), [d,e,f]=sub(points[k],p);
    const n=[b*f-c*e,c*d-a*f,a*e-b*d];
    const len=Math.hypot(...n);
    if(len<1e-7) continue;
    const normal=n.map(v=>v*(dot(n,p)<0?-1:1)/len);
    const h=dot(normal,p);
    if(points.some(q=>dot(normal,q)>h+1e-6)) continue;
    if(!faces.some(q=>dot(normal,q)>1-1e-7)) faces.push([...normal,h*scale]);
  }
  faces.points=points.map(p=>p.map(n=>n*scale));
  return faces;
}
function polygon(count){
  return Array.from({length:count},(_,i)=>{
    const t=2*Math.PI*i/count;
    return [Math.cos(t),Math.sin(t)];
  });
}
const cuts={
  'Round brilliant':gem(polygon(12),[[.55,.53,Math.PI/12],[.19,1],[.12,1],[-.84,0]]),
  'Emerald':gem([[.76,.61],[1,.37],[1,-.37],[.76,-.61],[-.76,-.61],[-1,-.37],[-1,.37],[-.76,.61]],
    [[.48,.64],[.38,.86],[.19,1],[.08,1],[-.27,.78],[-.56,.39]]),
  'Princess':gem([[1,1],[1,-1],[-1,-1],[-1,1]],
    [[.72,.65],[.32,1],[.21,1],[-.51,.52,.22],[-1.18,0]]),
  'Hexagonal rose':gem(polygon(6),[[.91,0],[.56,.74,Math.PI/6],[-.21,1],[-.39,.94]]),
  'Icosahedron':ico,
  'Octahedron':octa
};
// Hull vertices in the same local coordinates as the supporting planes.
octa.points=[];
ico.points=[];
for(let i=0;i<3;i++){
  for(const a of signs){
    const v=[0,0,0];
    v[i]=a*.45*Math.sqrt(3);
    octa.points.push(v);
    for(const b of signs){
      const w=[0,0,0];
      w[i]=a*phi;
      w[(i+1)%3]=b;
      ico.points.push(w.map(x=>x*.64*Math.sqrt(3)/(phi*phi)));
    }
  }
}
async function asset(path){
  const response=await fetch(path);
  if(!response.ok) fail('Cannot load '+path+' ('+response.status+')');
  return response;
}
const [models,meshBytes]=await Promise.all([
  asset('meshes.json').then(r=>r.json()),
  asset('meshes.bin').then(r=>r.arrayBuffer()),
  R.init()
]);
const scene=globalThis.location?.protocol==='ray:' ? await (await asset('scene.json')).json() : null;
const vector=([x,y,z])=>({x,y,z});
const world=new R.World(vector(scene?.gravity??[0,-9.81,0]));
world.timestep=1/120;
for(let axis=0;axis<3;axis++) for(const sign of signs){
  const pos=[0,0,0],size=[2,2,2];
  pos[axis]=2.1*sign;
  size[axis]=.1;
  world.createCollider(R.ColliderDesc.cuboid(...size).setTranslation(...pos).setFriction(.75));
}
const items=[], limit=48, scale=.5;
const shape=$('#shape'),lamp=$('#lamp'),ior=$('#ior'),enabled=$('#enabled');
const primitives={
  Sphere:{kind:1,r:.33,h:0,collider:R.ColliderDesc.ball},
  Rod:{kind:2,r:.145,h:.36,collider:R.ColliderDesc.cylinder},
  Cone:{kind:3,r:.27,h:.285,collider:R.ColliderDesc.cone}
};
const names=[...Object.keys(cuts),...Object.keys(primitives),...Object.keys(models)];
for(const name of names) shape.add(new Option(name,name));
const queue=[];
let metalCredit=0, nextMetal=1;
let automatic=false, dirty=true, elapsed=0, delay=0;
function selection(){
  return {name:shape.value,finish:$('#material').selectedIndex,metalPercent:+$('#mix').value};
}
function dispense({name:requested,finish,metalPercent,recipe,source}=selection()){
  const [x,y,z]=source?.at??[+$('#chute').value,1.57,-.12];
  if(items.length>=limit || items.some(({body})=>{
    const p=body.translation();
    return Math.hypot(p.x-x,p.y-y,p.z-z)<.82;
  })) return false;
  const name=names.includes(requested)?requested:names[items.length%names.length];
  const faces=cuts[name], primitive=primitives[name];
  const desc=source?.fixed ? R.RigidBodyDesc.fixed() : R.RigidBodyDesc.dynamic();
  if(!source?.fixed){
    desc.setAngvel(source?vector(source.spin):{x:Math.random()*4-2,y:1.4,z:Math.random()*4-2})
        .setLinearDamping(.25).setAngularDamping(.65).setCcdEnabled(true);
    if(source) desc.setLinvel(...source.velocity);
  }
  const body=world.createRigidBody(desc.setTranslation(x,y,z));
  const model=models[name];
  const convex=points=>R.ColliderDesc.convexHull(new Float32Array(points));
  let hulls;
  if(model) hulls=model.hulls.map(convex);
  else if(primitive){
    const {h,r,collider}=primitive;
    hulls=[h?collider(h,r):collider(r)];
  }else hulls=[convex(faces.points.flat().map(n=>scale*n))];
  for(const hull of hulls) world.createCollider(hull.setRestitution(recipe?.restitution??.27).setFriction(recipe?.friction??.72),body);
  // Only advance the cycle when a mixed drop actually leaves the chute.
  if(finish===4){
    metalCredit+=metalPercent;
    finish=0;
    if(metalCredit>=100){
      metalCredit-=100;
      finish=nextMetal;
      nextMetal=nextMetal%3+1;
    }
  }
  pileQuiet=0;
  items.push({body,faces,primitive,model,finish,contactTime:0,quietTime:0});
  dirty=true;
  return true;
}
// Contact friction resists sliding but cannot stop pure rolling.
// Gradually add rolling resistance while a body stays in slow contact.
function touching(body){
  let contact=false;
  for(let i=0;i<body.numColliders() && !contact;i++){
    const collider=body.collider(i);
    world.contactPairsWith(collider,other=>{
      if(!contact) world.contactPair(collider,other,manifold=>{
        if(manifold.numSolverContacts()>0) contact=true;
      });
    });
  }
  return contact;
}
function speed(v){return Math.hypot(v.x,v.y,v.z);}
let physicsSteps=0, pileQuiet=0;
function stepPhysics(){
  world.step();
  if(++physicsSteps%6) return;
  const dt=6*world.timestep;
  let quiet=true;
  for(const item of items){
    const {body}=item;
    if(body.isFixed()) continue;
    if(body.isSleeping() && !item.contactTime) continue;
    const linear=speed(body.linvel()), angular=speed(body.angvel());
    const slow=!body.isSleeping() && linear<1.2 && angular<7 && touching(body);
    if(!body.isSleeping() && (!slow || linear>.055 || angular>.25)) quiet=false;
    item.contactTime=slow?item.contactTime+dt:0;
    item.quietTime=slow && linear<.035 && angular<.15?item.quietTime+dt:0;
    if(item.quietTime>=.5){
      body.sleep();
      item.contactTime=item.quietTime=0;
    }
    const drag=Math.min(1,item.contactTime/1.5);
    body.setLinearDamping(.25+drag*3);
    body.setAngularDamping(.65+drag*5);
  }
  // Touching bodies can repeatedly wake each other. Sleep them together
  // after sustained low motion. Rapier still wakes them on impact.
  pileQuiet=quiet?pileQuiet+dt:0;
  if(pileQuiet>=.65){
    for(const item of items){
      if(item.body.isFixed()) continue;
      item.body.sleep();
      item.body.setLinearDamping(.25);
      item.body.setAngularDamping(.65);
      item.contactTime=item.quietTime=0;
    }
    pileQuiet=0;
  }
}
const data=new Float32Array(48*64*4), bodies=new Float32Array(48*4);
function pack(){
  let first=limit, last=-1;
  items.forEach((item,i)=>{
    const {body,faces,primitive,model,finish}=item;
    const p=body.translation(),{x,y,z,w}=body.rotation();
    const prev=item.rotation;
    const samePosition=prev && bodies[i*4]===p.x && bodies[i*4+1]===p.y && bodies[i*4+2]===p.z;
    // A sphere rotating in place has exactly the same optical surface.
    if(samePosition && (primitive?.kind===1 ||
       (prev.x===x && prev.y===y && prev.z===z && prev.w===w))) return;
    item.rotation={x,y,z,w};
    first=Math.min(first,i);
    last=i;
    data[256*i+252]=finish;
    if(model){
      bodies.set([p.x,p.y,p.z,-model.root],4*i);
      data.set([x,y,z,w],256*i);
      return;
    }
    bodies.set([p.x,p.y,p.z,primitive?-primitive.kind:faces.length],4*i);
    if(primitive){
      // Second column of the rotation matrix maps the collider's axis to world space.
      data.set([2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w),primitive.r,primitive.h],256*i);
      return;
    }
    faces.forEach(([a,b,c,h],j)=>{
      const u=2*(y*c-z*b),v=2*(z*a-x*c),t=2*(x*b-y*a);
      data.set([a+w*u+y*t-z*v,b+w*v+z*u-x*t,c+w*t+x*v-y*u,h*scale],4*(64*i+j));
    });
  });
  return {first,last};
}
gl.activeTexture(gl.TEXTURE2);
gl.bindTexture(gl.TEXTURE_2D,gl.createTexture());
gl.texImage2D(gl.TEXTURE_2D,0,gl.RGBA32F,1024,meshBytes.byteLength/16384,0,gl.RGBA,gl.FLOAT,new Float32Array(meshBytes));
for(const param of [gl.TEXTURE_MIN_FILTER,gl.TEXTURE_MAG_FILTER])
  gl.texParameteri(gl.TEXTURE_2D,param,gl.NEAREST);
gl.activeTexture(gl.TEXTURE1);
gl.bindTexture(gl.TEXTURE_2D,gl.createTexture());
gl.texStorage2D(gl.TEXTURE_2D,1,gl.RGBA32F,64,48);
for(const param of [gl.TEXTURE_MIN_FILTER,gl.TEXTURE_MAG_FILTER])
  gl.texParameteri(gl.TEXTURE_2D,param,gl.NEAREST);
let yaw=0,height=.75,distance=6.55;
let lightDirty=true;
function draw(){
  if(dirty){
    const {first,last}=pack();
    if(last>=first){
      gl.texSubImage2D(gl.TEXTURE_2D,0,0,first,64,last-first+1,gl.RGBA,gl.FLOAT,
        data.subarray(first*256,(last+1)*256));
      lightDirty=true;
    }
    dirty=false;
    if(!lightDirty && !needsDraw) return;
  }
  const spread=items.some(item=>item.finish===0)?+$('#spread').value:0;
  function use(prog){
    gl.useProgram(prog);
    const loc=name=>gl.getUniformLocation(prog,name);
    gl.uniform1i(loc('facets'),1);
    gl.uniform1i(loc('meshes'),2);
    gl.uniform4fv(loc('bodies[0]'),bodies);
    gl.uniform1i(loc('count'),items.length);
    gl.uniform3f(loc('light'),+lamp.value,1.98,.38);
    gl.uniform1i(loc('pattern'),$('#pattern').selectedIndex);
    gl.uniform1f(loc('baseIOR'),+ior.value);
    gl.uniform1f(loc('spread'),spread);
    return loc;
  }
  if(lightDirty && enabled.checked){
    const loc=use(emit),grid=384;
    const bands=spread===0?1:($('#rainbow').checked?13:3);
    gl.uniform1i(loc('bands'),bands);
    gl.uniform1i(loc('grid'),grid);
    gl.bindFramebuffer(gl.FRAMEBUFFER,target);
    gl.viewport(0,0,768,512);
    gl.clear(gl.COLOR_BUFFER_BIT);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.ONE,gl.ONE);
    if(items.length) gl.drawArrays(gl.POINTS,0,grid*grid*bands);
    gl.disable(gl.BLEND);
    lightDirty=false;
  }
  gl.bindFramebuffer(gl.FRAMEBUFFER,null);
  gl.viewport(0,0,canvas.width,canvas.height);
  const loc=use(view);
  gl.uniform3f(loc('eye'),yaw,height,distance);
  gl.uniform1f(loc('closeup'),$('#close').checked?1:0);
  gl.uniform1f(loc('gain'),enabled.checked?1:0);
  gl.drawArrays(gl.TRIANGLES,0,3);
  if(gl.getError()!==gl.NO_ERROR) fail('WebGL draw failed');
  dirty=false;
}
function refresh(){needsDraw=true;}
let needsDraw=true, last=0, paused=false;
function setAuto(on){
  automatic=on;
  $('#auto').textContent=on?'Stop auto':'Auto drop';
}
// Each invocation gets an independent clock. A blocked chute retains its
// current drop while other emitters and the physics world keep advancing.
let clock=0;
const jobs=[], timers=[];
function spawnRecipe(id,source){
  const recipe=scene.bodies[id];
  const name=names.find(n=>n.toLowerCase().replaceAll(' ','-')===recipe.shape)??'Mixed';
  const finish=['glass','steel','gold','copper','mixed'].indexOf(recipe.material);
  return dispense({name,finish,recipe,source,metalPercent:+$('#mix').value});
}
function execute(steps){
  for(const [op,id] of steps){
    if(op==='clear') clearScene();
    if(op==='call') execute(scene.actions[id]);
    if(op==='emit' && jobs.length<limit){
      const source=scene.emitters[id];
      jobs.push({source,next:clock+source.start,index:0});
    }
  }
}
function stepEvents(){
  while(timers.length && timers[0].seconds<=clock) execute(timers.shift().commands);
  for(let i=0;i<jobs.length;){
    const job=jobs[i], s=job.source;
    if(clock>=job.next && spawnRecipe(s.bodies[job.index%s.bodies.length],s)){
      job.index++;
      job.next=clock+s.interval;
    }
    if(job.index===s.count || items.length>=limit) jobs.splice(i,1);
    else i++;
  }
  clock+=world.timestep;
}
function clearScene(){
  setAuto(false);
  pause(false);
  for(const {body} of items) world.removeRigidBody(body);
  items.length=queue.length=jobs.length=timers.length=delay=0;
  metalCredit=0;
  nextMetal=1;
  pileQuiet=0;
  lightDirty=dirty=true;
}
function pause(on){
  paused=on;
  $('#pause').textContent=on?'Resume':'Pause';
}
$('#pause').onclick=()=>pause(!paused);
$('#drop').onclick=()=>{
  if(items.length+queue.length<limit) queue.push(selection());
  pause(false);
  refresh();
};
$('#auto').onclick=()=>{setAuto(!automatic);pause(false);};
$('#clear').onclick=clearScene;
$('#reset').onclick=()=>{
  clearScene();
  for(const input of document.querySelectorAll('input')){
    input.value=input.defaultValue;
    input.checked=input.defaultChecked;
  }
  shape.selectedIndex=0;
  $('#material').selectedIndex=0;
  $('#pattern').selectedIndex=1;
  yaw=0; height=.75; distance=6.55;
  applyDefaults();
};
function applyDefaults(){
  if(!scene) return;
  lamp.value=scene.lightX;
  ior.value=scene.ior;
  $('#spread').value=scene.spread;
  $('#rainbow').checked=scene.bands===13;
  $('#close').checked=scene.view==='close';
  $('#pattern').selectedIndex=['grid','solid','stripes'].indexOf(scene.pattern);
}
function startScene(){
  clearScene();
  clock=0;
  applyDefaults();
  for(const hook of scene.hooks) if(hook.event==='start') execute(hook.commands);
  timers.push(...scene.hooks.filter(h=>h.event==='after').sort((a,b)=>a.seconds-b.seconds));
}
if(scene){
  startScene();
  document.onkeydown=event=>{
    if(event.repeat || event.ctrlKey || event.metaKey || event.altKey ||
       event.target.matches('input,select,button')) return;
    const key=event.key===' '?'space':event.key.toLowerCase();
    for(const hook of scene.hooks) if(hook.event==='key' && hook.key===key){
      event.preventDefault();
      execute(hook.commands);
    }
  };
}
globalThis.rayCommand=([op,id,...args])=>{
  if(op==='move'){
    const item=items[id];
    if(!item || args.length!==3 || args.some(v=>!Number.isFinite(v) || Math.abs(v)>1.6)) return false;
    item.body.setTranslation(vector(args),true);
    item.contactTime=item.quietTime=pileQuiet=0;
    dirty=true;
  }else if(op==='spawn'){
    if(!Object.hasOwn(scene.bodies,id) || !spawnRecipe(id)) return false;
  }else if(op==='restart') startScene();
  else if(op==='pause') pause(!paused);
  else if(op==='clear' || (op==='call' && Object.hasOwn(scene.actions,id)) ||
          (op==='emit' && Object.hasOwn(scene.emitters,id))) execute([[op,id]]);
  else return false;
  return true;
};
function showMix(){
  $('#mixControl').hidden=$('#material').selectedIndex!==4;
  const metal=+$('#mix').value;
  $('#ratio').value=(100-metal)+'% glass / '+metal+'% metal';
}
document.oninput=({target})=>{
  if(['material','mix'].includes(target.id)) showMix();
  if(['shape','material','mix','chute'].includes(target.id)) return;
  if(['lamp','ior','spread','rainbow','pattern'].includes(target.id)) lightDirty=true;
  refresh();
};
function tick(time){
  if(!paused) elapsed+=Math.min(.1,(time-last)/1000);
  last=time;
  while(elapsed>=world.timestep){
    elapsed-=world.timestep;
    delay-=world.timestep;
    stepEvents();
    if((queue.length || automatic) && delay<=0 && dispense(queue[0])){
      if(queue.length) queue.shift();
      delay=.48;
      if(items.length===limit) setAuto(false);
    }
    if(items.some(({body})=>!body.isFixed() && !body.isSleeping())){
      stepPhysics();
      dirty=true;
    }
  }
  if(dirty || needsDraw){
    showMix();
    $('#iorValue').value=(+ior.value).toFixed(2);
    $('#stats').textContent=items.length+' / '+limit+(queue.length?' (+'+queue.length+')':'');
    $('#drop').disabled=$('#auto').disabled=items.length===limit;
    draw();
    needsDraw=false;
  }
  requestAnimationFrame(tick);
}
requestAnimationFrame(tick);
if(scene) document.title="Ray ready";
const clamp=(x,a,b)=>Math.max(a,Math.min(b,x));
canvas.onpointerdown=e=>canvas.setPointerCapture(e.pointerId);
canvas.onpointermove=e=>{
  if(!canvas.hasPointerCapture(e.pointerId)) return;
  yaw=clamp(yaw-e.movementX*.01,-1.8,1.8);
  height=clamp(height+e.movementY*.01,-1.5,1.9);
  refresh();
};
canvas.onwheel=e=>{
  e.preventDefault();
  distance=clamp(distance+e.deltaY*.003,2.3,9);
  refresh();
};
refresh();
